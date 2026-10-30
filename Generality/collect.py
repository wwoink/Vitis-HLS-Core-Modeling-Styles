"""Collect II, latency, resource estimates and estimated clock from every
generality build into one table."""
import csv
import io
import os
import re
import sys

G = os.path.dirname(os.path.abspath(__file__))
rows = []

for design in ("cache", "arbiter", "arbiter2", "crypto"):
    ddir = os.path.join(G, design)
    if not os.path.isdir(ddir):
        continue
    for name in sorted(os.listdir(ddir)):
        if not name.startswith("build_"):
            continue
        variant = name[len("build_"):]
        rpt = os.path.join(ddir, name, "hls", "syn", "report", "csynth.rpt")
        log = os.path.join(G, "logs", "%s_%s_syn.log" % (design, variant))
        if not os.path.isfile(rpt):
            continue
        t = io.open(rpt, encoding="utf-8", errors="replace").read()

        # main loop row: the "o <NAME>" line that is not the reset loop
        ii = lat = depth = trips = None
        loop = None
        for m in re.finditer(r"\|\s*o\s+([A-Z_0-9]+)\s*\|([^\n]*)", t):
            nm = m.group(1)
            if nm in ("RESET_LOOP", "INIT", "SEARCH", "DRAIN"):
                continue
            cells = [c.strip() for c in m.group(2).split("|")]
            loop = nm
            try:
                lat = int(cells[2].replace(",", ""))
                depth = int(cells[4])
                ii = int(cells[5])
                trips = int(cells[6])
            except (IndexError, ValueError):
                pass
            break

        # whole-design resource estimate
        ff = lut = bram = dsp = None
        m = re.search(r"\|\s*\+ (?:cache_step|arb_step)\s*\|([^\n]*)", t)
        if m:
            cells = [c.strip() for c in m.group(1).split("|")]
            for c in cells:
                mm = re.match(r"^(\d+)\s*\(", c)
            # named columns are easier from the utilization table below
        # Resource estimates live in <top>_csynth.rpt, not csynth.rpt.
        rdir = os.path.dirname(rpt)
        top = {"cache": "cache_step", "arbiter": "arb_step", "arbiter2": "arb2_step", "crypto": "aes_step"}[design]
        tr = os.path.join(rdir, top + "_csynth.rpt")
        tt = io.open(tr, encoding="utf-8", errors="replace").read() if os.path.isfile(tr) else ""
        util = re.search(r"\|Total\s*\|([^\n]*)", tt)
        if util:
            cells = [c.strip() for c in util.group(1).split("|")]
            nums = [c for c in cells if re.match(r"^-?\d+$", c)]
            if len(nums) >= 4:
                bram, dsp, ff, lut = nums[0], nums[1], nums[2], nums[3]

        est = tgt = None
        if os.path.isfile(log):
            lg = io.open(log, encoding="utf-8", errors="replace").read()
            m = re.search(r"Estimated clock period \(([\d.]+) ns\)", lg)
            if m:
                est = m.group(1)
            m = re.search(r"target clock period: ([\d.]+)", lg)
            if m:
                tgt = m.group(1)

        rows.append(dict(design=design, variant=variant, loop=loop, II=ii,
                         depth=depth, trips=trips, latency=lat,
                         LUT=lut, FF=ff, BRAM=bram, DSP=dsp,
                         est_ns=est, target_ns=tgt))

cols = ["design", "variant", "loop", "II", "depth", "trips", "latency",
        "LUT", "FF", "BRAM", "DSP", "est_ns", "target_ns"]
out = os.path.join(G, "results.csv")
with open(out, "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=cols)
    w.writeheader()
    for r in rows:
        w.writerow(r)

hdr = "%-8s %-18s %-14s %4s %5s %7s %10s %7s %7s %7s %7s" % (
    "design", "variant", "loop", "II", "depth", "trips", "latency",
    "LUT", "FF", "est", "target")
print(hdr)
print("-" * len(hdr))
for r in rows:
    print("%-8s %-18s %-14s %4s %5s %7s %10s %7s %7s %7s %7s" % (
        r["design"], r["variant"], r["loop"] or "-", r["II"], r["depth"],
        r["trips"], r["latency"], r["LUT"], r["FF"],
        r["est_ns"] or "-", r["target_ns"] or "-"))
print("\nwrote", out)
