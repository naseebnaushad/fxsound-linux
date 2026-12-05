#!/bin/sh
# How much does the DSP output move if the math library differs by one ULP
# (as MSVC's CRT may from glibc)? Builds dfx_process with every transcendental
# nudged by 1 ULP (tests/ulp_perturb.c) and compares it with the normal build
# on identical input (generated once by the normal build).
#
#   tests/dsp_libm_sensitivity.sh OUTDIR     (from linux/)
set -eu
out=$1; presets=../Installer/Resources/Factsoft
mkdir -p "$out/in"
make -s build/dfx_process
fns="sin cos exp log10 pow asinf atan2f cosf expf log10f powf tanf"
wrap=$(for f in $fns; do printf -- '-Wl,--wrap=%s ' "$f"; done)
gcc -O2 -c tests/ulp_perturb.c -o build/ulp_perturb.o
# shellcheck disable=SC2086
g++ -std=gnu++17 -O2 -I../dsp/include tools/dfx_process.cpp build/ulp_perturb.o build/libdfxdsp.a $wrap -o build/dfx_process_ulp

for r in 44100 48000 96000; do build/dfx_process "$out/in/in-$r.f32" $r - --gen-only; done
export INPUT_DIR="$out/in"
tests/dsp_matrix.sh "$out/ref" "$presets" build/dfx_process > /dev/null
tests/dsp_matrix.sh "$out/ulp" "$presets" build/dfx_process_ulp > /dev/null
tests/dsp_compare.py "$out/ref" "$out/ulp" --label-a glibc --label-b "1-ulp libm" || true

echo "### perturbed libm calls (no audio = setup only, then 10 s of audio):"
XDG_CONFIG_HOME="$out/cnt" ULP_COUNT=1 build/dfx_process_ulp "$out/cnt.f32" 48000 "$presets/12.fac" --in /dev/null
XDG_CONFIG_HOME="$out/cnt" ULP_COUNT=1 build/dfx_process_ulp "$out/cnt.f32" 48000 "$presets/12.fac" --in "$out/in/in-48000.f32"
