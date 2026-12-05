/*
 * FxSound Linux port: minimal Win32 compatibility shim.
 *
 * The DfxDsp sources were written against MSVC. This header supplies the
 * types, constants and CRT functions they use, mapped onto POSIX/glibc.
 * It is force-included into every DSP translation unit (see linux/Makefile).
 *
 * Wide-string formatting: the DSP defines _CRT_NON_CONFORMING_SWPRINTFS and
 * uses MSVC's wide printf/scanf semantics, where "%s" means a wchar_t string.
 * glibc reads "%s" in a wide format as a narrow char string, so every wide
 * printf/scanf call is routed through fxl_* wrappers that rewrite the format
 * ("%s" -> "%ls", "%c" -> "%lc", "%S" -> "%s", "%I64d" -> "%lld", ...).
 *
 * Data model (FXSOUND_LLP64): Windows x64 is LLP64, so `long` is 32 bits,
 * and the DSP depends on that. It reinterprets float state arrays as `long`
 * arrays (`long *lpp = (long *)&fp_state[0]`, 200+ sites), and it reads and
 * writes 32-bit parameter words through `long *`. On Linux x86-64 (LP64)
 * `long` is 64 bits, which corrupts all of that (the audio comes out as NaN).
 * When FXSOUND_LLP64 is defined, `long` is redefined as `int` for the DSP's
 * translation units only. Every system header the DSP needs is included
 * first, so libc and libstdc++ declarations keep their real types. Code
 * outside the DSP (engine, GUI) never sees this macro.
 */
#ifndef FXSOUND_LINUX_WINDOWS_H
#define FXSOUND_LINUX_WINDOWS_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include <wctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include <float.h>
#include <limits.h>
#include <ctype.h>
#include <malloc.h>
#include <locale.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>

#ifdef __cplusplus
#include <cwchar>
#include <cwctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cfloat>
#include <climits>
#include <cerrno>
#include <ctime>
#include <clocale>
#include <cstdint>
#include <new>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <memory>
#include <limits>
#include <utility>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <atomic>
#include <thread>
#include <condition_variable>
#include <deque>
#include <set>
#include <list>
#include <functional>
#endif

#ifdef FXSOUND_LLP64
#define long int
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef uint32_t DWORD;
typedef uint32_t UINT32;
typedef int32_t INT32;
typedef unsigned int UINT;
typedef int INT;
typedef long LONG;
typedef unsigned long ULONG;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uint64_t DWORD64;
/* 64-bit without the word "long" (redefined under FXSOUND_LLP64); composes with "unsigned". */
#define __int64 int __attribute__((mode(DI)))
typedef float FLOAT;
typedef char CHAR;
typedef wchar_t WCHAR;
typedef wchar_t TCHAR;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef wchar_t *LPWSTR;
typedef const wchar_t *LPCWSTR;
typedef wchar_t *LPTSTR;
typedef const wchar_t *LPCTSTR;
typedef void *LPVOID;
typedef void *PVOID;
typedef void *HANDLE;
typedef void *HWND;
typedef void *HINSTANCE;
typedef void *HMODULE;
typedef void *HKEY;
typedef DWORD *LPDWORD;
typedef BYTE *LPBYTE;
typedef long HRESULT;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef intptr_t LRESULT;
typedef int errno_t;

typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME;
typedef union _LARGE_INTEGER { struct { DWORD LowPart; LONG HighPart; } u; LONGLONG QuadPart; } LARGE_INTEGER;
typedef uintptr_t DWORD_PTR;
typedef struct _SECURITY_ATTRIBUTES { DWORD nLength; void *lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;

/* Wave/multimedia types. They appear only in declarations of the Windows
 * WAV player (ptutil/PWAV/Pwav*.cpp), which the Linux build does not compile. */
typedef char *HPSTR;
typedef void *HWAVEIN;
typedef void *HWAVEOUT;
typedef void *HMMIO;
typedef UINT MMRESULT;
#pragma pack(push, 1)
typedef struct tWAVEFORMATEX {
	WORD wFormatTag; WORD nChannels; DWORD nSamplesPerSec; DWORD nAvgBytesPerSec;
	WORD nBlockAlign; WORD wBitsPerSample; WORD cbSize;
} WAVEFORMATEX, *PWAVEFORMATEX, *LPWAVEFORMATEX;
#pragma pack(pop)
typedef struct wavehdr_tag {
	LPSTR lpData; DWORD dwBufferLength; DWORD dwBytesRecorded; DWORD_PTR dwUser;
	DWORD dwFlags; DWORD dwLoops; struct wavehdr_tag *lpNext; DWORD_PTR reserved;
} WAVEHDR, *LPWAVEHDR;
typedef struct _MMCKINFO { DWORD ckid; DWORD cksize; DWORD fccType; DWORD dwDataOffset; DWORD dwFlags; } MMCKINFO;
#define WAVE_FORMAT_PCM 1
#define MMSYSERR_NOERROR 0

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
#ifndef _MAX_PATH
#define _MAX_PATH 260
#endif
#define WINAPI
#define CALLBACK
#define APIENTRY
#define __stdcall
#define __cdecl
#define _cdecl
#define __declspec(x)
#define __forceinline inline __attribute__((always_inline))
#define _T(x) L##x
#define TEXT(x) L##x
#define S_OK 0
#define E_FAIL ((HRESULT)0x80004005L)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)

#define MB_OK 0x0u
#define MB_ICONINFORMATION 0x40u
#define MB_ICONERROR 0x10u
#define MB_ICONWARNING 0x30u
#define MB_ICONEXCLAMATION 0x30u
#define MB_TOPMOST 0x40000u
#define MB_SYSTEMMODAL 0x1000u
#define MB_TASKMODAL 0x2000u
#define MB_SETFOREGROUND 0x10000u

/* Narrow CRT names. */
#define _stricmp strcasecmp
#define stricmp strcasecmp
#define _strnicmp strncasecmp
#define strnicmp strncasecmp
#define _wcsicmp wcscasecmp
#define _wcsnicmp wcsncasecmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _strdup strdup
#define _wcsdup wcsdup
#define sprintf_s snprintf
#define _wtoi(s) ((int)wcstol((s), NULL, 10))
#define _wtol(s) wcstol((s), NULL, 10)
#define _wtof(s) wcstod((s), NULL)
#define strcpy_s(d, n, s) (fxl_strcpy_s((d), (n), (s)))
#define strcat_s(d, n, s) (fxl_strcat_s((d), (n), (s)))
#define wcscpy_s(d, n, s) (fxl_wcscpy_s((d), (n), (s)))
#define wcscat_s(d, n, s) (fxl_wcscat_s((d), (n), (s)))

#define ZeroMemory(p, n) memset((p), 0, (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define FillMemory(d, n, v) memset((d), (v), (n))

/* Wide printf/scanf with MSVC format semantics (implemented in winshim.cpp). */
int fxl_snwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...);
int fxl_vsnwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, va_list ap);
int fxl_fwprintf(FILE *f, const wchar_t *fmt, ...);
int fxl_wprintf(const wchar_t *fmt, ...);
int fxl_swscanf(const wchar_t *buf, const wchar_t *fmt, ...);
int fxl_fwscanf(FILE *f, const wchar_t *fmt, ...);
errno_t fxl_wfopen_s(FILE **f, const wchar_t *path, const wchar_t *mode);
FILE *fxl_wfopen(const wchar_t *path, const wchar_t *mode);
int fxl_wremove(const wchar_t *path);
/* Wide Windows-style path -> UTF-8 POSIX path ('\\' becomes '/'). */
const char *fxl_path_utf8(const wchar_t *path, char *buf, size_t size);
/* Line readers that keep streams byte-oriented (the DSP mixes fgetws and
 * fgets on one FILE, which glibc's stream orientation forbids) and accept
 * CRLF files written by the Windows build. */
wchar_t *fxl_fgetws(wchar_t *buf, int n, FILE *f);
char *fxl_fgets(char *buf, int n, FILE *f);

errno_t fxl_strcpy_s(char *d, size_t n, const char *s);
errno_t fxl_strcat_s(char *d, size_t n, const char *s);
errno_t fxl_wcscpy_s(wchar_t *d, size_t n, const wchar_t *s);
errno_t fxl_wcscat_s(wchar_t *d, size_t n, const wchar_t *s);

int MessageBoxA(HWND, const char *text, const char *caption, UINT type);
int MessageBoxW(HWND, const wchar_t *text, const wchar_t *caption, UINT type);
BOOL QueryPerformanceCounter(LARGE_INTEGER *count);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *freq);
DWORD GetTickCount(void);
void Sleep(DWORD ms);
void OutputDebugStringA(const char *s);
void OutputDebugStringW(const wchar_t *s);
static inline BOOL FreeLibrary(HMODULE h) { (void)h; return TRUE; }

int fxl_sprintf(char *buf, const char *fmt, ...);
#ifdef FXSOUND_LLP64
#define sprintf fxl_sprintf /* "%ld" with the DSP's 32-bit long */
#endif
#define _snwprintf fxl_snwprintf
#define _vsnwprintf fxl_vsnwprintf
#define swprintf_s fxl_snwprintf
#define fwprintf fxl_fwprintf
#define wprintf fxl_wprintf
#define swscanf fxl_swscanf
#define fwscanf fxl_fwscanf
#define _wfopen_s fxl_wfopen_s
#define _wfopen fxl_wfopen
#define _wremove fxl_wremove
#define fgetws fxl_fgetws
#define fgets fxl_fgets
#define MessageBox MessageBoxW
#define OutputDebugString OutputDebugStringW

#ifdef __cplusplus
}

/* swprintf in both forms the DSP uses, both with MSVC format semantics:
 *   swprintf(buf, fmt, ...)         MSVC non-conforming (no size)
 *   swprintf(buf, count, fmt, ...)  ISO form                          */
int fxl_swprintf(wchar_t *buf, const wchar_t *fmt, ...);
int fxl_swprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...);
#define swprintf fxl_swprintf
#endif

#endif /* FXSOUND_LINUX_WINDOWS_H */
