/*
FxSound
Copyright (C) 2025  FxSound LLC

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
 * Linux AudioPassthru: same public API as audiopassthru/include/AudioPassthru.h,
 * implemented on PipeWire instead of WASAPI + the FxSound virtual driver.
 *
 *  - The "FxSound Audio Enhancer" device is a PipeWire virtual sink
 *    (node.name = fxsound_sink) owned by this process. No driver is needed.
 *  - While processing, it is made the system default sink. Audio arriving in
 *    it runs through DfxDsp and is played on the targeted real sink.
 *  - restoreDefaultPlaybackDevice() hands the default back to the real sink.
 *
 * SoundDevice fields keep their Windows meaning. pwszID holds the PipeWire
 * node.name, which is stable across restarts like a WASAPI endpoint ID.
 */
#ifndef _AUDIOPASSTHRU_H_
#define _AUDIOPASSTHRU_H_

#include <string>
#include <vector>
#include "DfxDsp.h"

typedef void IMMDevice; // Windows COM type; unused on Linux

struct SoundDevice {
	IMMDevice *pAllDevices = nullptr;
	bool isCaptureDevice = false;
	bool isPlaybackDevice = false;
	bool isTargetedRealPlaybackDevice = false;
	bool isRealDevice = false;
	bool isDFXDevice = false;
	bool isUserSelectedPlaybackDevice = false;
	bool isDefaultDevice = false;
	bool isActive = false;
	std::wstring pwszID;
	std::wstring pwszIDRealDevices;
	wchar_t pwszIDPreviousRealDevices[512] = {};
	std::wstring deviceFriendlyName;
	std::wstring deviceDescription;
	std::wstring deviceFriendlyNameRealDevices;
	std::wstring deviceDescriptionRealDevices;
	std::wstring deviceFormFactor;
	int deviceNumChannel = 0;
};

class AudioPassthruCallback
{
public:
	virtual ~AudioPassthruCallback() = default;
	virtual void onSoundDeviceChange(bool processing) = 0;
};

class AudioPassthruPrivate;
class AudioPassthru
{
public:
	AudioPassthru();
	~AudioPassthru();

	int init();
	void mute(bool mute);
	std::vector<SoundDevice> getSoundDevices(bool active_devices = true);
	int setBufferLength(int i_buffer_length_msecs);
	int processTimer();
	void setDspProcessingModule(DfxDsp* pDspProcessingModule);
	void setAsPlaybackDevice(const SoundDevice sound_device);
	void registerCallback(AudioPassthruCallback *callback);
	bool isPlaybackDeviceAvailable();
	bool checkDeviceChanges();
	void restoreDefaultPlaybackDevice();

	// Linux only. When false, FxSound never changes the system default sink;
	// only apps routed to "FxSound Audio Enhancer" by hand are processed.
	// Default: true (Windows behaviour). Call before init().
	void setManageDefaultDevice(bool manage);

private:
	AudioPassthruPrivate *data_;
};

#endif
