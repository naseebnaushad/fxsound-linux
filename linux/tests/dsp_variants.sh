#!/bin/sh
# Build the DSP with several compiler settings and compare each against the
# shipping build (-O2) on the full dsp_matrix.sh. Shows how sensitive the DSP's
# output is to floating-point code generation, i.e. what to expect from a
# different compiler (MSVC), and catches undefined behaviour (UBSan).
#
#   tests/dsp_variants.sh OUTDIR        (from linux/)
set -u
out=$1
presets=../Installer/Resources/Factsoft
mkdir -p "$out"
jobs=$(nproc)

variant() { # name, then make variable assignments
	name=$1; shift
	echo "=== $name: $*"
	make -s -j"$jobs" BUILD="build-v-$name" "$@" "build-v-$name/dfx_process" > "$out/$name-build.log" 2>&1 \
		|| { echo "build failed, see $out/$name-build.log"; return; }
	UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0 \
		tests/dsp_matrix.sh "$out/$name" "$presets" "build-v-$name/dfx_process" > /dev/null 2> "$out/$name-run.err"
	tests/dsp_compare.py "$out/O2" "$out/$name" --label-a O2 --label-b "$name" > "$out/$name-compare.txt"
	tail -1 "$out/$name-compare.txt"
}

make -s -j"$jobs" build/dfx_process && tests/dsp_matrix.sh "$out/O2" "$presets" build/dfx_process > /dev/null
variant O0      DSP_OPT=-O0
variant O3      DSP_OPT=-O3
variant native  "DSP_OPT=-O2 -march=native"
variant nocontract "DSP_OPT=-O2 -ffp-contract=off"
variant ubsan   "DSP_OPT=-O1 -g" CC="gcc -fsanitize=undefined" CXX="g++ -fsanitize=undefined"
echo "=== UBSan reports (unique):"
grep -h "runtime error" "$out"/ubsan/*.log 2>/dev/null | sed 's/^.*\.\.\/dsp/dsp/' | sort | uniq -c | sort -rn | head -40
