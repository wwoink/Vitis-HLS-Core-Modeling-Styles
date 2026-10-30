"""Collect the RSA sweep into one table.

Pulls the achieved initiation interval of each description's main loop, the
whole-design latency, the resource estimates and the estimated clock period out
of every build directory, and derives the two numbers the comparison actually
turns on: cycles per exponent bit, and time per exponent bit at the estimated
clock.

The initiation interval is read from the loop table by name. The first
"Final II" line in a synthesis log belongs to whichever loop the scheduler
reported first, which here is usually LOAD, so matching on the loop name
matters.

Run with: py -3 collect_rsa.py
"""
import csv
import io
import os
import re

G = "."

# Which loop carries the measurement for each description. The inner-pipelined
# variant leaves the exponent loop sequential on purpose, so the loop being
# scheduled is the limb pass inside the Montgomery multiply.
MAIN_LOOP = {
    "behavioral":        "EXP_LOOP",
    "behavioral_mem":    "EXP_LOOP",
    "behavioral_inner":  "MULPASS",
    "explicit":          "STEP_LOOP",
    "explicit_mem":      "STEP_LOOP",
}
# longest prefixes first, so behavioral_inner is not read as behavioral
DESCS = ("behavioral_inner", "behavioral_mem", "explicit_mem",
         "behavioral", "explicit")


def split_desc(variant):
    """behavioral_mem_L8_bank -> ('behavioral_mem', 'L8_bank')"""
    for d in DESCS:                       # longest first
        if variant == d:
            return d, ""
        if variant.startswith(d + "_"):
            return d, variant[len(d) + 1:]
    return None, None


def cfg_flags(variant):
    path = os.path.join(G, "syn_%s.cfg" % variant)
    if not os.path.isfile(path):
        return {}
    txt = io.open(path, encoding="utf-8", errors="replace").read()
    out = {}
    m = re.search(r"-DKEY_BITS=(\d+)", txt)
    if m:
        out["key_bits"] = int(m.group(1))
    m = re.search(r"-DLIMB_BITS=(\d+)", txt)
    if m:
        out["limb_bits"] = int(m.group(1))
    m = re.search(r"^clock=([\d.]+)ns", txt, re.M)
    if m:
        out["target_ns"] = float(m.group(1))
    out["bank"] = ("-DBANK_W" in txt) or ("-DBANK_N" in txt)
    out["mult_limit"] = "-DMULT_LIMIT" in txt
    return out


def loop_row(rpt_txt, loop_name):
    """Return (latency_cycles, iter_latency, II, trips) for a named loop."""
    for line in rpt_txt.splitlines():
        if ("o " + loop_name) not in line:
            continue
        cells = [c.strip() for c in line.split("|")]
        # cells: '', name, issue, slack, lat_cycles, lat_ns, iter_lat, II, trips
        if len(cells) < 9:
            continue
        try:
            return (int(cells[4].replace(",", "")), int(cells[6]),
                    int(cells[7]), int(cells[8].replace(",", "")))
        except ValueError:
            continue
    return (None, None, None, None)


def top_row(rpt_txt):
    """Whole-design latency and slack from the '+ rsa_step' row."""
    for line in rpt_txt.splitlines():
        if "+ rsa_step " not in line and not line.strip().startswith("|+ rsa_step"):
            continue
        cells = [c.strip() for c in line.split("|")]
        if len(cells) < 6:
            continue
        try:
            return int(cells[4].replace(",", ""))
        except ValueError:
            continue
    return None


SCALE = {"ps": 1e-3, "ns": 1.0, "us": 1e3, "ms": 1e6}


def timing(rpt_txt):
    """(target_ns, estimated_ns, uncertainty_ns) from the timing summary.

    Vitis switches the unit on this row once the estimate gets large: a
    description that cannot be clocked reports e.g. "0.107 us", so matching
    only "ns" silently drops exactly the cases worth reporting.
    """
    m = re.search(r"\|ap_clk\s*\|\s*([\d.]+) (ps|ns|us|ms)\s*\|"
                  r"\s*([\d.]+) (ps|ns|us|ms)\s*\|"
                  r"\s*([\d.]+) (ps|ns|us|ms)\s*\|", rpt_txt)
    if m:
        return (float(m.group(1)) * SCALE[m.group(2)],
                float(m.group(3)) * SCALE[m.group(4)],
                float(m.group(5)) * SCALE[m.group(6)])
    return (None, None, None)


def resources(rpt_txt):
    """(bram, dsp, ff, lut) from the utilization Total row."""
    for line in rpt_txt.splitlines():
        if not line.strip().startswith("|Total"):
            continue
        cells = [c.strip() for c in line.split("|")]
        nums = [c for c in cells if re.match(r"^-?\d+$", c)]
        if len(nums) >= 4:
            return tuple(int(x) for x in nums[:4])
    return (None, None, None, None)


def post_route(variant):
    """Measured resources and period from the Vivado place-and-route report.

    HLS estimates are not quotable: on the arbiter in this study they reversed
    the LUT ordering between the two descriptions, not just its magnitude.
    """
    p = os.path.join(G, "build_%s" % variant, "hls", "impl",
                     "report", "verilog", "export_impl.rpt")
    if not os.path.isfile(p):
        return {}
    txt = io.open(p, encoding="utf-8", errors="replace").read()
    out = {}
    for key in ("LUT", "FF", "DSP", "BRAM", "SRL"):
        m = re.search(r"^%s:\s+(\d+)" % key, txt, re.M)
        if m:
            out["pr_" + key.lower()] = int(m.group(1))
    for label, field in (("Target", "pr_target_ns"),
                         ("Post-Synthesis", "pr_syn_ns"),
                         ("Post-Route", "pr_route_ns")):
        m = re.search(r"\|\s*%s\s*\|\s*([\d.]+)\s*\|" % label, txt)
        if m:
            out[field] = float(m.group(1))
    out["pr_timing_met"] = 0 if "Timing was NOT met" in txt else 1
    if out.get("pr_route_ns"):
        out["pr_mhz"] = round(1000.0 / out["pr_route_ns"], 1)
    return out


rows = []
for name in sorted(os.listdir(G)):
    if not name.startswith("build_"):
        continue
    variant = name[len("build_"):]
    desc, tag = split_desc(variant)
    if desc is None:
        continue

    rdir = os.path.join(G, name, "hls", "syn", "report")
    main = os.path.join(rdir, "csynth.rpt")
    top = os.path.join(rdir, "rsa_step_csynth.rpt")
    if not os.path.isfile(main):
        continue
    mt = io.open(main, encoding="utf-8", errors="replace").read()
    tt = io.open(top, encoding="utf-8", errors="replace").read() \
        if os.path.isfile(top) else mt

    f = cfg_flags(variant)
    lat, itlat, ii, trips = loop_row(mt, MAIN_LOOP[desc])
    total = top_row(mt)

    # Cycles for one Montgomery multiply. For the inner-pipelined variant this
    # is the shared montmul_slots function's latency; for the others it is
    # derived, since the multiply is not a separate scheduling region there.
    mm_cycles = None
    m = re.search(r"\|\s*\+ montmul_slots\s*\|[^|]*\|[^|]*\|\s*([\d,]+)\s*\|", mt)
    if m:
        mm_cycles = int(m.group(1).replace(",", ""))
    tgt, est, unc = timing(tt)
    bram, dsp, ff, lut = resources(tt)

    # csim result
    sim = ""
    simfile = os.path.join(G, "out_%s_both.txt" % variant)
    if not os.path.isfile(simfile):
        simfile = os.path.join(G, "out_%s_csim.txt" % variant)
    if os.path.isfile(simfile):
        st = io.open(simfile, encoding="utf-8", errors="replace").read()
        sim = "PASS" if "RSA PASS" in st else ("FAIL" if "RSA FAIL" in st else "")

    key_bits = f.get("key_bits")
    limb_bits = f.get("limb_bits")
    L = (key_bits // limb_bits) if (key_bits and limb_bits) else None

    # cycles per exponent bit, and time for one whole exponentiation
    cyc_bit = None
    if total and key_bits:
        cyc_bit = round(float(total) / float(key_bits), 2)
    us_total = None
    if total and est:
        us_total = round(total * est / 1000.0, 1)

    row = dict(
        desc=desc, tag=tag or "-", key_bits=key_bits, limb_bits=limb_bits, L=L,
        bank=int(bool(f.get("bank"))), mult_limit=int(bool(f.get("mult_limit"))),
        csim=sim, II=ii, iter_lat=itlat, trips=trips, total_cycles=total,
        cyc_per_bit=cyc_bit, mm_cycles=mm_cycles, target_ns=tgt, est_ns=est,
        us_per_exp=us_total, LUT=lut, FF=ff, DSP=dsp, BRAM=bram)

    pr = post_route(variant)
    row.update(pr)
    # one whole exponentiation at the measured period, not the estimate
    if total and pr.get("pr_route_ns"):
        row["pr_us_per_exp"] = round(total * pr["pr_route_ns"] / 1000.0, 1)

    # Area-delay product. The two descriptions do not land on the same design
    # point -- the behavioral one silently builds a wide parallel multiplier
    # array -- so comparing time alone compares different amounts of hardware.
    # LUT-microseconds is the standard way to put them on one axis.
    if row.get("pr_us_per_exp") and pr.get("pr_lut"):
        row["adp_lut_us"] = int(round(pr["pr_lut"] * row["pr_us_per_exp"]))
    elif us_total and lut:
        row["adp_est_lut_us"] = int(round(lut * us_total))
    rows.append(row)

cols = ["desc", "tag", "key_bits", "limb_bits", "L", "bank", "mult_limit",
        "csim", "II", "iter_lat", "trips", "total_cycles", "cyc_per_bit",
        "mm_cycles",
        "target_ns", "est_ns", "us_per_exp", "LUT", "FF", "DSP", "BRAM",
        "pr_lut", "pr_ff", "pr_dsp", "pr_bram", "pr_srl",
        "pr_target_ns", "pr_syn_ns", "pr_route_ns", "pr_mhz",
        "pr_timing_met", "pr_us_per_exp", "adp_lut_us", "adp_est_lut_us"]

rows.sort(key=lambda r: (r["desc"], r["L"] or 0, r["tag"]))
out = os.path.join(G, "results_rsa.csv")
with open(out, "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=cols, extrasaction="ignore")
    w.writeheader()
    for r in rows:
        w.writerow(r)


def show(title, fields, widths):
    print("\n" + title)
    hdr = " ".join("%*s" % (w, f) for f, w in zip(fields, widths))
    print(hdr)
    print("-" * len(hdr))
    for r in rows:
        print(" ".join("%*s" % (w, r.get(f) if r.get(f) is not None else "-")
                       for f, w in zip(fields, widths)))


show("HLS synthesis estimates (not quotable on their own)",
     ["desc", "tag", "key_bits", "L", "csim", "II", "cyc_per_bit",
      "total_cycles", "mm_cycles", "est_ns", "us_per_exp",
      "LUT", "FF", "DSP", "adp_est_lut_us"],
     [-17, -14, 5, 3, 5, 5, 8, 10, 7, 8, 8, 7, 7, 6, 10])

if any(r.get("pr_route_ns") for r in rows):
    show("Vivado place and route (measured)",
         ["desc", "tag", "L", "total_cycles", "pr_route_ns", "pr_mhz",
          "pr_us_per_exp", "pr_lut", "pr_ff", "pr_dsp", "pr_bram",
          "pr_timing_met", "adp_lut_us"],
         [-16, -14, 3, 10, 11, 7, 12, 7, 7, 6, 6, 4, 11])

print("\nwrote", out)
