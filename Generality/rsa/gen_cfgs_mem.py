"""Write the Vitis HLS config files for the port-bound RSA variants.

Kept separate from gen_cfgs.py so it can run while the register-file sweep is
still going, without rewriting any config that sweep is reading.

Run with: py -3 gen_cfgs_mem.py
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


def emit(desc, variant, key_bits, limb_bits=32, bank=False, clock="4ns"):
    flags = "-DKEY_BITS=%d -DLIMB_BITS=%d -DMEM_VARIANT" % (key_bits, limb_bits)
    if bank:
        flags += " -DBANK_W"
    name = "syn_%s_%s.cfg" % (desc, variant)
    with open(os.path.join(G, name), "w", newline="\n") as fh:
        fh.write(TEMPLATE % dict(part=PART, clock=clock, g=G,
                                 flags=flags, desc=desc))
    return "%s_%s" % (desc, variant)


variants = []

# ---- scaling sweep with the single-port working memory ----
# The behavioral iteration makes 2*(L^2 + 2L) accesses to a resource that serves
# one per cycle, so the prediction is a quadratic initiation interval against a
# flat 1 for the explicit description.
for key_bits in (64, 128, 256, 512, 1024, 2048):
    L = key_bits // 32
    for desc in ("behavioral_mem", "explicit_mem"):
        variants.append(emit(desc, "L%d" % L, key_bits))

# ---- banking the working memory: one port per limb ----
for key_bits in (128, 256, 512):
    L = key_bits // 32
    variants.append(emit("behavioral_mem", "L%d_bank" % L, key_bits, bank=True))
variants.append(emit("explicit_mem", "L8_bank", 256, bank=True))

# ---- clock robustness at 256 bits ----
for clk, tag in (("2.5ns", "ck2p5"), ("6ns", "ck6")):
    variants.append(emit("behavioral_mem", "L8_" + tag, 256, clock=clk))
    variants.append(emit("explicit_mem",   "L8_" + tag, 256, clock=clk))

with open(os.path.join(G, "variants_mem.txt"), "w", newline="\n") as fh:
    fh.write("\n".join(variants) + "\n")

print("wrote %d configs" % len(variants))
for v in variants:
    print("  " + v)
