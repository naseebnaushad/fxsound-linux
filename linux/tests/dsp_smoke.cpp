// Smoke test for the Linux build of DfxDsp: processes a test signal with the
// DSP bypassed and engaged, loads a factory preset, and checks the output is
// finite, bounded and actually changed by processing.
#include "DfxDsp.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static constexpr int kRate = 48000, kCh = 2, kFrames = 480;

static double runBlocks(DfxDsp &dsp, int blocks, bool &finite, float &peak)
{
	std::vector<float> buf(kFrames * kCh);
	double sumSq = 0;
	long n = 0, t = 0;
	finite = true;
	peak = 0;
	for (int b = 0; b < blocks; ++b) {
		for (int i = 0; i < kFrames; ++i, ++t) {
			// 100 Hz + 3 kHz at -12 dBFS, so bass and treble enhancement both show.
			float s = 0.125f * std::sin(2 * M_PI * 100.0 * t / kRate) + 0.125f * std::sin(2 * M_PI * 3000.0 * t / kRate);
			buf[i * 2] = buf[i * 2 + 1] = s;
		}
		dsp.setSignalFormat(32, kCh, kRate, 32);
		dsp.processAudio(reinterpret_cast<short *>(buf.data()), reinterpret_cast<short *>(buf.data()), kFrames, 0);
		if (b < blocks / 2)
			continue; // skip warm-up / smoothing
		for (float v : buf) {
			if (!std::isfinite(v)) finite = false;
			peak = std::fmax(peak, std::fabs(v));
			sumSq += double(v) * v;
			++n;
		}
	}
	return std::sqrt(sumSq / n);
}

int main(int argc, char **argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	int failures = 0;
	auto check = [&](bool ok, const char *what) {
		std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
		if (!ok) ++failures;
	};

	DfxDsp dsp;
	bool finite;
	float peak;

	dsp.powerOn(false);
	double rmsOff = runBlocks(dsp, 200, finite, peak);
	std::printf("      bypass: rms=%.4f peak=%.4f\n", rmsOff, peak);
	check(finite, "bypass output is finite");
	check(std::fabs(rmsOff - 0.125) < 0.01, "bypass is transparent (rms ~= 0.125)");

	dsp.powerOn(true);
	dsp.setEffectValue(DfxDsp::Fidelity, 8.0f); // set: 0..10, get: 0..1 (upstream API convention)
	dsp.setEffectValue(DfxDsp::Bass, 8.0f);
	dsp.setEffectValue(DfxDsp::DynamicBoost, 6.0f);
	dsp.setEffectValue(DfxDsp::Ambience, 3.0f);
	dsp.setEffectValue(DfxDsp::Surround, 3.0f);
	std::printf("      fidelity readback=%.2f bass=%.2f bands=%d\n",
	            dsp.getEffectValue(DfxDsp::Fidelity), dsp.getEffectValue(DfxDsp::Bass), dsp.getNumEqBands());
	check(std::fabs(dsp.getEffectValue(DfxDsp::Bass) - 0.8f) < 0.02f, "effect value round-trips");

	double rmsOn = runBlocks(dsp, 200, finite, peak);
	std::printf("      engaged: rms=%.4f peak=%.4f\n", rmsOn, peak);
	check(finite, "processed output is finite");
	check(std::fabs(rmsOn - rmsOff) > 0.005, "processing changes the signal");
	check(peak <= 1.0f, "processed output does not clip");

	if (argc > 1) {
		std::string p(argv[1]);
		std::wstring wp(p.begin(), p.end());
		int r = dsp.loadPreset(wp);
		DfxPreset info = dsp.getPresetInfo(wp);
		std::string name(info.name.begin(), info.name.end());
		std::printf("      preset '%s' load=%d fidelity=%.2f bass=%.2f eq[0]=%.2f\n", name.c_str(), r,
		            dsp.getEffectValue(DfxDsp::Fidelity), dsp.getEffectValue(DfxDsp::Bass), dsp.getEqBandBoostCut(0));
		check(r == 0, "factory preset loads");
		check(!name.empty(), "preset name is read (wide-format %s path)");
		double rmsPreset = runBlocks(dsp, 200, finite, peak);
		check(finite && peak <= 1.0f, "preset processing finite and unclipped");
		std::printf("      preset: rms=%.4f peak=%.4f\n", rmsPreset, peak);

		// savePreset(name, directory) writes <directory>\<name>.fac
		const char *tmp = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
		std::string dirN = std::string(tmp) + "/dfx_smoke_presets";
		std::string mk = "mkdir -p '" + dirN + "'";
		if (std::system(mk.c_str()) != 0) return 2;
		std::wstring dir(dirN.begin(), dirN.end());
		check(dsp.savePreset(L"Round Trip ü", dir) == 0, "preset saves");
		std::wstring out = dir + L"/Round Trip ü.fac";
		FILE *f = fopen((dirN + "/Round Trip \xc3\xbc.fac").c_str(), "r");
		check(f != nullptr, "saved preset lands at <dir>/<name>.fac (backslash join translated)");
		if (f) {
			fclose(f);
			DfxPreset back = dsp.getPresetInfo(out);
			check(back.name == L"Round Trip ü", "saved preset name round-trips (incl. non-ASCII)");
			check(dsp.loadPreset(out) == 0, "saved preset loads back");
		}
	}

	std::printf("%s\n", failures ? "SOME TESTS FAILED" : "ALL PASSED");
	return failures ? 1 : 0;
}
