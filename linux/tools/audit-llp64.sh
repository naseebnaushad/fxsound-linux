#!/bin/sh
# List constructs in the DSP sources whose meaning can differ between a real
# 32-bit `long` (Windows LLP64) and the Linux build's `#define long int`
# (FXSOUND_LLP64). Each hit needs a human (or reviewer) look; see README.
#
#   tools/audit-llp64.sh            (from linux/)
cd "$(dirname "$0")/.." || exit 1
DSP=../dsp
files=$( (sed 's|^|'$DSP'/|' dsp-sources.txt; \
          echo ../audiopassthru/src/MTH/MthUtil.cpp ../audiopassthru/src/MTH/Mthfreq.cpp ../audiopassthru/src/MTH/MthBuffer.cpp; \
          find $DSP -name '*.h') | sort -u)
# Drop comments roughly: // to end of line (keeps line numbers).
g() { grep -nE "$1" $files 2>/dev/null | sed 's|^\.\./||' | grep -vE '^[^:]+:[0-9]+:\s*(//|\*|/\*)'; }

echo "== 1. casts between pointers and long (truncated to 32 bits under the #define)"
g '\(\s*(unsigned\s+)?long\s*\)\s*&?\s*[a-zA-Z_][a-zA-Z_0-9]*\s*(->|\[|\)|;|,)' | grep -iE 'ptr|hdl|handle|addr|\(\s*(unsigned\s+)?long\s*\)\s*&'
g '(LONG_PTR|DWORD_PTR|INT_PTR|UINT_PTR|intptr_t|uintptr_t|size_t)\s*\)' | grep -i long

echo "== 2. narrow printf/scanf conversions with l (glibc expects 64-bit long)"
g '[^L]"[^"]*%[-+ #0-9.*]*l[diouxXn][^"]*"' | grep -vE 'L"|_T\(|TEXT\(' | grep -E 'printf|scanf|sprintf|sscanf|fprintf|fscanf'

echo "== 3. long literals >= 2^31 (type differs: unsigned long on Windows, signed 64-bit here)"
g '\b(0[xX][89a-fA-F][0-9a-fA-F]{7}|[0-9]{10,})[lL]\b'

echo "== 4. system functions typed with long (declared before the #define: 64-bit)"
g '\b(ftell|fseek|atol|strtol|strtoul|labs|lrint|lround|ldiv|wcstol|wcstoul|_wtol|clock|time)\s*\('

echo "== 5. sizeof(long)"
g 'sizeof\s*\(\s*(unsigned\s+)?long\s*\)'

echo "== 6. long in struct I/O (fread/fwrite/memcpy of long data: 4 bytes on both, just listed)"
g '(fread|fwrite)\s*\(.*long'
