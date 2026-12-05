#!/bin/sh
# Run the DSP comparison matrix with one build of dfx_process.
#
#   tests/dsp_matrix.sh OUTDIR PRESET_DIR CMD [ARGS...]
#
# CMD is the dfx_process binary, optionally behind a launcher (e.g. `wine
# dfx_process.exe`). Every case starts from a fresh DSP state: on Linux a new
# XDG_CONFIG_HOME; set RESET_CMD to also clear e.g. a Wine registry key.
# INPUT_DIR=dir with in-<rate>.f32 files (from `dfx_process F RATE - --gen-only`)
# feeds the same input to every build; otherwise each build generates it.
# Compare two OUTDIRs with tests/dsp_compare.py.
set -eu
out=$1; presets=$2; shift 2
mkdir -p "$out"

run() { # name rate preset [options]
	name=$1 rate=$2 preset=$3; shift 3
	export XDG_CONFIG_HOME="$out/cfg-$name"
	rm -rf "$XDG_CONFIG_HOME"; mkdir -p "$XDG_CONFIG_HOME"
	if [ -n "${RESET_CMD:-}" ]; then sh -c "$RESET_CMD" >/dev/null 2>&1 || true; fi
	in=""
	if [ -n "${INPUT_DIR:-}" ]; then in="--in $INPUT_DIR/in-$rate.f32"; fi
	# shellcheck disable=SC2086
	"$CMD" $CMD_ARGS "$out/$name.f32" "$rate" "$preset" "$@" $in --params "$out/$name.params" \
		> "$out/$name.log" 2>&1 || { echo "FAILED: $name"; cat "$out/$name.log"; exit 1; }
}
CMD=$1; shift; CMD_ARGS="$*"

for p in "$presets"/*.fac; do
	base=$(basename "$p" .fac)
	run "preset-$base-48k" 48000 "$p"
done
run preset-1-44k        44100 "$presets/1.fac"
run preset-5-96k        96000 "$presets/5.fac"
run bypass-48k          48000 "$presets/1.fac" --bypass
run effects-max-48k     48000 - --effects 10,10,10,10,10
run effects-zero-48k    48000 - --effects 0,0,0,0,0
run effects-mid-44k     44100 - --effects 3,7,2,9,5
run preset-3-bands5     48000 "$presets/3.fac" --bands 5
run preset-3-bands31    48000 "$presets/3.fac" --bands 31
run preset-5-block37    48000 "$presets/5.fac" --block 37
run preset-5-block4096  48000 "$presets/5.fac" --block 4096
for e in 0 1 2 3 4; do  # each effect alone at 10, flat EQ
	v=$(echo 0,0,0,0,0 | awk -F, -v i=$e 'BEGIN{OFS=","}{$(i+1)=10; print}')
	run "solo-effect$e-48k" 48000 - --effects "$v"
done
run solo-eq12-48k       48000 "$presets/12.fac" --effects 0,0,0,0,0
echo "matrix done: $(ls "$out"/*.f32 | wc -l) outputs in $out"
