#!/usr/bin/env python3
"""Compare two dsp_matrix.sh output directories sample by sample.

    tests/dsp_compare.py DIR_A DIR_B [--label-a A --label-b B]

For every case: bit-identical or not; if not, how many samples differ, the
largest absolute difference and its level in dBFS, the largest difference in
float ULPs, and the difference energy relative to the signal (dB). Also diffs
the DSP parameter dumps (preset parsing). Exit status 0 only if all identical.
"""
import argparse, array, math, os, struct, sys

def load(path):
    a = array.array("f")
    with open(path, "rb") as f:
        a.frombytes(f.read())
    if sys.byteorder != "little":
        a.byteswap()
    return a

def ulps(x, y):
    ix = struct.unpack("<i", struct.pack("<f", x))[0]
    iy = struct.unpack("<i", struct.pack("<f", y))[0]
    if ix < 0: ix = -0x80000000 - ix
    if iy < 0: iy = -0x80000000 - iy
    return abs(ix - iy)

def db(v):
    return -math.inf if v <= 0 else 20 * math.log10(v)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a"); ap.add_argument("b")
    ap.add_argument("--label-a", default="A"); ap.add_argument("--label-b", default="B")
    args = ap.parse_args()

    cases = sorted(f[:-4] for f in os.listdir(args.a) if f.endswith(".f32"))
    identical = 0
    worst_db = -math.inf
    print(f"{'case':24} {'result':10} {'differ':>9} {'max|diff|':>11} {'dBFS':>8} {'ulps':>8} {'err/sig dB':>10}  params")
    for c in cases:
        pa, pb = os.path.join(args.a, c + ".f32"), os.path.join(args.b, c + ".f32")
        if not os.path.exists(pb):
            print(f"{c:24} MISSING in {args.label_b}"); continue
        A, B = load(pa), load(pb)
        params_same = open(os.path.join(args.a, c + ".params")).read() == open(os.path.join(args.b, c + ".params")).read()
        ptxt = "same" if params_same else "DIFFER"
        bad = [x for x in A if not math.isfinite(x)] + [x for x in B if not math.isfinite(x)]
        if len(A) != len(B):
            print(f"{c:24} LENGTH {len(A)} vs {len(B)}  params {ptxt}"); continue
        if A.tobytes() == B.tobytes() and not bad:
            identical += 1
            print(f"{c:24} {'IDENTICAL':10} {0:9d} {0:11.3g} {'-inf':>8} {0:8d} {'-inf':>10}  {ptxt}")
            continue
        differ, maxd, maxu, err, sig = 0, 0.0, 0, 0.0, 0.0
        for x, y in zip(A, B):
            sig += x * x
            if x != y:
                differ += 1
                d = abs(x - y)
                err += d * d
                if d > maxd: maxd = d
                u = ulps(x, y)
                if u > maxu: maxu = u
        rel = 10 * math.log10(err / sig) if sig > 0 and err > 0 else -math.inf
        worst_db = max(worst_db, db(maxd))
        print(f"{c:24} {'differs':10} {differ:9d} {maxd:11.3g} {db(maxd):8.1f} {maxu:8d} {rel:10.1f}  {ptxt}"
              + (f"  NON-FINITE x{len(bad)}" if bad else ""))
    print(f"\n{identical}/{len(cases)} cases bit-identical ({args.label_a} vs {args.label_b})"
          + ("" if identical == len(cases) else f"; largest difference {worst_db:.1f} dBFS"))
    return 0 if identical == len(cases) else 1

if __name__ == "__main__":
    sys.exit(main())
