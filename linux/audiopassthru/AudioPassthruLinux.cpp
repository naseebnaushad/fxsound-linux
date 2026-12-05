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
 * PipeWire implementation of AudioPassthru (see AudioPassthru.h).
 *
 * Graph:
 *
 *   apps --> [fxsound_sink]  capture stream, media.class=Audio/Sink
 *                 |  process(): DfxDsp::processAudio() in place
 *                 v
 *            ring buffer (lock-free, single producer / single consumer)
 *                 |
 *                 v
 *            [fxsound_output] playback stream --> targeted real sink
 *
 * Feedback safety: the playback stream is only ever connected with an
 * explicit target.object that is a real sink (never fxsound_sink), with
 * node.dont-fallback / node.dont-reconnect so the session manager cannot
 * route it into our own sink when the target disappears.
 *
 * Threading: PipeWire callbacks run on the thread loop. Public methods take
 * the loop lock. AudioPassthruCallback::onSoundDeviceChange() is delivered
 * from a separate notifier thread with no locks held, because the GUI's
 * handler takes its own lock and calls back into getSoundDevices().
 */
#include "AudioPassthru.h"

#include <pipewire/pipewire.h>
#include <pipewire/extensions/metadata.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/latency-utils.h>
#include <spa/pod/builder.h>
#include <spa/utils/json.h>
#include <spa/utils/ringbuffer.h>
#include <spa/utils/result.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr const char *kSinkName = "fxsound_sink";
constexpr const char *kSinkDescription = "FxSound Audio Enhancer";
constexpr const char *kOutputName = "fxsound_output";
constexpr uint32_t kRate = 48000;
constexpr uint32_t kChannels = 2;
constexpr uint32_t kStride = kChannels * sizeof(float);
constexpr uint32_t kRingBytes = 1u << 20;         // ~2.7 s at 48 kHz stereo f32
constexpr uint32_t kMaxBlockFrames = 16384;       // largest quantum we process

bool debugEnabled()
{
	static const bool on = getenv("FXSOUND_DEBUG") != nullptr;
	return on;
}

#define FXLOG(...) do { if (debugEnabled()) { fprintf(stderr, "[audiopassthru] " __VA_ARGS__); fputc('\n', stderr); } } while (0)

std::wstring widen(const std::string &s)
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

std::string narrow(const std::wstring &w)
{
	std::string s;
	std::mbstate_t st{};
	const wchar_t *src = w.c_str();
	size_t n = wcsrtombs(nullptr, &src, 0, &st);
	if (n == static_cast<size_t>(-1)) return s;
	s.resize(n);
	src = w.c_str();
	st = {};
	wcsrtombs(&s[0], &src, n, &st);
	return s;
}

// Parse {"name":"..."} as stored in the "default" metadata.
std::string parseMetadataName(const char *json)
{
	if (json == nullptr)
		return {};
	struct spa_json it[2];
	char key[64], value[1024];
	spa_json_init(&it[0], json, strlen(json));
	if (spa_json_enter_object(&it[0], &it[1]) <= 0)
		return {};
	while (spa_json_get_string(&it[1], key, sizeof key) > 0) {
		if (strcmp(key, "name") == 0) {
			if (spa_json_get_string(&it[1], value, sizeof value) > 0)
				return value;
			return {};
		}
		const char *v;
		if (spa_json_next(&it[1], &v) <= 0)
			break;
	}
	return {};
}

} // namespace

class AudioPassthruPrivate
{
public:
	AudioPassthruPrivate();
	~AudioPassthruPrivate();

	int init();
	std::vector<SoundDevice> getSoundDevices(bool active_devices);
	int processTimer();
	void setTarget(const std::string &name);
	void restoreDefault();
	bool playbackAvailable();
	int setBufferLength(int ms);

	std::atomic<DfxDsp *> dsp_{nullptr};
	std::atomic<bool> mute_{false};
	std::atomic<bool> devices_changed_{true};
	std::atomic<AudioPassthruCallback *> callback_{nullptr};
	bool manage_default_ = true;

private:
	struct Sink {
		uint32_t id = 0;
		std::string name, description, nick, formFactor;
		int channels = 0;
		pw_proxy *proxy = nullptr;
		spa_hook listener{};
		AudioPassthruPrivate *owner = nullptr;
	};

	// PipeWire callbacks
	static void onRegistryGlobal(void *data, uint32_t id, uint32_t permissions, const char *type,
	                             uint32_t version, const struct spa_dict *props);
	static void onRegistryGlobalRemove(void *data, uint32_t id);
	static void onNodeInfo(void *data, const struct pw_node_info *info);
	static int onMetadataProperty(void *data, uint32_t subject, const char *key, const char *type, const char *value);
	static void onCoreDone(void *data, uint32_t id, int seq);
	static void onCoreError(void *data, uint32_t id, int seq, int res, const char *message);
	static void onSinkProcess(void *data);
	static void onOutputProcess(void *data);
	static void onSinkParamChanged(void *data, uint32_t id, const struct spa_pod *param);
	static void onOutputStateChanged(void *data, enum pw_stream_state old, enum pw_stream_state state, const char *error);

	bool isOurNode(const std::string &name) const { return name == kSinkName; }
	bool sinkExists(const std::string &name) const;
	std::string firstRealSink() const;
	void setDefaultSinkLocked(const std::string &name);
	void connectOutputLocked();
	void disconnectOutputLocked();
	void syncCore();
	void notify(bool processing);
	void notifierMain();
	void applyLatencyLocked();

	pw_thread_loop *loop_ = nullptr;
	pw_context *context_ = nullptr;
	pw_core *core_ = nullptr;
	pw_registry *registry_ = nullptr;
	pw_metadata *metadata_ = nullptr;
	uint32_t metadata_id_ = SPA_ID_INVALID;
	spa_hook core_listener_{}, registry_listener_{}, metadata_listener_{};
	int sync_seq_ = 0;
	bool sync_done_ = false;
	bool core_error_ = false;

	pw_stream *sink_stream_ = nullptr;
	pw_stream *out_stream_ = nullptr;
	spa_hook sink_listener_{}, out_listener_{};
	bool out_connected_ = false;
	std::string out_connected_target_;

	// Device state (protected by the loop lock).
	std::map<uint32_t, std::unique_ptr<Sink>> sinks_;
	std::string default_sink_;     // metadata default.audio.sink (effective)
	std::string target_sink_;      // real sink we play to
	bool processing_ = false;      // fxsound_sink is the default, output active
	bool need_restart_ = true;
	int buffer_ms_ = 0;

	// Audio thread state.
	spa_ringbuffer ring_{};
	std::vector<uint8_t> ring_data_;
	std::vector<float> scratch_;
	std::atomic<uint32_t> rate_{kRate};
	std::atomic<bool> flush_ring_{false};

	// Notifier.
	std::thread notifier_;
	std::mutex notify_mutex_;
	std::condition_variable notify_cv_;
	std::deque<bool> notify_queue_;
	bool notify_quit_ = false;
};

/* ---- construction ------------------------------------------------------- */

AudioPassthruPrivate::AudioPassthruPrivate()
{
	ring_data_.resize(kRingBytes);
	scratch_.resize(kMaxBlockFrames * kChannels);
	spa_ringbuffer_init(&ring_);
	notifier_ = std::thread(&AudioPassthruPrivate::notifierMain, this);
}

AudioPassthruPrivate::~AudioPassthruPrivate()
{
	if (loop_) {
		pw_thread_loop_lock(loop_);
		if (processing_ || default_sink_ == kSinkName) {
			// Never leave the system pointing at a sink that is about to vanish.
			std::string real = sinkExists(target_sink_) ? target_sink_ : firstRealSink();
			if (!real.empty())
				setDefaultSinkLocked(real);
		}
		pw_thread_loop_unlock(loop_);
		if (core_)
			syncCore(); // flush the metadata update before tearing down

		pw_thread_loop_stop(loop_);
		if (out_stream_) pw_stream_destroy(out_stream_);
		if (sink_stream_) pw_stream_destroy(sink_stream_);
		for (auto &kv : sinks_)
			if (kv.second->proxy) pw_proxy_destroy(kv.second->proxy);
		sinks_.clear();
		if (metadata_) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(metadata_));
		if (registry_) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry_));
		if (core_) pw_core_disconnect(core_);
		if (context_) pw_context_destroy(context_);
		pw_thread_loop_destroy(loop_);
	}

	{
		std::lock_guard<std::mutex> lock(notify_mutex_);
		notify_quit_ = true;
	}
	notify_cv_.notify_all();
	if (notifier_.joinable())
		notifier_.join();
}

/* ---- init --------------------------------------------------------------- */

int AudioPassthruPrivate::init()
{
	static const pw_core_events coreEvents = [] {
		pw_core_events e{};
		e.version = PW_VERSION_CORE_EVENTS;
		e.done = onCoreDone;
		e.error = onCoreError;
		return e;
	}();
	static const pw_registry_events registryEvents = [] {
		pw_registry_events e{};
		e.version = PW_VERSION_REGISTRY_EVENTS;
		e.global = onRegistryGlobal;
		e.global_remove = onRegistryGlobalRemove;
		return e;
	}();
	static const pw_stream_events sinkEvents = [] {
		pw_stream_events e{};
		e.version = PW_VERSION_STREAM_EVENTS;
		e.process = onSinkProcess;
		e.param_changed = onSinkParamChanged;
		return e;
	}();
	static const pw_stream_events outEvents = [] {
		pw_stream_events e{};
		e.version = PW_VERSION_STREAM_EVENTS;
		e.process = onOutputProcess;
		e.state_changed = onOutputStateChanged;
		return e;
	}();

	pw_init(nullptr, nullptr);

	loop_ = pw_thread_loop_new("fxsound-pw", nullptr);
	if (!loop_)
		return -1;
	context_ = pw_context_new(pw_thread_loop_get_loop(loop_), nullptr, 0);
	if (!context_)
		return -1;
	if (pw_thread_loop_start(loop_) < 0)
		return -1;

	pw_thread_loop_lock(loop_);
	core_ = pw_context_connect(context_, pw_properties_new(PW_KEY_APP_NAME, "FxSound", nullptr), 0);
	if (!core_) {
		pw_thread_loop_unlock(loop_);
		fprintf(stderr, "[audiopassthru] cannot connect to PipeWire: %s\n", strerror(errno));
		return -1;
	}
	pw_core_add_listener(core_, &core_listener_, &coreEvents, this);
	registry_ = pw_core_get_registry(core_, PW_VERSION_REGISTRY, 0);
	pw_registry_add_listener(registry_, &registry_listener_, &registryEvents, this);

	uint8_t buffer[1024];
	struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
	struct spa_audio_info_raw info{};
	info.format = SPA_AUDIO_FORMAT_F32;
	info.rate = kRate;
	info.channels = kChannels;
	info.position[0] = SPA_AUDIO_CHANNEL_FL;
	info.position[1] = SPA_AUDIO_CHANNEL_FR;
	const struct spa_pod *params[1];
	params[0] = spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info);

	// The virtual "FxSound Audio Enhancer" sink.
	sink_stream_ = pw_stream_new(core_, "FxSound",
		pw_properties_new(
			PW_KEY_MEDIA_CLASS, "Audio/Sink",
			PW_KEY_NODE_NAME, kSinkName,
			PW_KEY_NODE_DESCRIPTION, kSinkDescription,
			PW_KEY_NODE_NICK, "FxSound",
			PW_KEY_MEDIA_ROLE, "DSP",
			"device.icon-name", "audio-speakers",
			"audio.position", "FL,FR",
			nullptr));
	pw_stream_add_listener(sink_stream_, &sink_listener_, &sinkEvents, this);
	pw_stream_connect(sink_stream_, PW_DIRECTION_INPUT, PW_ID_ANY,
		static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
		params, 1);

	// Playback stream towards the real device; connected while processing.
	out_stream_ = pw_stream_new(core_, "FxSound Output",
		pw_properties_new(
			PW_KEY_MEDIA_TYPE, "Audio",
			PW_KEY_MEDIA_CATEGORY, "Playback",
			PW_KEY_NODE_NAME, kOutputName,
			PW_KEY_NODE_DESCRIPTION, "FxSound Output",
			PW_KEY_APP_NAME, "FxSound",
			PW_KEY_NODE_DONT_RECONNECT, "true",
			"node.dont-fallback", "true",
			"node.dont-move", "true",
			"audio.position", "FL,FR",
			nullptr));
	pw_stream_add_listener(out_stream_, &out_listener_, &outEvents, this);
	pw_thread_loop_unlock(loop_);

	// Wait until the registry (sinks + default metadata) has been delivered.
	syncCore();
	syncCore(); // second round: node info events for sinks bound in the first

	pw_thread_loop_lock(loop_);
	bool ok = !core_error_;
	if (target_sink_.empty() || !sinkExists(target_sink_))
		target_sink_ = (!default_sink_.empty() && !isOurNode(default_sink_) && sinkExists(default_sink_)) ? default_sink_ : firstRealSink();
	pw_thread_loop_unlock(loop_);

	FXLOG("init: default=%s target=%s sinks=%zu", default_sink_.c_str(), target_sink_.c_str(), sinks_.size());
	return ok ? 0 : -1;
}

void AudioPassthruPrivate::syncCore()
{
	pw_thread_loop_lock(loop_);
	sync_done_ = false;
	sync_seq_ = pw_core_sync(core_, PW_ID_CORE, sync_seq_);
	int waited = 0;
	while (!sync_done_ && !core_error_ && waited < 50) {
		// pw_thread_loop_timed_wait releases the lock while waiting.
		pw_thread_loop_timed_wait(loop_, 1);
		++waited;
	}
	pw_thread_loop_unlock(loop_);
}

/* ---- PipeWire: core / registry / metadata ------------------------------- */

void AudioPassthruPrivate::onCoreDone(void *data, uint32_t id, int seq)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	if (id == PW_ID_CORE && seq == self->sync_seq_) {
		self->sync_done_ = true;
		pw_thread_loop_signal(self->loop_, false);
	}
}

void AudioPassthruPrivate::onCoreError(void *data, uint32_t id, int seq, int res, const char *message)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	fprintf(stderr, "[audiopassthru] PipeWire error id=%u seq=%d: %s (%s)\n", id, seq, message ? message : "", spa_strerror(res));
	if (id == PW_ID_CORE && res == -EPIPE) {
		self->core_error_ = true;
		pw_thread_loop_signal(self->loop_, false);
	}
}

void AudioPassthruPrivate::onRegistryGlobal(void *data, uint32_t id, uint32_t, const char *type,
                                            uint32_t, const struct spa_dict *props)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);

	if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
		const char *name = props ? spa_dict_lookup(props, PW_KEY_METADATA_NAME) : nullptr;
		if (name && strcmp(name, "default") == 0 && self->metadata_ == nullptr) {
			static const pw_metadata_events metadataEvents = [] {
				pw_metadata_events e{};
				e.version = PW_VERSION_METADATA_EVENTS;
				e.property = onMetadataProperty;
				return e;
			}();
			self->metadata_ = static_cast<pw_metadata *>(
				pw_registry_bind(self->registry_, id, PW_TYPE_INTERFACE_Metadata, PW_VERSION_METADATA, 0));
			self->metadata_id_ = id;
			pw_metadata_add_listener(self->metadata_, &self->metadata_listener_, &metadataEvents, self);
		}
		return;
	}

	if (strcmp(type, PW_TYPE_INTERFACE_Node) != 0 || props == nullptr)
		return;
	const char *mediaClass = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
	if (mediaClass == nullptr || strcmp(mediaClass, "Audio/Sink") != 0)
		return;

	auto sink = std::make_unique<Sink>();
	sink->id = id;
	sink->owner = self;
	const char *v;
	if ((v = spa_dict_lookup(props, PW_KEY_NODE_NAME))) sink->name = v;
	if ((v = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION))) sink->description = v;
	if ((v = spa_dict_lookup(props, PW_KEY_NODE_NICK))) sink->nick = v;
	if (sink->name.empty())
		return;

	// Bind the node to get its full info (audio.channels, form factor).
	static const pw_node_events nodeEvents = [] {
		pw_node_events e{};
		e.version = PW_VERSION_NODE_EVENTS;
		e.info = onNodeInfo;
		return e;
	}();
	sink->proxy = static_cast<pw_proxy *>(pw_registry_bind(self->registry_, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
	if (sink->proxy)
		pw_proxy_add_object_listener(sink->proxy, &sink->listener, &nodeEvents, sink.get());

	FXLOG("sink added: %u %s (%s)", id, sink->name.c_str(), sink->description.c_str());
	self->sinks_[id] = std::move(sink);
	self->devices_changed_ = true;
	self->notify(false);
}

void AudioPassthruPrivate::onNodeInfo(void *data, const struct pw_node_info *info)
{
	auto *sink = static_cast<Sink *>(data);
	if (!info || !info->props)
		return;
	const char *v;
	if ((v = spa_dict_lookup(info->props, "audio.channels")))
		sink->channels = atoi(v);
	if ((v = spa_dict_lookup(info->props, PW_KEY_NODE_DESCRIPTION)))
		sink->description = v;
	if ((v = spa_dict_lookup(info->props, "device.form-factor")))
		sink->formFactor = v;
	else if ((v = spa_dict_lookup(info->props, "device.icon-name")))
		sink->formFactor = v;
}

void AudioPassthruPrivate::onRegistryGlobalRemove(void *data, uint32_t id)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	if (id == self->metadata_id_ && self->metadata_) {
		spa_hook_remove(&self->metadata_listener_);
		pw_proxy_destroy(reinterpret_cast<pw_proxy *>(self->metadata_));
		self->metadata_ = nullptr;
		self->metadata_id_ = SPA_ID_INVALID;
		return;
	}
	auto it = self->sinks_.find(id);
	if (it == self->sinks_.end())
		return;
	FXLOG("sink removed: %u %s", id, it->second->name.c_str());
	if (it->second->name == self->target_sink_)
		self->need_restart_ = true;
	if (it->second->proxy) {
		spa_hook_remove(&it->second->listener);
		pw_proxy_destroy(it->second->proxy);
	}
	self->sinks_.erase(it);
	self->devices_changed_ = true;
	self->notify(false);
}

int AudioPassthruPrivate::onMetadataProperty(void *data, uint32_t subject, const char *key, const char *, const char *value)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	if (subject != PW_ID_CORE || key == nullptr || strcmp(key, "default.audio.sink") != 0)
		return 0;

	std::string name = parseMetadataName(value);
	if (name == self->default_sink_)
		return 0;
	self->default_sink_ = name;
	FXLOG("default sink -> %s", name.c_str());

	if (!name.empty() && !self->isOurNode(name) && (self->manage_default_ || self->target_sink_.empty())) {
		// A real sink became the default. While processing, that means the user
		// picked a device in the system settings: play to it and take the
		// default back (Windows FxSound behaves the same). While idle the target
		// simply follows the system default.
		self->target_sink_ = name;
		if (self->processing_)
			self->need_restart_ = true;
	}
	self->devices_changed_ = true;
	self->notify(false);
	return 0;
}

/* ---- helpers (loop lock held) ------------------------------------------- */

bool AudioPassthruPrivate::sinkExists(const std::string &name) const
{
	if (name.empty())
		return false;
	for (auto &kv : sinks_)
		if (kv.second->name == name)
			return true;
	return false;
}

std::string AudioPassthruPrivate::firstRealSink() const
{
	for (auto &kv : sinks_)
		if (!isOurNode(kv.second->name))
			return kv.second->name;
	return {};
}

void AudioPassthruPrivate::setDefaultSinkLocked(const std::string &name)
{
	if (!manage_default_ || !metadata_ || name.empty())
		return;
	std::string json = "{ \"name\": \"" + name + "\" }";
	FXLOG("set default.configured.audio.sink = %s", name.c_str());
	pw_metadata_set_property(metadata_, PW_ID_CORE, "default.configured.audio.sink", "Spa:String:JSON", json.c_str());
}

void AudioPassthruPrivate::connectOutputLocked()
{
	if (target_sink_.empty() || isOurNode(target_sink_) || !sinkExists(target_sink_)) {
		disconnectOutputLocked();
		return;
	}
	if (out_connected_ && out_connected_target_ == target_sink_)
		return;
	disconnectOutputLocked();

	struct spa_dict_item items[] = { SPA_DICT_ITEM_INIT(PW_KEY_TARGET_OBJECT, target_sink_.c_str()) };
	struct spa_dict dict = SPA_DICT_INIT_ARRAY(items);
	pw_stream_update_properties(out_stream_, &dict);
	applyLatencyLocked();

	uint8_t buffer[1024];
	struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
	struct spa_audio_info_raw info{};
	info.format = SPA_AUDIO_FORMAT_F32;
	info.rate = rate_.load();
	info.channels = kChannels;
	info.position[0] = SPA_AUDIO_CHANNEL_FL;
	info.position[1] = SPA_AUDIO_CHANNEL_FR;
	const struct spa_pod *params[1];
	params[0] = spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info);

	flush_ring_ = true;
	int res = pw_stream_connect(out_stream_, PW_DIRECTION_OUTPUT, PW_ID_ANY,
		static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
		params, 1);
	if (res < 0) {
		fprintf(stderr, "[audiopassthru] cannot connect output to %s: %s\n", target_sink_.c_str(), spa_strerror(res));
		return;
	}
	out_connected_ = true;
	out_connected_target_ = target_sink_;
	FXLOG("output connected -> %s", target_sink_.c_str());
}

void AudioPassthruPrivate::disconnectOutputLocked()
{
	if (!out_connected_)
		return;
	pw_stream_disconnect(out_stream_);
	out_connected_ = false;
	out_connected_target_.clear();
	FXLOG("output disconnected");
}

void AudioPassthruPrivate::applyLatencyLocked()
{
	if (buffer_ms_ <= 0)
		return;
	uint32_t rate = rate_.load();
	uint32_t frames = std::max<uint32_t>(64, static_cast<uint32_t>(uint64_t(rate) * buffer_ms_ / 1000));
	std::string latency = std::to_string(frames) + "/" + std::to_string(rate);
	struct spa_dict_item items[] = { SPA_DICT_ITEM_INIT(PW_KEY_NODE_LATENCY, latency.c_str()) };
	struct spa_dict dict = SPA_DICT_INIT_ARRAY(items);
	if (sink_stream_) pw_stream_update_properties(sink_stream_, &dict);
	if (out_stream_) pw_stream_update_properties(out_stream_, &dict);
}

/* ---- public operations -------------------------------------------------- */

std::vector<SoundDevice> AudioPassthruPrivate::getSoundDevices(bool)
{
	std::vector<SoundDevice> devices;
	pw_thread_loop_lock(loop_);
	for (auto &kv : sinks_) {
		const Sink &s = *kv.second;
		SoundDevice d;
		d.pwszID = widen(s.name);
		d.deviceFriendlyName = widen(!s.description.empty() ? s.description : (!s.nick.empty() ? s.nick : s.name));
		d.deviceDescription = widen(!s.nick.empty() ? s.nick : s.description);
		d.deviceFormFactor = widen(s.formFactor);
		d.deviceNumChannel = s.channels > 0 ? s.channels : 2;
		d.isActive = true; // PipeWire only lists present sinks
		d.isPlaybackDevice = true;
		d.isDFXDevice = isOurNode(s.name);
		d.isRealDevice = !d.isDFXDevice;
		d.isDefaultDevice = (s.name == default_sink_);
		d.isTargetedRealPlaybackDevice = d.isRealDevice && (s.name == target_sink_);
		d.isUserSelectedPlaybackDevice = d.isTargetedRealPlaybackDevice;
		if (d.isRealDevice) {
			d.pwszIDRealDevices = d.pwszID;
			d.deviceFriendlyNameRealDevices = d.deviceFriendlyName;
			d.deviceDescriptionRealDevices = d.deviceDescription;
		}
		devices.push_back(std::move(d));
	}
	pw_thread_loop_unlock(loop_);
	return devices;
}

int AudioPassthruPrivate::processTimer()
{
	bool restarted = false;
	pw_thread_loop_lock(loop_);
	if (!processing_ || need_restart_) {
		need_restart_ = false;
		if (!sinkExists(target_sink_)) {
			std::string fallback = (!isOurNode(default_sink_) && sinkExists(default_sink_)) ? default_sink_ : std::string();
			target_sink_ = fallback;
		}
		if (!target_sink_.empty()) {
			connectOutputLocked();
			if (default_sink_ != kSinkName)
				setDefaultSinkLocked(kSinkName);
			processing_ = true;
		} else {
			// No real sink to play to: stay out of the way. A device change
			// event sets need_restart_ through notify()/the registry.
			disconnectOutputLocked();
			if (default_sink_ == kSinkName) {
				std::string real = firstRealSink();
				if (!real.empty()) setDefaultSinkLocked(real);
			}
			processing_ = false;
		}
		restarted = true;
	}
	pw_thread_loop_unlock(loop_);

	if (restarted) {
		FXLOG("processTimer: (re)started, target=%s", target_sink_.c_str());
		notify(true);
	}
	return 0;
}

void AudioPassthruPrivate::setTarget(const std::string &name)
{
	pw_thread_loop_lock(loop_);
	if (!isOurNode(name) && sinkExists(name)) {
		target_sink_ = name;
		if (processing_) {
			connectOutputLocked();
			need_restart_ = false;
		} else {
			// Windows semantics: selecting an output while FxSound is off makes
			// it the system default playback device.
			setDefaultSinkLocked(name);
		}
	}
	pw_thread_loop_unlock(loop_);
}

void AudioPassthruPrivate::restoreDefault()
{
	pw_thread_loop_lock(loop_);
	if (default_sink_ == kSinkName || processing_) {
		std::string real = sinkExists(target_sink_) ? target_sink_ : firstRealSink();
		if (!real.empty())
			setDefaultSinkLocked(real);
	}
	disconnectOutputLocked();
	processing_ = false;
	need_restart_ = true;
	pw_thread_loop_unlock(loop_);
}

bool AudioPassthruPrivate::playbackAvailable()
{
	pw_thread_loop_lock(loop_);
	bool ok = sinkExists(target_sink_);
	pw_thread_loop_unlock(loop_);
	return ok;
}

int AudioPassthruPrivate::setBufferLength(int ms)
{
	pw_thread_loop_lock(loop_);
	buffer_ms_ = ms;
	applyLatencyLocked();
	pw_thread_loop_unlock(loop_);
	return 0;
}

/* ---- notifier ----------------------------------------------------------- */

void AudioPassthruPrivate::notify(bool processing)
{
	{
		std::lock_guard<std::mutex> lock(notify_mutex_);
		// Coalesce bursts (device add = node + several info events).
		if (notify_queue_.empty() || notify_queue_.back() != processing)
			notify_queue_.push_back(processing);
	}
	notify_cv_.notify_one();
}

void AudioPassthruPrivate::notifierMain()
{
	std::unique_lock<std::mutex> lock(notify_mutex_);
	for (;;) {
		notify_cv_.wait(lock, [this] { return notify_quit_ || !notify_queue_.empty(); });
		if (notify_quit_)
			return;
		// Let a burst of registry events settle before reporting.
		lock.unlock();
		std::this_thread::sleep_for(std::chrono::milliseconds(150));
		lock.lock();
		if (notify_quit_)
			return;
		std::deque<bool> pending;
		pending.swap(notify_queue_);
		lock.unlock();
		if (auto *cb = callback_.load()) {
			bool sentFalse = false, sentTrue = false;
			for (bool p : pending) {
				if (p && !sentTrue) { cb->onSoundDeviceChange(true); sentTrue = true; }
				if (!p && !sentFalse) { cb->onSoundDeviceChange(false); sentFalse = true; }
			}
		}
		lock.lock();
	}
}

/* ---- audio callbacks (RT) ----------------------------------------------- */

void AudioPassthruPrivate::onSinkParamChanged(void *data, uint32_t id, const struct spa_pod *param)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	if (param == nullptr || id != SPA_PARAM_Format)
		return;
	struct spa_audio_info_raw info{};
	if (spa_format_audio_raw_parse(param, &info) >= 0 && info.rate > 0) {
		self->rate_ = info.rate;
		FXLOG("sink format: rate=%u channels=%u", info.rate, info.channels);
	}
}

void AudioPassthruPrivate::onSinkProcess(void *data)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	struct pw_buffer *b = pw_stream_dequeue_buffer(self->sink_stream_);
	if (!b)
		return;
	struct spa_buffer *buf = b->buffer;
	struct spa_data *d = &buf->datas[0];
	if (d->data && d->chunk) {
		uint32_t offs = std::min(d->chunk->offset, d->maxsize);
		uint32_t size = std::min(d->chunk->size, d->maxsize - offs);
		uint32_t frames = std::min<uint32_t>(size / kStride, kMaxBlockFrames);
		if (frames > 0) {
			float *block = self->scratch_.data();
			memcpy(block, SPA_PTROFF(d->data, offs, void), frames * kStride);

			if (DfxDsp *dsp = self->dsp_.load(std::memory_order_acquire)) {
				// Same call sequence as the Windows passthru: 32-bit float, in place.
				dsp->setSignalFormat(32, kChannels, static_cast<int>(self->rate_.load()), 32);
				dsp->processAudio(reinterpret_cast<short *>(block), reinterpret_cast<short *>(block), static_cast<int>(frames), 0);
			}

			uint32_t index;
			int32_t filled = spa_ringbuffer_get_write_index(&self->ring_, &index);
			uint32_t bytes = frames * kStride;
			if (filled >= 0 && static_cast<uint32_t>(filled) + bytes <= kRingBytes) {
				spa_ringbuffer_write_data(&self->ring_, self->ring_data_.data(), kRingBytes,
				                          index & (kRingBytes - 1), block, bytes);
				spa_ringbuffer_write_update(&self->ring_, index + bytes);
			}
			// else: consumer is not running (output disconnected); drop.
		}
	}
	pw_stream_queue_buffer(self->sink_stream_, b);
}

void AudioPassthruPrivate::onOutputProcess(void *data)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	struct pw_buffer *b = pw_stream_dequeue_buffer(self->out_stream_);
	if (!b)
		return;
	struct spa_data *d = &b->buffer->datas[0];
	if (!d->data) {
		pw_stream_queue_buffer(self->out_stream_, b);
		return;
	}
	uint32_t frames = d->maxsize / kStride;
	if (b->requested)
		frames = std::min<uint32_t>(frames, static_cast<uint32_t>(b->requested));
	uint32_t want = frames * kStride;
	uint8_t *dst = static_cast<uint8_t *>(d->data);

	uint32_t index;
	int32_t avail = spa_ringbuffer_get_read_index(&self->ring_, &index);
	if (avail < 0) avail = 0;

	if (self->flush_ring_.exchange(false)) {
		// Fresh connection: drop stale audio buffered while disconnected.
		index += static_cast<uint32_t>(avail);
		spa_ringbuffer_read_update(&self->ring_, index);
		avail = 0;
	}

	// Bound latency: keep at most two output quanta buffered.
	uint32_t maxFill = std::max<uint32_t>(want * 2, 1024 * kStride);
	if (static_cast<uint32_t>(avail) > maxFill + want) {
		uint32_t skip = static_cast<uint32_t>(avail) - maxFill;
		skip -= skip % kStride;
		index += skip;
		avail -= static_cast<int32_t>(skip);
	}

	uint32_t got = std::min<uint32_t>(static_cast<uint32_t>(avail), want);
	got -= got % kStride;
	if (got > 0) {
		spa_ringbuffer_read_data(&self->ring_, self->ring_data_.data(), kRingBytes,
		                         index & (kRingBytes - 1), dst, got);
		index += got;
	}
	spa_ringbuffer_read_update(&self->ring_, index);
	if (got < want)
		memset(dst + got, 0, want - got);
	if (self->mute_.load(std::memory_order_relaxed))
		memset(dst, 0, want);

	d->chunk->offset = 0;
	d->chunk->stride = kStride;
	d->chunk->size = want;
	pw_stream_queue_buffer(self->out_stream_, b);
}

void AudioPassthruPrivate::onOutputStateChanged(void *data, enum pw_stream_state, enum pw_stream_state state, const char *error)
{
	auto *self = static_cast<AudioPassthruPrivate *>(data);
	FXLOG("output stream: %s%s%s", pw_stream_state_as_string(state), error ? " - " : "", error ? error : "");
	if (state == PW_STREAM_STATE_ERROR) {
		self->out_connected_ = false;
		self->need_restart_ = true;
	}
}

/* ---- AudioPassthru facade ----------------------------------------------- */

AudioPassthru::AudioPassthru() : data_(new AudioPassthruPrivate()) {}
AudioPassthru::~AudioPassthru() { delete data_; }

int AudioPassthru::init() { return data_->init(); }
void AudioPassthru::mute(bool mute) { data_->mute_ = mute; }
std::vector<SoundDevice> AudioPassthru::getSoundDevices(bool active_devices) { return data_->getSoundDevices(active_devices); }
int AudioPassthru::setBufferLength(int ms) { return data_->setBufferLength(ms); }
int AudioPassthru::processTimer() { return data_->processTimer(); }
void AudioPassthru::setDspProcessingModule(DfxDsp *dsp) { data_->dsp_.store(dsp, std::memory_order_release); }
void AudioPassthru::setAsPlaybackDevice(const SoundDevice sound_device) { data_->setTarget(narrow(sound_device.pwszID)); }
void AudioPassthru::registerCallback(AudioPassthruCallback *callback) { data_->callback_ = callback; }
bool AudioPassthru::isPlaybackDeviceAvailable() { return data_->playbackAvailable(); }
bool AudioPassthru::checkDeviceChanges() { return data_->devices_changed_.exchange(false); }
void AudioPassthru::restoreDefaultPlaybackDevice() { data_->restoreDefault(); }
void AudioPassthru::setManageDefaultDevice(bool manage) { data_->manage_default_ = manage; }
