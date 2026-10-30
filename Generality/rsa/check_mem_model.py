"""Validate the slot-addressed, in-place ladder used by the port-bound variant.

The port-bound description keeps all big-integer state in one single-port
memory and never copies between slots: the exponent bit chooses which slot each
Montgomery multiply reads and which it writes. That makes the two multiplies
per bit write in place, so this script exists to prove the aliasing is safe
before any of it is synthesized.

It also mirrors the explicit machine's phase sequence, including the extra
operand-fetch and write-back phases the single port forces, and checks the
transition count against the MM_STEPS_MEM formula.

Run with: py -3 check_mem_model.py
"""
import sys

from check_model import load_keys, to_limbs, from_limbs

S_R0, S_R1, S_ONE, S_R2, S_BASE = range(5)
NSLOTS = 5


def montmul_slots(W, sa, sb, sdst, nv, n0inv, nl, w):
    """CIOS multiply reading slots sa, sb of W and writing slot sdst."""
    mask = (1 << w) - 1
    t = [0] * (nl + 2)
    for i in range(nl):
        bi = W[sb * nl + i]
        C = 0
        for j in range(nl):
            p = W[sa * nl + j] * bi + t[j] + C
            t[j] = p & mask
            C = p >> w
        q = t[nl] + C
        t[nl] = q & mask
        t[nl + 1] = (q >> w) & mask

        m = (t[0] * n0inv) & mask
        C = 0
        for j in range(nl):
            p = m * nv[j] + t[j] + C
            if j != 0:
                t[j - 1] = p & mask
            C = p >> w
        q = t[nl] + C
        t[nl - 1] = q & mask
        t[nl] = (t[nl + 1] + (q >> w)) & mask

    u = [0] * nl
    borrow = 0
    for j in range(nl):
        s = t[j] - nv[j] - borrow
        u[j] = s & mask
        borrow = 1 if t[j] < nv[j] + borrow else 0
    ge = (t[nl] != 0) or (borrow == 0)
    # every read above has already happened, so writing slot sdst in place is safe
    for j in range(nl):
        W[sdst * nl + j] = u[j] if ge else t[j]


def ladder_slots(basev, nv, r2v, dv, n0inv, nl, w, key_bits):
    W = [0] * (NSLOTS * nl)
    W[S_ONE * nl] = 1
    for j in range(nl):
        W[S_R2 * nl + j] = r2v[j]
        W[S_BASE * nl + j] = basev[j]

    montmul_slots(W, S_ONE, S_R2, S_R0, nv, n0inv, nl, w)
    montmul_slots(W, S_BASE, S_R2, S_R1, nv, n0inv, nl, w)

    for i in range(key_bits - 1, -1, -1):
        bit = (dv[i // w] >> (i % w)) & 1
        if bit == 0:
            # R1 = R0*R1 then R0 = R0*R0; the second still reads the old R0
            montmul_slots(W, S_R0, S_R1, S_R1, nv, n0inv, nl, w)
            montmul_slots(W, S_R0, S_R0, S_R0, nv, n0inv, nl, w)
        else:
            # R0 = R1*R0 then R1 = R1*R1; the second still reads the old R1
            montmul_slots(W, S_R1, S_R0, S_R0, nv, n0inv, nl, w)
            montmul_slots(W, S_R1, S_R1, S_R1, nv, n0inv, nl, w)

    montmul_slots(W, S_R0, S_ONE, S_R0, nv, n0inv, nl, w)
    return [W[S_R0 * nl + j] for j in range(nl)]


PH_ZERO, PH_FETCHB, PH_MUL, PH_MULC, PH_RED, PH_REDC, PH_SUB, PH_WRITE, \
    PH_SEL, PH_DONE = range(10)
ST_IN0, ST_IN1, ST_LAD, ST_OUT = range(4)


def run_explicit_mem(basev, nv, r2v, dv, n0inv, nl, w, key_bits):
    """Mirror the port-bound explicit machine and count transitions.

    At most one read of the working memory happens per transition: the operand
    limb b[i] is fetched into a register once per outer pass, and the result is
    written back one limb per transition.
    """
    mask = (1 << w) - 1
    W = [0] * (NSLOTS * nl)
    W[S_ONE * nl] = 1
    for j in range(nl):
        W[S_R2 * nl + j] = r2v[j]
        W[S_BASE * nl + j] = basev[j]

    t = [0] * (nl + 2)
    u = [0] * nl
    C = mfac = breg = borrow = ge = 0
    sa = sb = sdst = 0
    ph, stage = PH_ZERO, ST_IN0
    i_out = j_in = ebit = 0
    half = bitval = 0

    steps = 0
    mm = []
    this_mm = 0
    formula = 1 + nl * (2 * nl + 3) + nl + nl + 1
    cap = (2 * key_bits + 3) * formula + 8

    while ph != PH_DONE:
        steps += 1
        this_mm += 1
        if steps > cap:
            raise AssertionError("machine did not terminate")

        if ph == PH_ZERO:
            t = [0] * (nl + 2)
            i_out = j_in = 0
            C = 0
            if stage == ST_IN0:
                sa, sb, sdst = S_ONE, S_R2, S_R0
            elif stage == ST_IN1:
                sa, sb, sdst = S_BASE, S_R2, S_R1
            elif stage == ST_LAD:
                if half == 0:
                    bitval = (dv[ebit // w] >> (ebit % w)) & 1
                    if bitval == 0:
                        sa, sb, sdst = S_R0, S_R1, S_R1
                    else:
                        sa, sb, sdst = S_R1, S_R0, S_R0
                else:
                    if bitval == 0:
                        sa, sb, sdst = S_R0, S_R0, S_R0
                    else:
                        sa, sb, sdst = S_R1, S_R1, S_R1
            else:
                sa, sb, sdst = S_R0, S_ONE, S_R0
            ph = PH_FETCHB

        elif ph == PH_FETCHB:
            breg = W[sb * nl + i_out]
            j_in = 0
            C = 0
            ph = PH_MUL

        elif ph == PH_MUL:
            p = W[sa * nl + j_in] * breg + t[j_in] + C
            t[j_in] = p & mask
            C = p >> w
            if j_in == nl - 1:
                ph = PH_MULC
            else:
                j_in += 1

        elif ph == PH_MULC:
            q = t[nl] + C
            t[nl] = q & mask
            t[nl + 1] = (q >> w) & mask
            mfac = (t[0] * n0inv) & mask
            C = 0
            j_in = 0
            ph = PH_RED

        elif ph == PH_RED:
            p = mfac * nv[j_in] + t[j_in] + C
            if j_in != 0:
                t[j_in - 1] = p & mask
            C = p >> w
            if j_in == nl - 1:
                ph = PH_REDC
            else:
                j_in += 1

        elif ph == PH_REDC:
            q = t[nl] + C
            t[nl - 1] = q & mask
            t[nl] = (t[nl + 1] + (q >> w)) & mask
            if i_out == nl - 1:
                ph, j_in, borrow = PH_SUB, 0, 0
            else:
                i_out += 1
                ph = PH_FETCHB

        elif ph == PH_SUB:
            s = t[j_in] - nv[j_in] - borrow
            u[j_in] = s & mask
            borrow = 1 if t[j_in] < nv[j_in] + borrow else 0
            if j_in == nl - 1:
                ge = 1 if (t[nl] != 0 or borrow == 0) else 0
                ph, j_in = PH_WRITE, 0
            else:
                j_in += 1

        elif ph == PH_WRITE:
            W[sdst * nl + j_in] = u[j_in] if ge else t[j_in]
            if j_in == nl - 1:
                ph = PH_SEL
            else:
                j_in += 1

        else:   # PH_SEL
            mm.append(this_mm)
            this_mm = 0
            if stage == ST_IN0:
                stage, ph = ST_IN1, PH_ZERO
            elif stage == ST_IN1:
                stage, ebit, half, ph = ST_LAD, key_bits - 1, 0, PH_ZERO
            elif stage == ST_LAD:
                if half == 0:
                    half, ph = 1, PH_ZERO
                else:
                    if ebit == 0:
                        stage = ST_OUT
                    else:
                        ebit -= 1
                        half = 0
                    ph = PH_ZERO
            else:
                ph = PH_DONE

    res = [W[S_R0 * nl + j] for j in range(nl)]
    return res, steps, mm, formula


def main():
    keys = load_keys()
    fails = 0
    for key_bits in sorted(keys):
        k = keys[key_bits]
        n, d, r2, enc, msg = k["N"], k["D"], k["R2"], k["ENC"], k["MSG"]
        for w in (32,):
            nl = key_bits // w
            if nl < 2:
                continue
            n0inv = (-pow(n, -1, 1 << w)) % (1 << w)
            nv = to_limbs(n, nl, w)
            basev = to_limbs(enc, nl, w)
            r2v = to_limbs(r2, nl, w)
            dv = to_limbs(d, nl, w)

            got = from_limbs(ladder_slots(basev, nv, r2v, dv, n0inv,
                                          nl, w, key_bits), w)
            beh_ok = (got == msg)
            if not beh_ok:
                fails += 1

            note = "skipped"
            if key_bits <= 256:
                res, steps, mm, formula = run_explicit_mem(
                    basev, nv, r2v, dv, n0inv, nl, w, key_bits)
                ok = (from_limbs(res, w) == msg)
                same = all(s == formula for s in mm) and len(mm) == 2 * key_bits + 3
                if not ok or not same:
                    fails += 1
                note = ("%s, %d transitions, %d per multiply (formula %d) %s"
                        % ("ok" if ok else "WRONG", steps, mm[0], formula,
                           "match" if same else "MISMATCH"))

            print("%5d bits, L=%-3d in-place ladder %-5s explicit-mem %s"
                  % (key_bits, nl, "ok" if beh_ok else "WRONG", note))

    print("\n%s" % ("port-bound models agree with the vectors"
                    if fails == 0 else "%d FAILURES" % fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
