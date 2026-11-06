"""Collect II, latency, HLS estimates and post-route measurements from every
generality build into one table.

Two conventions matter here, and both have burned this study once:

1.  **Latency is reported twice.** `loop_cycles` is the main loop's own latency;
    `func_cycles` is the whole function's, from the `|+ <top>` row, and is the
    one the published tables quote -- it charges each variant for its own
    prologue and pipeline drain. For a folded design the two are nearly equal;
    for a pipelined one they are not (AES `explicit5`: 289 vs 342).

2.  **Estimates and measurements are separate columns.** `est_*` comes from
    C synthesis and is not quotable: in this study it has been wrong by about
    2.5x, has named the wrong resource, and on the arbiter reversed the LUT
    ordering between the two descriptions rather than merely its magnitude.
    `pr_*` comes from Vivado place and route and is what the paper reports.
    Columns are empty where a variant was never taken through `impl`.

The main loop is selected **by name**, never by position. The first `o` row in
a synthesis report is frequently a prologue: for `explicit5` it is
`KEY_SCHEDULE`, whose II of 10 would otherwise be published as that design's
initiation interval.

Usage: py -3 collect.py [design ...]      (default: every design present)
"""
import csv
import io
import os
import re
import sys

G = os.path.dirname(os.path.abspath(__file__))

# Top-level function and the candidate names of the main loop, per design.
DESIGNS = {
    "cache":    ("cache_step", ("REQUEST_LOOP", "CYCLE_LOOP")),
    "arbiter":  ("arb_step",   ("ARB_LOOP",)),
    "arbiter2": ("arb2_step",  ("ARB_LOOP",)),
    "crypto":   ("aes_step",   ("STEP_LOOP", "BLOCK_LOOP")),
}

# Never the design's main loop, whatever order they appear in.
PROLOGUE = ("RESET_LOOP", "INIT", "SEARCH", "DRAIN", "KEY_SCHEDULE")


def loop_row(txt, names):
    """(loop_cycles, iter_lat, II, trips, name) for the main loop, by name."""
    rows = {}
    for line in txt.splitlines():
        m = re.search(r"\|\s*o\s+([A-Z_0-9]+)\s*\|", line)
        if not m:
            continue
        nm = m.group(1)
        cells = [c.strip() for c in line.split("|")]
        if len(cells) < 9:
            continue
        try:
            rows[nm] = (int(cells[4].replace(",", "")), int(cells[6]),
                        int(cells[7]), int(cells[8].replace(",", "")), nm)
        except ValueError:
            continue
    for nm in names:
        if nm in rows:
            return rows[nm]
    # Fall back to the longest-running loop that is not a known prologue, so a
    # renamed loop degrades to a plausible row instead of to the key schedule.
    rest = [v for k, v in rows.items() if k not in PROLOGUE]
    if rest:
        return max(rest, key=lambda r: r[3] or 0)
    return (None, None, None, None, None)


def func_row(txt, top):
    """Whole-function latency, from the '|+ <top>' row."""
    for line in txt.splitlines():
        if not re.search(r"\|\s*\+\s+%s\s*\|" % re.escape(top), line):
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


def timing(txt):
    """(target_ns, estimated_ns) from the synthesis timing summary.

    Read from the report, not from logs/: that directory is gitignored, so a
    clone of the public repository has no logs and these columns would come
    back empty for every row. Vitis switches the unit on this row once the
    estimate gets large, so the unit is parsed rather than assumed.
    """
    m = re.search(r"\|\s*ap_clk\s*\|\s*([\d.]+) (ps|ns|us|ms)\s*\|"
                  r"\s*([\d.]+) (ps|ns|us|ms)\s*\|", txt)
    if m:
        return (float(m.group(1)) * SCALE[m.group(2)],
                float(m.group(3)) * SCALE[m.group(4)])
    return (None, None)


def estimates(txt):
    """(bram, dsp, ff, lut) from the C-synthesis utilization total."""
    for line in txt.splitlines():
        if not line.startswith("|Total"):
            continue
        cells = [c.strip() for c in line.split("|")]
        nums = [c for c in cells if re.match(r"^-?\d+$", c)]
        if len(nums) >= 4:
            return tuple(int(x) for x in nums[:4])
    return (None, None, None, None)


def post_route(ddir, variant):
    """Measured resources and period from the Vivado place-and-route report."""
    p = os.path.join(ddir, "build_%s" % variant, "hls", "impl",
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
            # Kept as the report's own text, to three decimals: storing a float
            # drops the trailing zero, so a routed 2.180 ns reads as 2.18 and
            # no longer matches the figure quoted in README.md.
            out[field] = "%.3f" % float(m.group(1))
    out["pr_timing_met"] = 0 if "Timing was NOT met" in txt else 1
    if out.get("pr_route_ns"):
        out["pr_mhz"] = round(1000.0 / float(out["pr_route_ns"]), 1)
    return out


wanted = [a for a in sys.argv[1:] if not a.startswith("-")]
rows = []

for design in ("cache", "arbiter", "arbiter2", "crypto"):
    if wanted and design not in wanted:
        continue
    top, loop_names = DESIGNS[design]
    ddir = os.path.join(G, design)
    if not os.path.isdir(ddir):
        continue
    for name in sorted(os.listdir(ddir)):
        if not name.startswith("build_"):
            continue
        variant = name[len("build_"):]
        rdir = os.path.join(ddir, name, "hls", "syn", "report")
        main = os.path.join(rdir, "csynth.rpt")
        if not os.path.isfile(main):
            continue
        mt = io.open(main, encoding="utf-8", errors="replace").read()
        tp = os.path.join(rdir, top + "_csynth.rpt")
        tt = io.open(tp, encoding="utf-8", errors="replace").read() \
            if os.path.isfile(tp) else mt

        lat, itlat, ii, trips, lname = loop_row(mt, loop_names)
        fcyc = func_row(mt, top)
        bram, dsp, ff, lut = estimates(tt)
        tgt, est = timing(tt)

        row = dict(design=design, variant=variant, loop=lname, II=ii,
                   iter_lat=itlat, trips=trips, loop_cycles=lat,
                   func_cycles=fcyc, est_lut=lut, est_ff=ff, est_bram=bram,
                   est_dsp=dsp, est_target_ns=tgt, est_ns=est)
        row.update(post_route(ddir, variant))
        if row.get("pr_route_ns") and fcyc:
            row["pr_time_ns"] = round(fcyc * float(row["pr_route_ns"]), 1)
            if row.get("pr_lut"):
                row["adp_lut_us"] = int(round(row["pr_lut"]
                                              * row["pr_time_ns"] / 1000.0))
        rows.append(row)

cols = ["design", "variant", "loop", "II", "iter_lat", "trips",
        "loop_cycles", "func_cycles",
        "est_lut", "est_ff", "est_bram", "est_dsp", "est_target_ns", "est_ns",
        "pr_lut", "pr_ff", "pr_bram", "pr_dsp", "pr_srl",
        "pr_target_ns", "pr_syn_ns", "pr_route_ns", "pr_mhz",
        "pr_timing_met", "pr_time_ns", "adp_lut_us"]
out = os.path.join(G, "results.csv")
with open(out, "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=cols, extrasaction="ignore")
    w.writeheader()
    for r in rows:
        w.writerow(r)

hdr = "%-8s %-22s %-13s %4s %7s %11s %11s %7s %7s %9s %4s" % (
    "design", "variant", "loop", "II", "trips", "loop_cyc", "func_cyc",
    "est_lut", "pr_lut", "pr_route", "met")
print(hdr)
print("-" * len(hdr))


def s(v):
    return "-" if v in (None, "") else v


for r in rows:
    print("%-8s %-22s %-13s %4s %7s %11s %11s %7s %7s %9s %4s" % (
        r["design"], r["variant"], s(r["loop"]), s(r["II"]), s(r["trips"]),
        s(r["loop_cycles"]), s(r["func_cycles"]), s(r["est_lut"]),
        s(r.get("pr_lut")), s(r.get("pr_route_ns")),
        "-" if r.get("pr_timing_met") is None
        else ("yes" if r["pr_timing_met"] else "NO")))
print("\nwrote", out, "(%d rows)" % len(rows))
