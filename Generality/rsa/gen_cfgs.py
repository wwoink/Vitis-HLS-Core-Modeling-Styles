"""Write the Vitis HLS config files for the RSA build matrix.

Run with: py -3 gen_cfgs.py
"""
import os

G = "."
PART = "xcku5p-ffvb676-2-e"

TEMPLATE = """part=%(part)s

[hls]
flow_target=vivado
syn.top=rsa_step
clock=%(clock)s
syn.cflags=-I %(g)s %(flags)s
syn.file=%(g)s/rsa_%(desc)s.cpp
tb.cflags=-I %(g)s %(flags)s
tb.file=%(g)s/tb_rsa.cpp
"""


def emit(desc, variant, key_bits, limb_bits=32, bank=False,
         mult_limit=None, clock="4ns"):
    flags = "-DKEY_BITS=%d -DLIMB_BITS=%d" % (key_bits, limb_bits)
    if bank:
        flags += " -DBANK_N"
    if mult_limit is not None:
        flags += " -DMULT_LIMIT -DMULTS=%d" % mult_limit
    name = "syn_%s_%s.cfg" % (desc, variant)
    with open(os.path.join(G, name), "w", newline="\n") as fh:
        fh.write(TEMPLATE % dict(part=PART, clock=clock, g=G,
                                 flags=flags, desc=desc))
    return "%s_%s" % (desc, variant)


variants = []

# ---- A. scaling sweep: 32-bit limbs, single-port modulus, 4 ns ----
# L is the operand length in limbs. The modulus port is read NLIMBS^2 times per
# Montgomery multiply, so the prediction is that the behavioral initiation
# interval grows as 2L^2 per multiply (4L^2 per exponent bit) while the
# explicit one stays at 1.
for key_bits in (64, 128, 256, 512, 1024, 2048):
    L = key_bits // 32
    for desc in ("behavioral", "explicit"):
        variants.append(emit(desc, "L%d" % L, key_bits))

# ---- B. banking the modulus: the WIDE_MEM analogue ----
# One port per limb removes the queue, so the tool can collapse the reads. The
# rule says this is where the behavioral description should win.
for key_bits in (128, 256, 512):
    L = key_bits // 32
    variants.append(emit("behavioral", "L%d_bank" % L, key_bits, bank=True))
variants.append(emit("explicit", "L8_bank", 256, bank=True))

# ---- C. does the multiplier allocation pragma do anything? ----
# Same banked design, once with the allocation limit and once without. If the
# resource counts match, the pragma had no effect under a II=1 request.
variants.append(emit("behavioral", "L8_bank_mlimit", 256, bank=True,
                     mult_limit=1))

# ---- D. limb-width check at 512 bits ----
# Holds the ladder depth constant and varies only the per-multiply work.
variants.append(emit("behavioral", "W16", 512, limb_bits=16))
variants.append(emit("explicit",   "W16", 512, limb_bits=16))
variants.append(emit("behavioral", "W64", 512, limb_bits=64))
variants.append(emit("explicit",   "W64", 512, limb_bits=64))

# ---- E. clock robustness at 256 bits ----
for clk, tag in (("2.5ns", "ck2p5"), ("6ns", "ck6")):
    variants.append(emit("behavioral", "L8_" + tag, 256, clock=clk))
    variants.append(emit("explicit",   "L8_" + tag, 256, clock=clk))

with open(os.path.join(G, "variants.txt"), "w", newline="\n") as fh:
    fh.write("\n".join(variants) + "\n")

print("wrote %d configs" % len(variants))
for v in variants:
    print("  " + v)
