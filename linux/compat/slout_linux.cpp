/*
 * FxSound Linux port: CSlout (DSP diagnostic logger).
 *
 * On Windows CSlout lives in audiopassthru/src/SLOUT and shows message boxes.
 * Here everything goes to stderr, and only when FXSOUND_DEBUG is set, except
 * errors, which are always printed.
 */
#include "windows.h"
#include "slout.h"

#include <string>

static bool debugEnabled()
{
	static const bool on = getenv("FXSOUND_DEBUG") != nullptr;
	return on;
}

static std::string narrow(const wchar_t *w)
{
	std::string s;
	if (!w) return s;
	std::mbstate_t st{};
	const wchar_t *src = w;
	size_t n = wcsrtombs(nullptr, &src, 0, &st);
	if (n == static_cast<size_t>(-1)) return s;
	s.resize(n);
	src = w;
	st = {};
	wcsrtombs(&s[0], &src, n, &st);
	return s;
}

int sloutDisplayFileAndLine(char *cp_filename, long l_line_num)
{
	fprintf(stderr, "[dfxdsp] %s:%d\n", cp_filename ? cp_filename : "?", (int)l_line_num); /* long is 32-bit here (FXSOUND_LLP64) */
	return OKAY;
}

CSlout::CSlout(void) : m_linenum(0)
{
	m_msg[0] = 0;
	m_wcp_msg[0] = 0;
}

int CSlout::Display(int, char *cp_msg)
{
	if (debugEnabled()) fprintf(stderr, "[dfxdsp] %s\n", cp_msg ? cp_msg : "");
	return OKAY;
}

int CSlout::Message(int, char *cp_msg)
{
	if (debugEnabled()) fprintf(stderr, "[dfxdsp] %s\n", cp_msg ? cp_msg : "");
	return OKAY;
}

int CSlout::Error(int, char *cp_msg)
{
	fprintf(stderr, "[dfxdsp] error: %s\n", cp_msg ? cp_msg : "");
	return OKAY;
}

int CSlout::Warning(int, char *cp_msg)
{
	if (debugEnabled()) fprintf(stderr, "[dfxdsp] warning: %s\n", cp_msg ? cp_msg : "");
	return OKAY;
}

int CSlout::Display_Wide(int, wchar_t *wcp_msg)
{
	if (debugEnabled()) fprintf(stderr, "[dfxdsp] %s\n", narrow(wcp_msg).c_str());
	return OKAY;
}

int CSlout::Message_Wide(int, wchar_t *wcp_msg)
{
	if (debugEnabled()) fprintf(stderr, "[dfxdsp] %s\n", narrow(wcp_msg).c_str());
	return OKAY;
}

int CSlout::Error_Wide(int, wchar_t *wcp_msg)
{
	fprintf(stderr, "[dfxdsp] error: %s\n", narrow(wcp_msg).c_str());
	return OKAY;
}

int CSlout::Warning_Wide(int, wchar_t *wcp_msg)
{
	if (debugEnabled()) fprintf(stderr, "[dfxdsp] warning: %s\n", narrow(wcp_msg).c_str());
	return OKAY;
}
