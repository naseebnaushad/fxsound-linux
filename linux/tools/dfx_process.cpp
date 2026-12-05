/*
 * dfx_process: run audio through DfxDsp offline, deterministically, to compare
 * builds bit for bit (Linux GCC, 32-bit, MinGW/Windows, MSVC). Standard C++ and
 * the public DfxDsp API only, so the same file builds everywhere.
 *
 *   dfx_process <out.f32> <rate> <preset.fac | -> [options]
 *     --in FILE        raw float32 stereo input (default: built-in test signal)
 *     --effects a,b,c,d,e  fidelity,ambience,surround,dynamic boost,bass (0-10)
 *     --bypass         DSP powered off
 *     --block N        frames per processAudio() call (default 480 = 10 ms @ 48k)
 *     --bands N        EQ band count (default 10, the app's default)
 *     --params FILE    write every DSP parameter after setup (text, %.9g)
 *     --gen-only       write the built-in test signal to <out.f32> and exit
 *
 * Setup mirrors the app: FxController::setPreset() (load, then re-apply effects
 * and EQ) and the Windows AudioPassthru processing loop (setSignalFormat(32,...)
 * then in-place 32-bit float processAudio() for every block).
 *
 * Output: raw little-endian float32 interleaved stereo.
 */
#include "DfxDsp.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	constexpr int kCh = 2;

	// Deterministic test programme (no libm randomness): sweep, noise,
	// multitone, impulses, loud/quiet steps; L and R differ so the stereo
	// effects (ambience, surround) have something to work on.
	std::vector<float> testSignal(int rate)
	{
		const double pi = 3.14159265358979323846;
		std::vector<float> s;
		auto push = [&](double l, double r) { s.push_back((float)l); s.push_back((float)r); };

		// 3 s log sweep 20 Hz -> 20 kHz, -12 dBFS, R a quarter period behind.
		int n = 3 * rate;
		double phase = 0;
		for (int i = 0; i < n; i++)
		{
			double f = 20.0 * std::pow(1000.0, (double)i / n);
			phase += 2 * pi * f / rate;
			push(0.25 * std::sin(phase), 0.25 * std::sin(phase - pi / 2));
		}
		// 2 s white noise, -18 dBFS, independent channels (32-bit LCG).
		uint32_t a = 1, b = 7;
		auto lcg = [](uint32_t& x) { x = x * 1664525u + 1013904223u; return (double)(x >> 8) / 8388608.0 - 1.0; };
		for (int i = 0; i < 2 * rate; i++)
		{
			double l = lcg(a), r = lcg(b);
			push(0.125 * l, 0.125 * r);
		}
		// 2 s multitone (60, 440, 3000, 9000 Hz).
		for (int i = 0; i < 2 * rate; i++)
		{
			double t = (double)i / rate;
			double v = 0.08 * (std::sin(2 * pi * 60 * t) + std::sin(2 * pi * 440 * t) +
			                   std::sin(2 * pi * 3000 * t) + std::sin(2 * pi * 9000 * t));
			push(v, -v);
		}
		// 1 s impulses every 100 ms.
		for (int i = 0; i < rate; i++)
		{
			bool hit = i % (rate / 10) == 0;
			push(hit ? 0.9 : 0.0, hit ? -0.9 : 0.0);
		}
		// 2 s dynamics: 1 kHz alternating -40 dBFS / -3 dBFS every 250 ms.
		for (int i = 0; i < 2 * rate; i++)
		{
			double t = (double)i / rate;
			double g = ((i / (rate / 4)) % 2) ? 0.7 : 0.01;
			push(g * std::sin(2 * pi * 1000 * t), g * std::sin(2 * pi * 1000 * t + 1));
		}
		return s;
	}

	std::wstring widen(const char* s)
	{
		std::wstring w;
		while (*s) w += (wchar_t)(unsigned char)*s++; // ASCII paths
		return w;
	}

	void writeParams(DfxDsp& dsp, const char* path)
	{
		FILE* f = std::fopen(path, "w");
		if (!f) return;
		const char* names[] = { "fidelity", "ambience", "surround", "dynamic_boost", "bass" };
		for (int e = 0; e < DfxDsp::NumEffects; e++)
			std::fprintf(f, "effect.%s %.9g\n", names[e], dsp.getEffectValue((DfxDsp::Effect)e));
		std::fprintf(f, "power %d\n", dsp.isPowerOn() ? 1 : 0);
		std::fprintf(f, "balance %.9g\n", dsp.getBalance());
		std::fprintf(f, "normalization %.9g\n", dsp.getNormalization());
		std::fprintf(f, "volume_leveling %.9g\n", dsp.getVolumeLeveling());
		std::fprintf(f, "master_gain %.9g\n", dsp.getMasterGain());
		std::fprintf(f, "filter_q %.9g\n", dsp.getFilterQ());
		int bands = dsp.getNumEqBands();
		std::fprintf(f, "eq.bands %d\n", bands);
		for (int b = 0; b < bands; b++)
		{
			float lo = 0, hi = 0;
			dsp.getEqBandFrequencyRange(b, &lo, &hi);
			std::fprintf(f, "eq.%d freq %.9g gain %.9g range %.9g %.9g\n", b,
			             dsp.getEqBandFrequency(b), dsp.getEqBandBoostCut(b), lo, hi);
		}
		std::fclose(f);
	}
}

int main(int argc, char** argv)
{
	if (argc < 4)
	{
		std::fprintf(stderr, "usage: %s <out.f32> <rate> <preset.fac|-> [--in F] [--effects a,b,c,d,e] [--bypass] [--block N] [--params F]\n", argv[0]);
		return 2;
	}
	const char* out_path = argv[1];
	int rate = std::atoi(argv[2]);
	const char* preset = argv[3];
	const char* in_path = nullptr;
	const char* effects = nullptr;
	const char* params_path = nullptr;
	bool bypass = false;
	bool gen_only = false; // write the built-in test signal to <out> and exit
	int block = 480;
	int bands = 10; // FxController::DEFAULT_NUM_EQ_BANDS
	for (int i = 4; i < argc; i++)
	{
		if (!std::strcmp(argv[i], "--in") && i + 1 < argc) in_path = argv[++i];
		else if (!std::strcmp(argv[i], "--effects") && i + 1 < argc) effects = argv[++i];
		else if (!std::strcmp(argv[i], "--params") && i + 1 < argc) params_path = argv[++i];
		else if (!std::strcmp(argv[i], "--block") && i + 1 < argc) block = std::atoi(argv[++i]);
		else if (!std::strcmp(argv[i], "--bands") && i + 1 < argc) bands = std::atoi(argv[++i]);
		else if (!std::strcmp(argv[i], "--bypass")) bypass = true;
		else if (!std::strcmp(argv[i], "--gen-only")) gen_only = true;
		else { std::fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
	}

	std::vector<float> audio;
	if (in_path)
	{
		FILE* f = std::fopen(in_path, "rb");
		if (!f) { std::perror(in_path); return 1; }
		float buf[4096];
		size_t n;
		while ((n = std::fread(buf, sizeof(float), 4096, f)) > 0)
			audio.insert(audio.end(), buf, buf + n);
		std::fclose(f);
		audio.resize(audio.size() / kCh * kCh);
	}
	else
		audio = testSignal(rate);

	if (gen_only)
	{
		FILE* f = std::fopen(out_path, "wb");
		if (!f) { std::perror(out_path); return 1; }
		std::fwrite(audio.data(), sizeof(float), audio.size(), f);
		std::fclose(f);
		return 0;
	}

	DfxDsp dsp;
	dsp.setSignalFormat(32, kCh, rate, 32);
	dsp.setNumBands(bands); // FxController::init() applies the band count before any preset

	if (std::strcmp(preset, "-") != 0)
	{
		if (dsp.loadPreset(widen(preset)) != 0)
		{
			std::fprintf(stderr, "loadPreset failed: %s\n", preset);
			return 1;
		}
		// FxController::setPreset(): re-apply effects (get is 0-1, set is 0-10) and EQ.
		for (int e = 0; e < DfxDsp::NumEffects; e++)
			dsp.setEffectValue((DfxDsp::Effect)e, dsp.getEffectValue((DfxDsp::Effect)e) * 10);
		for (int b = 0; b < dsp.getNumEqBands(); b++)
		{
			dsp.setEqBandFrequency(b, dsp.getEqBandFrequency(b));
			dsp.setEqBandBoostCut(b, dsp.getEqBandBoostCut(b));
		}
	}
	if (effects)
	{
		float v[DfxDsp::NumEffects] = {};
		if (std::sscanf(effects, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]) != 5)
		{
			std::fprintf(stderr, "--effects needs 5 values\n");
			return 2;
		}
		for (int e = 0; e < DfxDsp::NumEffects; e++)
			dsp.setEffectValue((DfxDsp::Effect)e, v[e]);
	}
	dsp.powerOn(!bypass);

	if (params_path)
		writeParams(dsp, params_path);

	// The Windows AudioPassthru loop: format check, then in-place processing.
	size_t frames = audio.size() / kCh;
	for (size_t pos = 0; pos < frames; pos += (size_t)block)
	{
		int n = (int)((frames - pos) < (size_t)block ? (frames - pos) : (size_t)block);
		float* p = audio.data() + pos * kCh;
		dsp.setSignalFormat(32, kCh, rate, 32);
		dsp.processAudio(reinterpret_cast<short*>(p), reinterpret_cast<short*>(p), n, 0);
	}

	FILE* f = std::fopen(out_path, "wb");
	if (!f) { std::perror(out_path); return 1; }
	std::fwrite(audio.data(), sizeof(float), audio.size(), f);
	std::fclose(f);
	return 0;
}
