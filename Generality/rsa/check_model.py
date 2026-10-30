"""Validate the CIOS multiply, the ladder, and the explicit state machine
before spending Vitis time on them.

montmul_cios() mirrors rsa_behavioral.cpp statement for statement, with every
assignment masked to the limb width so limb overflow would show up here rather
than in hardware. run_explicit() mirrors rsa_explicit.cpp's phase machine and
counts transitions, so the measured step count can be compared against the
MM_STEPS formula in rsa_common.h.

Run with: py -3 check_model.py
"""
import re
import sys

E = 65537


def load_keys(path="rsa_keys.h"):
    """Pull the generated vectors back out of the header."""
    txt = open(path).read()
    keys, cur = {}, None
    for line in txt.splitlines():
        m = re.match(r"#(?:el)?if KEY_BITS == (\d+)", line)
        if m:
            cur = int(m.group(1))
            keys[cur] = {}
            continue
        m = re.match(r'#define RSA_(\w+)\s+"([0-9a-f]+)"', line)
        if m and cur is not None:
            keys[cur][m.group(1)] = int(m.group(2), 16)
    return keys


def to_limbs(x, nlimbs, w):
    mask = (1 << w) - 1
    return [(x >> (w * i)) & mask for i in range(nlimbs)]


def from_limbs(v, w):
    return sum(int(v[i]) << (w * i) for i in range(len(v)))


def montmul_cios(a, b, n, n0inv, nl, w):
    """CIOS Montgomery multiply, mirroring rsa_behavioral.cpp."""
    mask = (1 << w) - 1
    dmask = (1 << (2 * w)) - 1
    t = [0] * (nl + 2)

    for i in range(nl):
        bi = b[i]
        C = 0
        for j in range(nl):
            p = a[j] * bi + t[j] + C
            assert p <= dmask, "multiply pass overflowed the double limb"
            t[j] = p & mask
            C = p >> w
        q = t[nl] + C
        assert q <= dmask
        t[nl] = q & mask
        t[nl + 1] = (q >> w) & mask

        m = (t[0] * n0inv) & mask
        C = 0
        for j in range(nl):
            p = m * n[j] + t[j] + C
            assert p <= dmask, "reduction pass overflowed the double limb"
            if j != 0:
                t[j - 1] = p & mask
            else:
                assert (p & mask) == 0, "reduction did not clear the low limb"
            C = p >> w
        q = t[nl] + C
        t[nl - 1] = q & mask
        t[nl] = (t[nl + 1] + (q >> w)) & mask

    # conditional subtraction
    u = [0] * nl
    borrow = 0
    for j in range(nl):
        s = t[j] - n[j] - borrow
        u[j] = s & mask
        borrow = 1 if t[j] < n[j] + borrow else 0
    ge = (t[nl] != 0) or (borrow == 0)
    return [u[j] if ge else t[j] for j in range(nl)]


def ladder(basev, nv, r2v, dv, n0inv, nl, w, key_bits):
    """Montgomery ladder, mirroring rsa_behavioral.cpp's EXP_LOOP."""
    one = [1] + [0] * (nl - 1)
    R0 = montmul_cios(one, r2v, nv, n0inv, nl, w)
    R1 = montmul_cios(basev, r2v, nv, n0inv, nl, w)
    for i in range(key_bits - 1, -1, -1):
        bit = (dv[i // w] >> (i % w)) & 1
        A = R1 if bit else R0
        B = R0 if bit else R1
        P = montmul_cios(A, B, nv, n0inv, nl, w)
        Q = montmul_cios(A, A, nv, n0inv, nl, w)
        R0, R1 = (P, Q) if bit else (Q, P)
    return montmul_cios(R0, one, nv, n0inv, nl, w)


PH_ZERO, PH_MUL, PH_MULC, PH_RED, PH_REDC, PH_SUB, PH_SEL, PH_DONE = range(8)
ST_IN0, ST_IN1, ST_LAD, ST_OUT = range(4)


def run_explicit(basev, nv, r2v, dv, n0inv, nl, w, key_bits):
    """Mirror rsa_explicit.cpp's phase machine and count transitions."""
    mask = (1 << w) - 1
    one = [1] + [0] * (nl - 1)
    t = [0] * (nl + 2)
    u = [0] * nl
    R0 = [0] * nl
    R1 = [0] * nl
    PP = [0] * nl
    res = [0] * nl
    opa = [0] * nl
    opb = [0] * nl
    C = mfac = borrow = half = bitval = 0
    ph, stage = PH_ZERO, ST_IN0
    i_out = j_in = ebit = 0

    steps = 0
    mm_steps = []            # transitions consumed by each Montgomery multiply
    this_mm = 0
    max_steps = (2 * key_bits + 3) * (1 + nl * (2 * nl + 2) + nl + 1) + 8

    while ph != PH_DONE:
        steps += 1
        this_mm += 1
        if steps > max_steps:
            raise AssertionError("machine did not terminate within MAX_STEPS")

        if ph == PH_ZERO:
            t = [0] * (nl + 2)
            i_out = j_in = 0
            C = 0
            if stage == ST_IN0:
                opa, opb = one[:], r2v[:]
            elif stage == ST_IN1:
                opa, opb = basev[:], r2v[:]
            elif stage == ST_LAD:
                if half == 0:
                    bitval = (dv[ebit // w] >> (ebit % w)) & 1
                    opa = R1[:] if bitval else R0[:]
                    opb = R0[:] if bitval else R1[:]
                else:
                    a = R1[:] if bitval else R0[:]
                    opa, opb = a[:], a[:]
            else:
                opa, opb = R0[:], one[:]
            ph = PH_MUL

        elif ph == PH_MUL:
            p = opa[j_in] * opb[i_out] + t[j_in] + C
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
                j_in = 0
                C = 0
                ph = PH_MUL

        elif ph == PH_SUB:
            s = t[j_in] - nv[j_in] - borrow
            u[j_in] = s & mask
            borrow = 1 if t[j_in] < nv[j_in] + borrow else 0
            if j_in == nl - 1:
                ph = PH_SEL
            else:
                j_in += 1

        else:   # PH_SEL
            ge = (t[nl] != 0) or (borrow == 0)
            val = [u[j] if ge else t[j] for j in range(nl)]
            mm_steps.append(this_mm)
            this_mm = 0
            if stage == ST_IN0:
                R0 = val
                stage, ph = ST_IN1, PH_ZERO
            elif stage == ST_IN1:
                R1 = val
                stage, ebit, half, ph = ST_LAD, key_bits - 1, 0, PH_ZERO
            elif stage == ST_LAD:
                if half == 0:
                    PP = val
                    half, ph = 1, PH_ZERO
                else:
                    R0 = [PP[j] if bitval else val[j] for j in range(nl)]
                    R1 = [val[j] if bitval else PP[j] for j in range(nl)]
                    if ebit == 0:
                        stage = ST_OUT
                    else:
                        ebit -= 1
                        half = 0
                    ph = PH_ZERO
            else:
                res = val
                ph = PH_DONE

    return res, steps, mm_steps


def main():
    keys = load_keys()
    widths = [int(a) for a in sys.argv[1:]] or [16, 32, 64]
    fails = 0

    for key_bits in sorted(keys):
        k = keys[key_bits]
        n, d, r2, enc, msg = k["N"], k["D"], k["R2"], k["ENC"], k["MSG"]
        assert pow(enc, d, n) == msg, "vector itself is wrong"
        assert r2 == pow(2, 2 * key_bits, n), "R^2 wrong"

        for w in widths:
            if key_bits % w:
                continue
            nl = key_bits // w
            if nl < 2:
                continue            # degenerate, not part of the sweep
            n0inv = (-pow(n, -1, 1 << w)) % (1 << w)
            assert (n * n0inv) % (1 << w) == ((1 << w) - 1), "n0inv wrong"

            nv = to_limbs(n, nl, w)
            basev = to_limbs(enc, nl, w)
            r2v = to_limbs(r2, nl, w)
            dv = to_limbs(d, nl, w)

            got = from_limbs(ladder(basev, nv, r2v, dv, n0inv, nl, w, key_bits), w)
            beh_ok = (got == msg)

            # the explicit machine is only run where it is cheap enough
            exp_note = "skipped"
            if key_bits <= 256:
                res, steps, mm = run_explicit(basev, nv, r2v, dv, n0inv,
                                              nl, w, key_bits)
                exp_ok = (from_limbs(res, w) == msg)
                formula = 1 + nl * (2 * nl + 2) + nl + 1
                n_mm = 2 * key_bits + 3
                same = all(s == formula for s in mm)
                exp_note = "ok" if exp_ok else "WRONG"
                if not exp_ok:
                    fails += 1
                exp_note += (", %d transitions, %d multiplies, "
                             "%d per multiply (formula %d) %s"
                             % (steps, len(mm), mm[0], formula,
                                "match" if same and len(mm) == n_mm else "MISMATCH"))
                if not (same and len(mm) == n_mm):
                    fails += 1

            if not beh_ok:
                fails += 1
            print("%5d bits, %2d-bit limbs, L=%-3d behavioral %-5s explicit %s"
                  % (key_bits, w, nl, "ok" if beh_ok else "WRONG", exp_note))

    print("\n%s" % ("all models agree with the vectors"
                    if fails == 0 else "%d FAILURES" % fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
