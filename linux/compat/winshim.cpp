/*
 * FxSound Linux port: implementations behind compat/windows.h.
 */
#include "windows.h"

#include <atomic>
#include <string>
#include <vector>
#include <clocale>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Rewrite an MSVC wide printf/scanf format string into its glibc equivalent.
//   %s/%c (no length)  -> %ls/%lc   (MSVC: wide in wide functions)
//   %S/%C              -> %s/%c     (MSVC: narrow in wide functions)
//   %hs/%hc            -> %s/%c
//   %[set] (scanf)     -> %l[set]
//   %I64x / %I32x / %Ix -> %llx / %x / %zx
std::wstring convertFormat(const wchar_t *fmt, bool scan)
{
	std::wstring out;
	if (fmt == nullptr)
		return out;
	out.reserve(wcslen(fmt) + 16);

	for (const wchar_t *p = fmt; *p; ++p) {
		if (*p != L'%') {
			out += *p;
			continue;
		}
		out += *p++;
		if (*p == L'%') {
			out += *p;
			continue;
		}
		// flags, width, precision, assignment suppression
		while (*p && wcschr(L"-+ #0*.123456789", *p))
			out += *p++;

		// length modifiers
		bool hasLong = false, hasShort = false;
		int numL = 0;
		size_t lenStart = out.size();
		if (p[0] == L'I' && p[1] == L'6' && p[2] == L'4') { out += L"ll"; p += 3; hasLong = true; numL = 2; }
		else if (p[0] == L'I' && p[1] == L'3' && p[2] == L'2') { p += 3; }
		else if (p[0] == L'I' && wcschr(L"diouxX", p[1])) { out += L'z'; p += 1; }
		while (*p && wcschr(L"hlLqjzt", *p)) {
			if (*p == L'h') hasShort = true;
			if (*p == L'l') { hasLong = true; ++numL; }
			out += *p++;
		}
		if (*p == 0)
			break;

		wchar_t c = *p;
#ifdef FXSOUND_LLP64
		// The DSP is built with a 32-bit `long` (see windows.h), so a single
		// 'l' on an integer conversion means 32 bits: drop it.
		if (numL == 1 && wcschr(L"diouxXn", c)) {
			out.erase(lenStart);
			hasLong = false;
		}
#endif
		if ((c == L's' || c == L'c') && !hasLong && !hasShort) {
			out += L'l';
			out += c;
		} else if ((c == L's' || c == L'c') && hasShort) {
			// "%hs": drop the 'h' we copied; glibc %s in wide functions is narrow
			out.pop_back();
			out += c;
		} else if (c == L'S' || c == L'C') {
			out += (c == L'S') ? L's' : L'c';
		} else if (c == L'[' && scan) {
			if (!hasLong)
				out += L'l';
			out += *p++;
			if (*p == L'^') out += *p++;
			if (*p == L']') out += *p++;
			while (*p && *p != L']') out += *p++;
			if (*p == 0) break;
			out += *p;
		} else {
			out += c;
		}
	}
	return out;
}

// Narrow printf formats: only the LLP64 rule applies (a single 'l' on an
// integer conversion means 32 bits, so drop it); everything else is identical.
std::string convertNarrowFormat(const char *fmt)
{
	std::string out;
	if (fmt == nullptr)
		return out;
	for (const char *p = fmt; *p; ++p) {
		out += *p;
		if (*p != '%')
			continue;
		++p;
		if (*p == '%') { out += *p; continue; }
		while (*p && strchr("-+ #0*.123456789", *p))
			out += *p++;
		int numL = 0;
		size_t lenStart = out.size();
		while (*p && strchr("hlLqjzt", *p)) {
			if (*p == 'l') ++numL;
			out += *p++;
		}
		if (*p == 0)
			break;
#ifdef FXSOUND_LLP64
		if (numL == 1 && strchr("diouxXn", *p))
			out.erase(lenStart);
#endif
		out += *p;
	}
	return out;
}

std::string toUtf8(const wchar_t *w)
{
	if (w == nullptr)
		return {};
	std::mbstate_t st{};
	const wchar_t *src = w;
	size_t len = wcsrtombs(nullptr, &src, 0, &st);
	if (len == static_cast<size_t>(-1)) {
		// Not representable in the current locale: fall back to byte truncation.
		std::string s;
		for (; *w; ++w) s += static_cast<char>(*w & 0x7f);
		return s;
	}
	std::string s(len, '\0');
	src = w;
	st = {};
	wcsrtombs(&s[0], &src, len, &st);
	return s;
}

// Make sure multibyte conversions use UTF-8 even when the host program never
// called setlocale(). Only LC_CTYPE is touched, so number formatting stays "C".
struct LocaleInit {
	LocaleInit()
	{
		const char *cur = setlocale(LC_CTYPE, nullptr);
		if (cur == nullptr || strcmp(cur, "C") == 0 || strcmp(cur, "POSIX") == 0) {
			if (setlocale(LC_CTYPE, "C.UTF-8") == nullptr)
				setlocale(LC_CTYPE, "");
		}
	}
} localeInit;

constexpr size_t kUnboundedWide = 1 << 16; // MSVC's swprintf has no bound

} // namespace

extern "C" {

int fxl_sprintf(char *buf, const char *fmt, ...)
{
	std::string f = convertNarrowFormat(fmt);
	va_list ap;
	va_start(ap, fmt);
	int r = vsprintf(buf, f.c_str(), ap);
	va_end(ap);
	return r;
}

int fxl_vsnwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, va_list ap)
{
	std::wstring f = convertFormat(fmt, false);
	return vswprintf(buf, count, f.c_str(), ap);
}

int fxl_snwprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int r = fxl_vsnwprintf(buf, count, fmt, ap);
	va_end(ap);
	return r;
}

int fxl_fwprintf(FILE *f, const wchar_t *fmt, ...)
{
	// Format into a wide buffer, then write UTF-8 bytes. Writing through the
	// stream's wide orientation would lock it to wide mode and break any
	// narrow fputs/fprintf calls made on the same FILE elsewhere.
	std::wstring f2 = convertFormat(fmt, false);
	std::vector<wchar_t> buf(4096);
	for (;;) {
		va_list ap;
		va_start(ap, fmt);
		int n = vswprintf(buf.data(), buf.size(), f2.c_str(), ap);
		va_end(ap);
		if (n >= 0) {
			std::string out = toUtf8(buf.data());
			return fputs(out.c_str(), f) < 0 ? -1 : n;
		}
		if (buf.size() > (1u << 22))
			return -1;
		buf.resize(buf.size() * 4);
	}
}

int fxl_wprintf(const wchar_t *fmt, ...)
{
	std::wstring f2 = convertFormat(fmt, false);
	wchar_t buf[4096];
	va_list ap;
	va_start(ap, fmt);
	int n = vswprintf(buf, 4096, f2.c_str(), ap);
	va_end(ap);
	if (n >= 0)
		fputs(toUtf8(buf).c_str(), stdout);
	return n;
}

int fxl_swscanf(const wchar_t *buf, const wchar_t *fmt, ...)
{
	std::wstring f = convertFormat(fmt, true);
	va_list ap;
	va_start(ap, fmt);
	int r = vswscanf(buf, f.c_str(), ap);
	va_end(ap);
	return r;
}

int fxl_fwscanf(FILE *fp, const wchar_t *fmt, ...)
{
	std::wstring f = convertFormat(fmt, true);
	va_list ap;
	va_start(ap, fmt);
	int r = vfwscanf(fp, f.c_str(), ap);
	va_end(ap);
	return r;
}

// The DSP joins paths with '\\' (e.g. valsSave(dir, name) -> dir\name).
// Convert to '/' for every path that goes to the filesystem.
const char *fxl_path_utf8(const wchar_t *path, char *buf, size_t size)
{
	std::string p = toUtf8(path);
	for (auto &c : p)
		if (c == '\\') c = '/';
	snprintf(buf, size, "%s", p.c_str());
	return buf;
}

FILE *fxl_wfopen(const wchar_t *path, const wchar_t *mode)
{
	char pbuf[4096];
	std::string p = fxl_path_utf8(path, pbuf, sizeof pbuf);
	std::string m;
	// Strip MSVC-only mode suffixes like ", ccs=UNICODE" and 't'.
	for (const wchar_t *c = mode; c && *c && *c != L','; ++c)
		if (*c != L't' && *c != L' ')
			m += static_cast<char>(*c);
	return fopen(p.c_str(), m.c_str());
}

errno_t fxl_wfopen_s(FILE **f, const wchar_t *path, const wchar_t *mode)
{
	if (f == nullptr)
		return EINVAL;
	*f = fxl_wfopen(path, mode);
	return *f ? 0 : (errno ? errno : ENOENT);
}

int fxl_wremove(const wchar_t *path)
{
	char pbuf[4096];
	return remove(fxl_path_utf8(path, pbuf, sizeof pbuf));
}

#undef fgets
char *fxl_fgets(char *buf, int n, FILE *f)
{
	if (!fgets(buf, n, f))
		return nullptr;
	size_t len = strlen(buf);
	if (len >= 2 && buf[len - 2] == '\r' && buf[len - 1] == '\n') {
		buf[len - 2] = '\n';
		buf[len - 1] = 0;
	}
	return buf;
}

wchar_t *fxl_fgetws(wchar_t *buf, int n, FILE *f)
{
	if (n <= 0)
		return nullptr;
	// Read UTF-8 bytes; each wide char needs at most 4 bytes.
	std::vector<char> line(static_cast<size_t>(n) * 4 + 1);
	if (!fxl_fgets(line.data(), static_cast<int>(line.size()), f))
		return nullptr;
	std::mbstate_t st{};
	const char *src = line.data();
	size_t w = mbsrtowcs(buf, &src, static_cast<size_t>(n) - 1, &st);
	if (w == static_cast<size_t>(-1)) {
		// Invalid UTF-8 (e.g. a Windows-1252 preset name): widen byte-wise.
		size_t i = 0;
		for (; line[i] && i < static_cast<size_t>(n) - 1; ++i)
			buf[i] = static_cast<unsigned char>(line[i]);
		w = i;
	}
	buf[w] = 0;
	return buf;
}

errno_t fxl_strcpy_s(char *d, size_t n, const char *s)
{
	if (!d || n == 0) return EINVAL;
	if (!s) { d[0] = 0; return EINVAL; }
	size_t len = strlen(s);
	if (len >= n) { d[0] = 0; return ERANGE; }
	memcpy(d, s, len + 1);
	return 0;
}

errno_t fxl_strcat_s(char *d, size_t n, const char *s)
{
	if (!d || !s || n == 0) return EINVAL;
	size_t dl = strnlen(d, n);
	if (dl == n) return EINVAL;
	return fxl_strcpy_s(d + dl, n - dl, s);
}

errno_t fxl_wcscpy_s(wchar_t *d, size_t n, const wchar_t *s)
{
	if (!d || n == 0) return EINVAL;
	if (!s) { d[0] = 0; return EINVAL; }
	size_t len = wcslen(s);
	if (len >= n) { d[0] = 0; return ERANGE; }
	wmemcpy(d, s, len + 1);
	return 0;
}

errno_t fxl_wcscat_s(wchar_t *d, size_t n, const wchar_t *s)
{
	if (!d || !s || n == 0) return EINVAL;
	size_t dl = wcsnlen(d, n);
	if (dl == n) return EINVAL;
	return fxl_wcscpy_s(d + dl, n - dl, s);
}

// In release builds the DSP reports every NOT_OKAY through MessageBox(file,
// line), sometimes from the audio thread (setSignalFormat() fails on its
// first calls by design). Print only the first few unless FXSOUND_DEBUG is set.
static bool messageAllowed()
{
	static std::atomic<int> count{0};
	static const bool debug = getenv("FXSOUND_DEBUG") != nullptr;
	return debug || count.fetch_add(1, std::memory_order_relaxed) < 8;
}

int MessageBoxA(HWND, const char *text, const char *caption, UINT)
{
	if (messageAllowed())
		fprintf(stderr, "[dfxdsp] %s: %s\n", caption ? caption : "", text ? text : "");
	return 1;
}

int MessageBoxW(HWND, const wchar_t *text, const wchar_t *caption, UINT)
{
	if (messageAllowed())
		fprintf(stderr, "[dfxdsp] %s: %s\n", toUtf8(caption).c_str(), toUtf8(text).c_str());
	return 1;
}

BOOL QueryPerformanceCounter(LARGE_INTEGER *count)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	count->QuadPart = (LONGLONG)ts.tv_sec * 1000000000LL + ts.tv_nsec;
	return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER *freq)
{
	freq->QuadPart = 1000000000LL;
	return TRUE;
}

DWORD GetTickCount(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (DWORD)((uint64_t)ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

void Sleep(DWORD ms)
{
	usleep((useconds_t)ms * 1000u);
}

void OutputDebugStringA(const char *s)
{
	if (getenv("FXSOUND_DEBUG")) fputs(s, stderr);
}

void OutputDebugStringW(const wchar_t *s)
{
	if (getenv("FXSOUND_DEBUG")) fputs(toUtf8(s).c_str(), stderr);
}

} // extern "C"

int fxl_swprintf(wchar_t *buf, const wchar_t *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int r = fxl_vsnwprintf(buf, kUnboundedWide, fmt, ap);
	va_end(ap);
	return r;
}

int fxl_swprintf(wchar_t *buf, size_t count, const wchar_t *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int r = fxl_vsnwprintf(buf, count, fmt, ap);
	va_end(ap);
	return r;
}
