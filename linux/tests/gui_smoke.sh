#!/bin/sh
# GUI smoke test: start FxSound with an isolated HOME, drive it through the
# single-instance command line (as compositor keybindings would), play a quiet
# tone through it, then SIGTERM it and check the default sink was handed back.
#
#   tests/gui_smoke.sh [path/to/FxSound]   (run from linux/, after `make stage`)
set -u
APP=${1:-build/stage/FxSound}
OUT=${OUT:-$(mktemp -d)}
export HOME="$OUT/home" XDG_CONFIG_HOME="$OUT/home/.config"
mkdir -p "$XDG_CONFIG_HOME"

before=$(pw-metadata 0 default.configured.audio.sink | tail -1)

"$APP" > "$OUT/app.log" 2>&1 &
pid=$!
sleep 5

fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
default_sink() { pw-metadata 0 default.configured.audio.sink | tail -1; }

check "process running" "kill -0 $pid"
check "FxSound is the default sink" "default_sink | grep -q fxsound_sink"

# A quiet 2 s tone through the processor (exercises the DSP and the visualizer).
if command -v pw-play >/dev/null; then
	python3 - "$OUT/tone.wav" <<'EOF'
import math, struct, sys, wave
w = wave.open(sys.argv[1], "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
w.writeframes(b"".join(struct.pack("<hh", s, s) for s in
    (int(800 * math.sin(2 * math.pi * 440 * i / 48000)) for i in range(96000))))
EOF
	pw-play --target fxsound_sink "$OUT/tone.wav" &
fi

status() { "$APP" --status 2>/dev/null; }
preset() { status | sed -n 's/.*"selected_preset": "\([^"]*\)".*/\1/p'; }

check "--status answers through the running instance" "status | grep -q '\"version\"'"
p0=$(preset)
"$APP" --next_preset; "$APP" --next_preset; "$APP" --previous_preset
p1=$(preset)
check "presets step ($p0 -> $p1)" "[ -n \"$p1\" ] && [ \"$p0\" != \"$p1\" ]"
"$APP" --previous_preset
check "preset back to $p0" "[ \"\$(preset)\" = \"$p0\" ]"

"$APP" --power=0; sleep 1   # docs/COMMAND_LINE_OPTIONS.md: values attach with '='
check "power off hands the default sink back" "! default_sink | grep -q fxsound_sink"
"$APP" --power=1; sleep 1
check "power on takes it again" "default_sink | grep -q fxsound_sink"

for cmd in --toggle_window --toggle_window ""; do
	"$APP" $cmd > /dev/null 2>&1
	sleep 0.7
	check "after '${cmd:-<relaunch>}' still running" "kill -0 $pid"
done
wait 2>/dev/null & sleep 1

kill -TERM $pid
wait $pid
code=$?
check "clean exit on SIGTERM (code $code)" "[ $code -eq 0 ]"
check "default sink handed back" "[ \"\$(default_sink)\" = \"\$before\" ] || ! default_sink | grep -q fxsound_sink"
check "no sanitizer errors" "! grep -q 'ERROR: AddressSanitizer' $OUT/app.log"
echo "log: $OUT/app.log"
exit $fail
