#!/usr/bin/env python3
"""Explain a sample-level difference between two dfx_process outputs of the
built-in test signal: is it a different *sound* (frequency response, level)
or only a phase/ringing difference that sample-by-sample comparison
exaggerates?

    tests/dsp_response_diff.py A.f32 B.f32 RATE

Reports, per segment of the test signal, the error/signal ratio and level
difference; across the 20 Hz-20 kHz sweep, the response difference per
1/3 octave; and level/phase of each multitone frequency (Goertzel).
"""
import array, cmath, math, sys

def load(p):
    a = array.array("f"); a.frombytes(open(p, "rb").read()); return a

def db(x): return -math.inf if x <= 0 else 10 * math.log10(x)

def goertzel(x, f, rate):
    w = 2 * math.pi * f / rate
    acc = 0j
    for i, v in enumerate(x):
        acc += v * cmath.exp(-1j * w * i)
    return acc

def main():
    A, B, rate = load(sys.argv[1]), load(sys.argv[2]), int(sys.argv[3])
    segs = [("sweep", 3), ("noise", 2), ("multitone", 2), ("impulses", 1), ("dynamics", 2)]
    pos = 0
    print(f"{'segment':10} {'err/sig dB':>10} {'level diff dB (L, R)':>22}")
    bounds = {}
    for name, secs in segs:
        n = secs * rate
        bounds[name] = (pos, pos + n)
        for_err = sig = 0.0
        lv = []
        for ch in (0, 1):
            ea = eb = 0.0
            for i in range(pos, pos + n):
                a, b = A[2 * i + ch], B[2 * i + ch]
                ea += a * a; eb += b * b; for_err += (a - b) ** 2; sig += a * a
            lv.append(db(eb) - db(ea) if ea > 0 else 0.0)
        print(f"{name:10} {db(for_err) - db(sig):10.1f} {lv[0]:+11.4f} {lv[1]:+10.4f}")
        pos += n

    # Sweep: f(t) = 20 * 1000^(t/3s); compare RMS per 1/3 octave of instantaneous frequency.
    s0, s1 = bounds["sweep"]
    n = s1 - s0
    worst = (0.0, 0.0)
    rows = []
    edges = [20 * 2 ** (k / 3) for k in range(0, 31)]  # 20 Hz .. ~20 kHz
    for lo, hi in zip(edges, edges[1:]):
        i0 = s0 + int(n * math.log(lo / 20) / math.log(1000))
        i1 = s0 + int(n * math.log(hi / 20) / math.log(1000))
        ea = sum(A[2 * i] ** 2 + A[2 * i + 1] ** 2 for i in range(i0, i1))
        eb = sum(B[2 * i] ** 2 + B[2 * i + 1] ** 2 for i in range(i0, i1))
        d = db(eb) - db(ea)
        rows.append((math.sqrt(lo * hi), d))
        if abs(d) > abs(worst[1]): worst = (math.sqrt(lo * hi), d)
    print(f"\nsweep response difference: max |{worst[1]:.4f}| dB at {worst[0]:.0f} Hz")
    print("  " + "  ".join(f"{f:.0f}Hz:{d:+.3f}" for f, d in rows[::3]))

    # Multitone: level and phase per tone (last second, steady state).
    m0, m1 = bounds["multitone"]
    m0 = m1 - rate
    print("\nmultitone (L channel)  level diff dB   phase diff deg")
    for f in (60, 440, 3000, 9000):
        ga = goertzel([A[2 * i] for i in range(m0, m1)], f, rate)
        gb = goertzel([B[2 * i] for i in range(m0, m1)], f, rate)
        lvl = 20 * math.log10(abs(gb) / abs(ga))
        ph = math.degrees(cmath.phase(gb / ga))
        print(f"  {f:5d} Hz            {lvl:+10.5f}   {ph:+10.4f}")

if __name__ == "__main__":
    main()
