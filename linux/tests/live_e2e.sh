#!/usr/bin/env bash
# Live end-to-end test of the PipeWire engine, inaudible: it never changes the
# system default output. It creates a temporary null sink, runs fxsound-cli
# with --keep-default --output <null sink>, plays a test tone into
# "FxSound Audio Enhancer" and records what reaches the null sink.
#
#   tests/live_e2e.sh [path/to/fxsound-cli]
set -euo pipefail
cli=$(realpath "${1:-build/fxsound-cli}")
work=$(mktemp -d)
trap 'pw-cli destroy "$null_id" >/dev/null 2>&1 || true; pkill -f "$cli --keep-default" 2>/dev/null || true; rm -rf "$work"' EXIT

python3 -I - "$work/tone.wav" <<'EOF'
import math, struct, sys, wave
rate, secs = 48000, 4
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
    frames = bytearray()
    for n in range(rate * secs):
        s = 0.125 * math.sin(2 * math.pi * 100 * n / rate) + 0.125 * math.sin(2 * math.pi * 3000 * n / rate)
        v = int(max(-1.0, min(1.0, s)) * 32767)
        frames += struct.pack("<hh", v, v)
    w.writeframes(bytes(frames))
EOF

pw-cli create-node adapter '{ factory.name=support.null-audio-sink node.name=fxtest_null node.description="FxSound test null sink" media.class=Audio/Sink object.linger=true audio.position=[FL FR] priority.session=0 priority.driver=0 }' >/dev/null
sleep 0.5
null_id=$(pw-cli ls Node | awk '/^\s*id [0-9]+/{id=$2} /node.name = "fxtest_null"/{sub(",","",id); print id}')
[[ -n $null_id ]] || { echo "could not create null sink"; exit 1; }

measure() {
	local label=$1; shift
	"$cli" --keep-default --output fxtest_null --seconds 8 "$@" >"$work/cli-$label.log" 2>&1 &
	local pid=$!
	sleep 1.5
	pw-record -P '{ stream.capture.sink=true }' --target fxtest_null --rate 48000 --channels 2 --format s16 "$work/rec-$label.wav" &
	local rec=$!
	sleep 0.5
	pw-play --target fxsound_sink "$work/tone.wav"
	sleep 0.3
	kill -INT "$rec" 2>/dev/null; wait "$rec" 2>/dev/null || true
	wait "$pid" || true
}

measure bypass --bypass
measure fx --fidelity 8 --bass 10 --boost 5

python3 -I - "$work/rec-bypass.wav" "$work/rec-fx.wav" <<'EOF'
import cmath, math, struct, sys, wave
def load(p):
    with wave.open(p) as w:
        d = w.readframes(w.getnframes())
    s = struct.unpack("<%dh" % (len(d) // 2), d)
    return [x / 32768 for x in s[0::2]]
def band(sig, f, rate=48000):
    # Goertzel magnitude at f over the loudest 1 s window.
    n = rate
    best = 0
    for start in range(0, max(1, len(sig) - n), rate // 2):
        seg = sig[start:start + n]
        if len(seg) < n: break
        k = 2 * math.cos(2 * math.pi * f / rate); s1 = s2 = 0.0
        for x in seg:
            s0 = x + k * s1 - s2; s2 = s1; s1 = s0
        best = max(best, math.sqrt(s1 * s1 + s2 * s2 - k * s1 * s2) / (n / 2))
    return best
def rms(sig): return math.sqrt(sum(x * x for x in sig) / max(1, len(sig)))
by, fx = load(sys.argv[1]), load(sys.argv[2])
ok = True
for name, sig in (("bypass", by), ("fx", fx)):
    print(f"{name:7s} rms={rms(sig):.4f} 100Hz={band(sig,100):.4f} 3kHz={band(sig,3000):.4f}")
b100, f100 = band(by, 100), band(fx, 100)
if b100 < 0.05:
    print("FAIL: tone did not pass through FxSound in bypass"); ok = False
elif abs(b100 - 0.125) > 0.03:
    print(f"FAIL: bypass not transparent (100 Hz = {b100:.3f}, expected 0.125)"); ok = False
if f100 < b100 * 1.2:
    print("FAIL: effects did not boost bass"); ok = False
print("LIVE E2E PASSED" if ok else "LIVE E2E FAILED")
sys.exit(0 if ok else 1)
EOF
