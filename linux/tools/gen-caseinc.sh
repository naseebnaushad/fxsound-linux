#!/usr/bin/env bash
# The Windows sources #include headers with inconsistent capitalisation
# ("pwav.h" for Pwav.h). Windows filesystems ignore case; Linux does not.
# For every quoted include that has no exact-case match in the source tree,
# create a symlink with the requested spelling that points at the real file.
#
#   gen-caseinc.sh <out-dir> <source-dir>...
set -euo pipefail
out=$1; shift
mkdir -p "$out"

mapfile -t headers < <(find "$@" -type f \( -iname '*.h' -o -iname '*.hpp' \))
declare -A exact lower
for h in "${headers[@]}"; do
	b=$(basename "$h")
	exact[$b]=1
	lower[${b,,}]=$(realpath "$h")
done

grep -rhoE '^\s*#\s*include\s*"[^"]+"' "$@" --include='*.c' --include='*.cpp' --include='*.h' \
	| sed -E 's/.*"([^"]+)".*/\1/' | sort -u | while IFS= read -r inc; do
	if [[ $inc == *\\* ]]; then
		# Windows path separator: Linux allows '\' in a filename, so a symlink
		# literally named "a\b\c.h" satisfies the include unchanged.
		b=$(basename "${inc//\\//}")
		target=${lower[${b,,}]:-}
		[[ -n $target ]] && ln -sfn "$target" "$out/$inc"
		continue
	fi
	b=$(basename "$inc")
	[[ -n ${exact[$b]:-} ]] && continue
	target=${lower[${b,,}]:-}
	[[ -z $target ]] && continue
	ln -sfn "$target" "$out/$b"
done
