/*
 * FxSound Linux port: replacements for the Win32-specific helpers the DSP
 * uses from audiopassthru/src (reg, FILE, pstr).
 *
 * Registry: the DSP keeps EQ/session state in HKEY_CURRENT_USER string
 * values. On Linux these live in one text file,
 *   $XDG_CONFIG_HOME/fxsound/registry.conf   (default ~/.config/fxsound)
 * one "<class>\<key path>=<value>" line per key, UTF-8. The whole file is
 * loaded on first use and rewritten atomically on every change.
 */
#include "windows.h"
#include "codedefs.h"
#include "slout.h"

#include <map>
#include <mutex>
#include <string>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

#define REG_CLASSES_ROOT  1
#define REG_LOCAL_MACHINE 2
#define REG_USERS         3
#define REG_CURRENT_USER  4

namespace {

std::string toUtf8(const wchar_t *w)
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

std::wstring fromUtf8(const std::string &s)
{
	std::wstring w;
	std::mbstate_t st{};
	const char *src = s.c_str();
	size_t n = mbsrtowcs(nullptr, &src, 0, &st);
	if (n == static_cast<size_t>(-1)) {
		for (unsigned char c : s) w += static_cast<wchar_t>(c);
		return w;
	}
	w.resize(n);
	src = s.c_str();
	st = {};
	mbsrtowcs(&w[0], &src, n, &st);
	return w;
}

class Registry {
public:
	static Registry &instance()
	{
		static Registry r;
		return r;
	}

	bool read(int keyClass, const wchar_t *key, std::wstring &value)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		load();
		auto it = values_.find(makeKey(keyClass, key));
		if (it == values_.end())
			return false;
		value = it->second;
		return true;
	}

	bool write(int keyClass, const wchar_t *key, const wchar_t *value)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		load();
		std::wstring k = makeKey(keyClass, key);
		auto it = values_.find(k);
		if (it != values_.end() && it->second == value)
			return true;
		values_[k] = value;
		return save();
	}

	bool remove(int keyClass, const wchar_t *key)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		load();
		// Removing a key removes its subkeys too, like RegDeleteTree.
		std::wstring k = makeKey(keyClass, key);
		std::wstring prefix = k + L"\\";
		bool changed = false;
		for (auto it = values_.begin(); it != values_.end();) {
			if (it->first == k || it->first.compare(0, prefix.size(), prefix) == 0) {
				it = values_.erase(it);
				changed = true;
			} else {
				++it;
			}
		}
		return changed ? save() : true;
	}

private:
	static std::wstring makeKey(int keyClass, const wchar_t *key)
	{
		// Registry keys are case-insensitive on Windows.
		std::wstring k = std::to_wstring(keyClass) + L"\\" + key;
		for (auto &c : k) c = towlower(c);
		while (!k.empty() && k.back() == L'\\') k.pop_back();
		return k;
	}

	static std::string configDir()
	{
		const char *xdg = getenv("XDG_CONFIG_HOME");
		std::string base = (xdg && *xdg) ? xdg : std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/.config";
		return base + "/fxsound";
	}

	void load()
	{
		if (loaded_) return;
		loaded_ = true;
		path_ = configDir() + "/registry.conf";
		std::ifstream in(path_);
		std::string line;
		while (std::getline(in, line)) {
			if (line.empty() || line[0] == '#') continue;
			size_t eq = line.find('=');
			if (eq == std::string::npos) continue;
			values_[fromUtf8(line.substr(0, eq))] = fromUtf8(line.substr(eq + 1));
		}
	}

	bool save()
	{
		std::string dir = configDir();
		mkdir(dir.substr(0, dir.rfind('/')).c_str(), 0755);
		mkdir(dir.c_str(), 0755);
		std::string tmp = path_ + ".tmp";
		{
			std::ofstream out(tmp, std::ios::trunc);
			if (!out) return false;
			out << "# FxSound settings (Linux replacement for the Windows registry)\n";
			for (auto &kv : values_) {
				std::string v = toUtf8(kv.second.c_str());
				for (auto &c : v) if (c == '\n') c = ' ';
				out << toUtf8(kv.first.c_str()) << '=' << v << '\n';
			}
			if (!out) return false;
		}
		return rename(tmp.c_str(), path_.c_str()) == 0;
	}

	std::mutex mutex_;
	std::map<std::wstring, std::wstring> values_;
	std::string path_;
	bool loaded_ = false;
};

} // namespace

/* ---- reg ---------------------------------------------------------------- */

int PT_DECLSPEC regCreateKey_Wide(int i_key_class, wchar_t *wcp_keyname, wchar_t *wcp_data)
{
	if (wcp_keyname == NULL || wcp_data == NULL)
		return NOT_OKAY;
	if (i_key_class < REG_CLASSES_ROOT || i_key_class > REG_CURRENT_USER)
		return NOT_OKAY;
	return Registry::instance().write(i_key_class, wcp_keyname, wcp_data) ? OKAY : NOT_OKAY;
}

int PT_DECLSPEC regReadKey_Wide(int i_key_class, wchar_t *wcp_keyname, int *ip_key_exists_flag,
                                wchar_t *wcp_data, unsigned long ul_buffer_size)
{
	*ip_key_exists_flag = IS_FALSE;
	if (wcp_keyname == NULL)
		return NOT_OKAY;
	if (i_key_class < REG_CLASSES_ROOT || i_key_class > REG_CURRENT_USER)
		return NOT_OKAY;

	std::wstring value;
	if (!Registry::instance().read(i_key_class, wcp_keyname, value))
		return OKAY;

	// ul_buffer_size is in bytes, as with RegQueryValueExW.
	size_t cap = ul_buffer_size / sizeof(wchar_t);
	if (cap == 0 || value.size() + 1 > cap)
		return OKAY; // RegQueryValueExW fails with ERROR_MORE_DATA: "doesn't exist"
	wmemcpy(wcp_data, value.c_str(), value.size() + 1);
	*ip_key_exists_flag = IS_TRUE;
	return OKAY;
}

int PT_DECLSPEC regRemoveKey_Wide(int i_key_class, wchar_t *wcp_keyname)
{
	if (wcp_keyname == NULL)
		return NOT_OKAY;
	return Registry::instance().remove(i_key_class, wcp_keyname) ? OKAY : NOT_OKAY;
}

/* ---- FILE --------------------------------------------------------------- */

FILE PT_DECLSPEC *fileOpen_Wide(wchar_t *wcp_name, wchar_t *wcp_mode, CSlout *hp_slout)
{
	if (wcp_name == NULL)
		return NULL;
	FILE *stream = NULL;
	if (fxl_wfopen_s(&stream, wcp_name, wcp_mode) != 0) {
		if (hp_slout != NULL) {
			std::wstring msg = std::wstring(wcp_name) + L": " + fromUtf8(strerror(errno));
			hp_slout->Message_Wide(FIRST_LINE, const_cast<wchar_t *>(msg.c_str()));
		}
		return NULL;
	}
	return stream;
}

int PT_DECLSPEC fileExist_Wide(wchar_t *wcp_name, int *ip_exist)
{
	if (wcp_name == NULL)
		return NOT_OKAY;
	struct stat st;
	char pbuf[4096];
	*ip_exist = (stat(fxl_path_utf8(wcp_name, pbuf, sizeof pbuf), &st) == 0) ? IS_TRUE : IS_FALSE;
	return OKAY;
}

/* ---- mth ---------------------------------------------------------------- */

/* Same behaviour as audiopassthru/src/MTH/MthUtil.cpp, whose string helpers
 * are compiled only in WIN32 builds: an optional leading '-' followed by
 * digits only. A lone "-" counts as a long, as in the original. */
int PT_DECLSPEC mthIsLong_Wide(wchar_t *wcp_string, int *ip_is_long)
{
	*ip_is_long = IS_FALSE;
	if (wcp_string == NULL)
		return NOT_OKAY;
	size_t length = wcslen(wcp_string);
	if (length == 0)
		return OKAY;
	for (size_t i = 0; i < length; ++i) {
		wchar_t c = wcp_string[i];
		if ((c < L'0' || c > L'9') && !(i == 0 && c == L'-'))
			return OKAY;
	}
	*ip_is_long = IS_TRUE;
	return OKAY;
}

/* ---- pstr --------------------------------------------------------------- */

int PT_DECLSPEC pstrCalcLocationOfStrInStr_Wide(wchar_t *wcp_haystack, wchar_t *wcp_needle,
                                                int i_start_search_index, int *ip_location, int *ip_found)
{
	if (wcp_haystack == NULL || wcp_needle == NULL || i_start_search_index < 0)
		return NOT_OKAY;
	*ip_found = IS_FALSE;
	*ip_location = -1;
	if (static_cast<size_t>(i_start_search_index) > wcslen(wcp_haystack))
		return OKAY;
	wchar_t *hit = wcsstr(wcp_haystack + i_start_search_index, wcp_needle);
	if (hit != NULL) {
		*ip_location = static_cast<int>(hit - wcp_haystack);
		*ip_found = IS_TRUE;
	}
	return OKAY;
}

int PT_DECLSPEC pstrCovertWideCharStringToUTF8String_WithAlloc(wchar_t *wcp_in, char **cpp_out, int *ip_length)
{
	if (wcp_in == NULL || cpp_out == NULL)
		return NOT_OKAY;
	std::string s = toUtf8(wcp_in);
	*cpp_out = static_cast<char *>(malloc(s.size() + 1));
	if (*cpp_out == NULL)
		return NOT_OKAY;
	memcpy(*cpp_out, s.c_str(), s.size() + 1);
	if (ip_length) *ip_length = static_cast<int>(s.size());
	return OKAY;
}

int PT_DECLSPEC pstrCovertUTF8StringToWideCharString_WithAlloc(char *cp_in, wchar_t **wcpp_out, int *ip_length)
{
	if (cp_in == NULL || wcpp_out == NULL)
		return NOT_OKAY;
	std::wstring w = fromUtf8(cp_in);
	*wcpp_out = static_cast<wchar_t *>(malloc((w.size() + 1) * sizeof(wchar_t)));
	if (*wcpp_out == NULL)
		return NOT_OKAY;
	wmemcpy(*wcpp_out, w.c_str(), w.size() + 1);
	if (ip_length) *ip_length = static_cast<int>(w.size());
	return OKAY;
}
