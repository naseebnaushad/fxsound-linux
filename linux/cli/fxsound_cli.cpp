/*
 * fxsound-cli: run the FxSound engine without the GUI.
 *
 *   fxsound-cli --list
 *   fxsound-cli [--preset FILE.fac] [--output NODE_NAME]
 *               [--fidelity N] [--ambience N] [--surround N] [--boost N] [--bass N]
 *               [--eq "b1,b2,...,b10"] [--bypass] [--seconds N]
 *
 * Effect values are 0-10 like the GUI sliders; EQ boost/cut in dB.
 * The FxSound sink becomes the system default while running and the
 * previous output is restored on exit (Ctrl+C).
 */
#include "AudioPassthru.h"
#include "DfxDsp.h"

#include <atomic>
#include <chrono>
#include <climits>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

static std::atomic<bool> g_quit{false};
static void onSignal(int) { g_quit = true; }

static std::string narrow(const std::wstring &w)
{
	std::string s;
	for (wchar_t c : w) {
		char buf[MB_LEN_MAX];
		std::mbstate_t st{};
		size_t n = wcrtomb(buf, c, &st);
		if (n != static_cast<size_t>(-1)) s.append(buf, n);
	}
	return s;
}

static std::wstring widen(const std::string &s)
{
	std::wstring w(s.size(), L'\0');
	size_t n = mbstowcs(&w[0], s.c_str(), w.size());
	w.resize(n == static_cast<size_t>(-1) ? 0 : n);
	return w;
}

class Callback : public AudioPassthruCallback {
public:
	void onSoundDeviceChange(bool processing) override
	{
		if (getenv("FXSOUND_DEBUG"))
			fprintf(stderr, "[cli] device change (processing=%d)\n", processing);
	}
};

static void usage()
{
	puts("usage: fxsound-cli [--list] [--preset FILE.fac] [--output NODE_NAME]\n"
	     "                   [--fidelity N] [--ambience N] [--surround N] [--boost N] [--bass N]\n"
	     "                   [--eq b1,...,b10] [--bypass] [--keep-default] [--seconds N]\n"
	     "--keep-default: do not take over the system default output; route apps to\n"
	     "                \"FxSound Audio Enhancer\" yourself (e.g. with pavucontrol).\n"
	     "Effect values 0-10, EQ in dB. Ctrl+C restores the previous output.");
}

int main(int argc, char **argv)
{
	setlocale(LC_CTYPE, "");

	bool list = false, bypass = false, keepDefault = false;
	std::string preset, output, eq;
	int seconds = 0;
	struct Knob { const char *flag; DfxDsp::Effect effect; float value; bool set; } knobs[] = {
		{"--fidelity", DfxDsp::Fidelity, 0, false},
		{"--ambience", DfxDsp::Ambience, 0, false},
		{"--surround", DfxDsp::Surround, 0, false},
		{"--boost", DfxDsp::DynamicBoost, 0, false},
		{"--bass", DfxDsp::Bass, 0, false},
	};

	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		auto next = [&]() -> std::string {
			if (i + 1 >= argc) { usage(); exit(2); }
			return argv[++i];
		};
		bool matched = false;
		for (auto &k : knobs)
			if (a == k.flag) { k.value = std::stof(next()); k.set = true; matched = true; }
		if (matched) continue;
		if (a == "--list") list = true;
		else if (a == "--preset") preset = next();
		else if (a == "--output") output = next();
		else if (a == "--eq") eq = next();
		else if (a == "--bypass") bypass = true;
		else if (a == "--keep-default") keepDefault = true;
		else if (a == "--seconds") seconds = std::stoi(next());
		else { usage(); return a == "-h" || a == "--help" ? 0 : 2; }
	}

	DfxDsp dsp;
	AudioPassthru passthru;
	Callback callback;

	passthru.setManageDefaultDevice(!keepDefault);
	if (passthru.init() != 0) {
		fprintf(stderr, "fxsound-cli: cannot start the audio engine (is PipeWire running?)\n");
		return 1;
	}

	auto devices = passthru.getSoundDevices();
	if (list) {
		for (auto &d : devices)
			printf("%c%c %-50s %s (%d ch)\n", d.isDefaultDevice ? '*' : ' ', d.isDFXDevice ? 'F' : ' ',
			       narrow(d.pwszID).c_str(), narrow(d.deviceFriendlyName).c_str(), d.deviceNumChannel);
		return 0;
	}

	if (!preset.empty() && dsp.loadPreset(widen(preset)) != 0) {
		fprintf(stderr, "fxsound-cli: cannot load preset %s\n", preset.c_str());
		return 1;
	}
	for (auto &k : knobs)
		if (k.set) dsp.setEffectValue(k.effect, k.value);
	if (!eq.empty()) {
		int band = 0;
		size_t pos = 0;
		while (pos <= eq.size() && band < dsp.getNumEqBands()) {
			size_t comma = eq.find(',', pos);
			dsp.setEqBandBoostCut(band++, std::stof(eq.substr(pos, comma - pos)));
			if (comma == std::string::npos) break;
			pos = comma + 1;
		}
		dsp.eqOn(true);
	}
	dsp.powerOn(!bypass);

	passthru.setDspProcessingModule(&dsp);
	passthru.registerCallback(&callback);

	if (!output.empty()) {
		bool found = false;
		for (auto &d : devices)
			if (d.isRealDevice && narrow(d.pwszID) == output) { passthru.setAsPlaybackDevice(d); found = true; }
		if (!found) {
			fprintf(stderr, "fxsound-cli: no output named %s (see --list)\n", output.c_str());
			return 1;
		}
	}

	std::signal(SIGINT, onSignal);
	std::signal(SIGTERM, onSignal);

	auto start = std::chrono::steady_clock::now();
	bool announced = false;
	while (!g_quit) {
		passthru.processTimer();
		if (!announced) {
			for (auto &d : passthru.getSoundDevices())
				if (d.isTargetedRealPlaybackDevice)
					printf("FxSound running -> %s%s. Ctrl+C to stop.\n", narrow(d.deviceFriendlyName).c_str(), bypass ? " (bypass)" : "");
			fflush(stdout);
			announced = true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if (seconds > 0 && std::chrono::steady_clock::now() - start >= std::chrono::seconds(seconds))
			break;
	}

	passthru.restoreDefaultPlaybackDevice();
	passthru.setDspProcessingModule(nullptr);
	puts("FxSound stopped, previous output restored.");
	return 0;
}
