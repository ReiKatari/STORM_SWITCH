// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <span>
#include <vector>

#include "audio_core/common/common.h"
#include "audio_core/sink/cubeb_sink.h"
#include "common/alignment.h"
#include "audio_core/sink/sink_stream.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/scope_exit.h"
#include "core/core.h"

#ifdef _WIN32
#include <objbase.h>
#undef CreateEvent
#endif

#ifdef __ANDROID__
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <sys/system_properties.h>
#endif

namespace AudioCore::Sink {
#ifdef __ANDROID__
namespace {
bool ShouldPreferOpenSLESOnAndroid() {
    auto get_prop_lower = [](const char* key) {
        char buf[PROP_VALUE_MAX]{};
        __system_property_get(key, buf);
        std::string s(buf);
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    const std::string zui = get_prop_lower("ro.build.version.zui");
    const std::string zuk = get_prop_lower("ro.com.zuk.version.os");
    const std::string manufacturer = get_prop_lower("ro.product.manufacturer");
    const std::string brand = get_prop_lower("ro.product.brand");
    const std::string model = get_prop_lower("ro.product.model");
    if (!zui.empty() || !zuk.empty()) {
        return true;
    }
    if (manufacturer.find("lenovo") != std::string::npos ||
        brand.find("lenovo") != std::string::npos ||
        model.find("tb321") != std::string::npos ||
        model.find("tb320") != std::string::npos ||
        model.find("tb-9707") != std::string::npos ||
        model.find("y700") != std::string::npos) {
        return true;
    }
    return false;
}
} // namespace
#endif
/**
 * Cubeb sink stream, responsible for sinking samples to hardware.
 */
class CubebSinkStream final : public SinkStream {
public:
    /**
     * Create a new sink stream.
     *
     * @param ctx_             - Cubeb context to create this stream with.
     * @param device_channels_ - Number of channels supported by the hardware.
     * @param system_channels_ - Number of channels the audio systems expect.
     * @param output_device    - Cubeb output device id.
     * @param input_device     - Cubeb input device id.
     * @param name_            - Name of this stream.
     * @param type_            - Type of this stream.
     * @param system_          - Core system.
     * @param event            - Event used only for audio renderer, signalled on buffer consume.
     */
    CubebSinkStream(cubeb* ctx_, u32 device_channels_, u32 system_channels_,
                    cubeb_devid output_device, cubeb_devid input_device, const std::string& name_,
                    StreamType type_, Core::System& system_,
                    std::atomic<u32>* sink_adaptive_latency_)
        : SinkStream(system_, type_), ctx{ctx_}, output_device_id{output_device},
          input_device_id{input_device}, sink_adaptive_latency{sink_adaptive_latency_} {
#ifdef _WIN32
        com_init_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com_init_thread_id = GetCurrentThreadId();
#endif
        name = name_;
        device_channels = device_channels_;
        system_channels = system_channels_;

        stream_params = {};
        stream_params.rate = TargetSampleRate;
        stream_params.channels = device_channels;
        stream_params.format = CUBEB_SAMPLE_S16LE;
        stream_params.prefs = CUBEB_STREAM_PREF_NONE;
        switch (stream_params.channels) {
        case 1:
            stream_params.layout = CUBEB_LAYOUT_MONO;
            break;
        case 2:
            stream_params.layout = CUBEB_LAYOUT_STEREO;
            break;
        case 6:
            stream_params.layout = CUBEB_LAYOUT_3F2_LFE;
            break;
        }

        u32 minimum_latency{0};
        const auto latency_error = cubeb_get_min_latency(ctx, &stream_params, &minimum_latency);
        if (latency_error != CUBEB_OK) {
            LOG_CRITICAL(Audio_Sink, "Error getting minimum latency, error: {}", latency_error);
            minimum_latency = TargetSampleCount * 2;
        }

        u32 latency_floor = TargetSampleCount * 2;
        if (Settings::IsCurrentProgramSwitch2()) {
#ifdef __ANDROID__
            latency_floor = (std::max)(latency_floor, 1440U);
#else
            latency_floor = (std::max)(latency_floor, 960U);
#endif
        }
        if (sink_adaptive_latency != nullptr) {
            latency_floor = (std::max)(
                latency_floor, sink_adaptive_latency->load(std::memory_order_acquire));
        }
        minimum_latency = (std::max)(minimum_latency, latency_floor);
        // Align latency to integer multiple of TargetSampleCount (240 frames / 5ms) to prevent jitter and underruns
        minimum_latency = Common::AlignUp(minimum_latency, TargetSampleCount);

        (void)InitBackendStream(minimum_latency);
    }

    bool InitBackendStream(u32 requested_latency) {
        LOG_INFO(Service_Audio,
                 "Opening cubeb stream {} type {} with: rate {} channels {} (system channels {}) "
                 "latency {}",
                 name, type, stream_params.rate, stream_params.channels, system_channels,
                 requested_latency);

        auto init_error{0};
        if (type == StreamType::In) {
            init_error = cubeb_stream_init(ctx, &stream_backend, name.c_str(), input_device_id,
                                           &stream_params, output_device_id, nullptr,
                                           requested_latency, &CubebSinkStream::DataCallback,
                                           &CubebSinkStream::StateCallback, this);
        } else {
            init_error = cubeb_stream_init(ctx, &stream_backend, name.c_str(), input_device_id,
                                           nullptr, output_device_id, &stream_params,
                                           requested_latency, &CubebSinkStream::DataCallback,
                                           &CubebSinkStream::StateCallback, this);
        }

        if (init_error != CUBEB_OK && output_device_id != nullptr) {
            LOG_WARNING(Audio_Sink, "Retrying cubeb stream init with default output device");
            init_error = cubeb_stream_init(ctx, &stream_backend, name.c_str(), input_device_id,
                                           nullptr, nullptr, &stream_params, requested_latency,
                                           &CubebSinkStream::DataCallback,
                                           &CubebSinkStream::StateCallback, this);
        }
        u32 active_latency = requested_latency;
        if (init_error != CUBEB_OK) {
            constexpr u32 fallback_latency = TargetSampleCount * 4;
            LOG_WARNING(Audio_Sink, "Retrying cubeb stream init with relaxed latency ({} frames)",
                        fallback_latency);
            active_latency = (std::max)(requested_latency, fallback_latency);
            init_error = cubeb_stream_init(ctx, &stream_backend, name.c_str(), input_device_id,
                                           nullptr, nullptr, &stream_params, active_latency,
                                           &CubebSinkStream::DataCallback,
                                           &CubebSinkStream::StateCallback, this);
        }
        if (init_error != CUBEB_OK) {
            LOG_CRITICAL(Audio_Sink, "Error initializing cubeb stream, error: {}", init_error);
            return false;
        }
        current_latency_frames = active_latency;
        return true;
    }

    /**
     * Destroy the sink stream.
     */
    ~CubebSinkStream() override {
        LOG_DEBUG(Service_Audio, "Destructing cubeb stream {}", name);

        if (!ctx) {
            return;
        }

        Finalize();

#ifdef _WIN32
        if (SUCCEEDED(com_init_result) && GetCurrentThreadId() == com_init_thread_id) {
            CoUninitialize();
        }
#endif
    }

    /**
     * Finalize the sink stream.
     */
    void Finalize() override {
        cubeb_stream* local_stream = nullptr;
        std::swap(local_stream, stream_backend);
        if (local_stream) {
            if (!paused) {
                SignalPause();
                cubeb_stream_stop(local_stream);
            }
            cubeb_stream_destroy(local_stream);
        }
    }

    /**
     * Start the sink stream.
     *
     * @param resume - Set to true if this is resuming the stream a previously-active stream.
     *                 Default false.
     */
    void Start(bool resume = false) override {
        if (!ctx || !paused || !stream_backend) {
            return;
        }

        // I-04: If underruns raised the sink's adaptive latency target while stopped/paused,
        // safely recreate the Cubeb stream at the higher latency off the audio thread.
        if (sink_adaptive_latency != nullptr) {
            const u32 target_latency = sink_adaptive_latency->load(std::memory_order_acquire);
            if (target_latency > current_latency_frames) {
                cubeb_stream_destroy(stream_backend);
                stream_backend = nullptr;
                if (!InitBackendStream(target_latency)) {
                    return;
                }
            }
        }

        paused = false;
        if (cubeb_stream_start(stream_backend) != CUBEB_OK) {
            LOG_CRITICAL(Audio_Sink, "Error starting cubeb stream");
        }
    }

    /**
     * Stop the sink stream.
     */
    void Stop() override {
        if (!ctx || paused) {
            return;
        }

        SignalPause();
        if (stream_backend) {
            if (cubeb_stream_stop(stream_backend) != CUBEB_OK) {
                LOG_CRITICAL(Audio_Sink, "Error stopping cubeb stream");
            }
        }
    }

private:
    /**
     * Main callback from Cubeb. Either expects samples from us (audio render/audio out), or will
     * provide samples to be copied (audio in).
     *
     * @param stream      - Cubeb-specific data about the stream.
     * @param user_data   - Custom data pointer passed along, points to a CubebSinkStream.
     * @param in_buff     - Input buffer to be used if the stream is an input type.
     * @param out_buff    - Output buffer to be used if the stream is an output type.
     * @param num_frames_ - Number of frames of audio in the buffers. Note: Not number of samples.
     */
    static long DataCallback([[maybe_unused]] cubeb_stream* stream, void* user_data,
                             [[maybe_unused]] const void* in_buff, void* out_buff,
                             long num_frames_) {
        auto* impl = static_cast<CubebSinkStream*>(user_data);
        if (!impl) {
            return -1;
        }

        const std::size_t num_channels = impl->GetDeviceChannels();
        const std::size_t frame_size = num_channels;
        const std::size_t num_frames{static_cast<size_t>(num_frames_)};

        if (impl->type == StreamType::In) {
            std::span<const s16> input_buffer{reinterpret_cast<const s16*>(in_buff),
                                              num_frames * frame_size};
            impl->ProcessAudioIn(input_buffer, num_frames);
        } else {
            std::span<s16> output_buffer{reinterpret_cast<s16*>(out_buff), num_frames * frame_size};
            impl->ProcessAudioOutAndRender(output_buffer, num_frames);
        }

        return num_frames_;
    }

    /**
     * Cubeb callback for if a device state changes. Unused currently.
     *
     * @param stream      - Cubeb-specific data about the stream.
     * @param user_data   - Custom data pointer passed along, points to a CubebSinkStream.
     * @param state       - New state of the device.
     */
    static void StateCallback(cubeb_stream*, void*, cubeb_state) {}

    void OnUnderrunBurst(u32 total_underruns_) override {
        if (sink_adaptive_latency == nullptr) {
            return;
        }
        constexpr u32 max_adaptive_latency = TargetSampleCount * 8; // 1920 frames (40 ms)
        const u32 next_latency =
            (std::min)(max_adaptive_latency,
                       Common::AlignUp(current_latency_frames + TargetSampleCount,
                                       TargetSampleCount));
        u32 prev = sink_adaptive_latency->load(std::memory_order_acquire);
        while (prev < next_latency &&
               !sink_adaptive_latency->compare_exchange_weak(prev, next_latency,
                                                             std::memory_order_acq_rel)) {}
        LOG_DEBUG(Audio_Sink,
                  "Cubeb stream {} underrun burst (total={}): cushion={}, adaptive_latency={}",
                  name, total_underruns_, GetAdaptiveCushionBuffers(),
                  sink_adaptive_latency->load(std::memory_order_relaxed));
    }

    /// Main Cubeb context
    cubeb* ctx{};
    /// Cubeb stream backend
    cubeb_stream* stream_backend{};
    cubeb_stream_params stream_params{};
    cubeb_devid output_device_id{};
    cubeb_devid input_device_id{};
    std::atomic<u32>* sink_adaptive_latency{nullptr};
    u32 current_latency_frames{0};
#ifdef _WIN32
    u32 com_init_result = 0x80004005u; // E_FAIL
    unsigned long com_init_thread_id = 0;
#endif
};

CubebSink::CubebSink(std::string_view target_device_name) {
    // Cubeb requires COM to be initialized on the thread calling cubeb_init on Windows
#ifdef _WIN32
    com_init_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    com_init_thread_id = GetCurrentThreadId();
#endif

#if defined(__ANDROID__)
    const bool prefer_opensles = ShouldPreferOpenSLESOnAndroid();
    const char* first_backend = prefer_opensles ? "opensles" : "aaudio";
    const char* second_backend = prefer_opensles ? "aaudio" : "opensles";
    if (prefer_opensles) {
        LOG_INFO(Audio_Sink, "Lenovo/ZUI device detected: prioritizing OpenSL ES over AAudio to prevent Dolby MMAP silence");
    }
    if (cubeb_init(&ctx, "STORM SWITCH", first_backend) != CUBEB_OK) {
        if (cubeb_init(&ctx, "STORM SWITCH", second_backend) != CUBEB_OK) {
            if (cubeb_init(&ctx, "STORM SWITCH", nullptr) != CUBEB_OK) {
                LOG_CRITICAL(Audio_Sink, "cubeb_init failed");
                return;
            }
        }
    }
#else
    if (cubeb_init(&ctx, "STORM SWITCH", nullptr) != CUBEB_OK) {
        LOG_CRITICAL(Audio_Sink, "cubeb_init failed");
        return;
    }
#endif

    if (target_device_name != auto_device_name && !target_device_name.empty()) {
        cubeb_device_collection collection;
        if (cubeb_enumerate_devices(ctx, CUBEB_DEVICE_TYPE_OUTPUT, &collection) != CUBEB_OK) {
            LOG_WARNING(Audio_Sink, "Audio output device enumeration not supported");
        } else {
            const auto collection_end{collection.device + collection.count};
            const auto device{
                std::find_if(collection.device, collection_end, [&](const cubeb_device_info& info) {
                    return info.friendly_name != nullptr &&
                           target_device_name == std::string(info.friendly_name);
                })};
            if (device != collection_end) {
                output_device = device->devid;
            }
            cubeb_device_collection_destroy(ctx, &collection);
        }
    }

    cubeb_get_max_channel_count(ctx, &device_channels);
    device_channels = device_channels >= 6U ? 6U : 2U;
}

CubebSink::~CubebSink() {
    if (!ctx) {
        return;
    }

    for (auto& sink_stream : sink_streams) {
        sink_stream.reset();
    }

    cubeb_destroy(ctx);

#ifdef _WIN32
    if (SUCCEEDED(com_init_result) && GetCurrentThreadId() == com_init_thread_id) {
        CoUninitialize();
    }
#endif
}

SinkStream* CubebSink::AcquireSinkStream(Core::System& system, u32 system_channels_,
                                         const std::string& name, StreamType type) {
    std::scoped_lock lk{sink_mutex};
    system_channels = system_channels_;
    SinkStreamPtr& stream = sink_streams.emplace_back(std::make_unique<CubebSinkStream>(
        ctx, device_channels, system_channels, output_device, input_device, name, type, system,
        &adaptive_latency_frames));

    return stream.get();
}

void CubebSink::CloseStream(SinkStream* stream) {
    SinkStreamPtr removed;
    {
        std::scoped_lock lk{sink_mutex};
        for (size_t i = 0; i < sink_streams.size(); i++) {
            if (sink_streams[i].get() == stream) {
                removed = std::move(sink_streams[i]);
                sink_streams.erase(sink_streams.begin() + i);
                break;
            }
        }
    }
    removed.reset();
}

void CubebSink::CloseStreams() {
    std::vector<SinkStreamPtr> to_close;
    {
        std::scoped_lock lk{sink_mutex};
        to_close.swap(sink_streams);
    }
    to_close.clear();
}

void CubebSink::ClearStreams() {
    std::scoped_lock lk{sink_mutex};
    for (auto& stream : sink_streams) {
        if (stream) {
            stream->ClearQueue();
        }
    }
}

f32 CubebSink::GetDeviceVolume() const {
    std::scoped_lock lk{sink_mutex};
    if (sink_streams.empty()) {
        return 1.0f;
    }

    return sink_streams[0]->GetDeviceVolume();
}

void CubebSink::SetDeviceVolume(f32 volume) {
    std::scoped_lock lk{sink_mutex};
    for (auto& stream : sink_streams) {
        if (stream) {
            stream->SetDeviceVolume(volume);
        }
    }
}

void CubebSink::SetSystemVolume(f32 volume) {
    std::scoped_lock lk{sink_mutex};
    for (auto& stream : sink_streams) {
        if (stream) {
            stream->SetSystemVolume(volume);
        }
    }
}

std::vector<std::string> ListCubebSinkDevices(bool capture) {
    std::vector<std::string> device_list;
    cubeb* ctx;

#ifdef _WIN32
    auto com_init_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SCOPE_EXIT {
        if (SUCCEEDED(com_init_result)) {
            CoUninitialize();
        }
    };
#endif
#if defined(__ANDROID__)
    if (cubeb_init(&ctx, "STORM SWITCH Device Enumerator", "opensles") != CUBEB_OK) {
        if (cubeb_init(&ctx, "STORM SWITCH Device Enumerator", "aaudio") != CUBEB_OK) {
            if (cubeb_init(&ctx, "STORM SWITCH Device Enumerator", nullptr) != CUBEB_OK) {
                LOG_CRITICAL(Audio_Sink, "cubeb_init failed");
                return {};
            }
        }
    }
#else
    if (cubeb_init(&ctx, "STORM SWITCH Device Enumerator", nullptr) != CUBEB_OK) {
        LOG_CRITICAL(Audio_Sink, "cubeb_init failed");
        return {};
    }
#endif

    auto type{capture ? CUBEB_DEVICE_TYPE_INPUT : CUBEB_DEVICE_TYPE_OUTPUT};
    cubeb_device_collection collection;
    if (cubeb_enumerate_devices(ctx, type, &collection) != CUBEB_OK) {
        LOG_WARNING(Audio_Sink, "Audio output device enumeration not supported");
    } else {
        for (std::size_t i = 0; i < collection.count; i++) {
            const cubeb_device_info& device = collection.device[i];
            if (device.friendly_name && device.friendly_name[0] != '\0' &&
                device.state == CUBEB_DEVICE_STATE_ENABLED) {
                device_list.emplace_back(device.friendly_name);
            }
        }
        cubeb_device_collection_destroy(ctx, &collection);
    }

    cubeb_destroy(ctx);
    return device_list;
}

/* REVERSION TO 3833 - function GetCubebLatency REINTRODUCED FROM 3833 - DIABLO 3 FIX */
u32 GetCubebLatency() {
    cubeb* ctx;

#ifdef _WIN32
    auto com_init_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SCOPE_EXIT {
        if (SUCCEEDED(com_init_result)) {
            CoUninitialize();
        }
    };
#endif

    // Init cubeb
#if defined(__ANDROID__)
    const bool prefer_opensles = ShouldPreferOpenSLESOnAndroid();
    const char* first_backend = prefer_opensles ? "opensles" : "aaudio";
    const char* second_backend = prefer_opensles ? "aaudio" : "opensles";
    if (cubeb_init(&ctx, "STORM SWITCH Latency Getter", first_backend) != CUBEB_OK) {
        if (cubeb_init(&ctx, "STORM SWITCH Latency Getter", second_backend) != CUBEB_OK) {
            if (cubeb_init(&ctx, "STORM SWITCH Latency Getter", nullptr) != CUBEB_OK) {
                LOG_CRITICAL(Audio_Sink, "cubeb_init failed");
                return 10000u;
            }
        }
    }
#else
    if (cubeb_init(&ctx, "yuzu Latency Getter", nullptr) != CUBEB_OK) {
        LOG_CRITICAL(Audio_Sink, "cubeb_init failed");
        // Return a large latency so we choose SDL instead.
        return 10000u;
    }
#endif

    // Get min latency
    cubeb_stream_params params{};
    params.rate = TargetSampleRate;
    params.channels = 2;
    params.format = CUBEB_SAMPLE_S16LE;
    params.prefs = CUBEB_STREAM_PREF_NONE;
    params.layout = CUBEB_LAYOUT_STEREO;

    u32 latency{0};
    const auto latency_error = cubeb_get_min_latency(ctx, &params, &latency);
    if (latency_error != CUBEB_OK) {
        LOG_CRITICAL(Audio_Sink, "Error getting minimum latency, error: {}", latency_error);
        latency = TargetSampleCount * 2;
    }
    latency = (std::max)(latency, TargetSampleCount * 2);
    latency = Common::AlignUp(latency, TargetSampleCount);
    cubeb_destroy(ctx);
    return latency;
}

// REVERTED back to 3833 - Below namespace section and function IsCubebSuitable() removed, reverting to GetCubebLatency() above. - DIABLO 3 FIX
/*
namespace {
static long TmpDataCallback(cubeb_stream*, void*, const void*, void*, long) {
    return TargetSampleCount;
}
static void TmpStateCallback(cubeb_stream*, void*, cubeb_state) {}
} // namespace

bool IsCubebSuitable() {
#if !defined(HAVE_CUBEB)
    return false;
#else
    cubeb* ctx{nullptr};

#ifdef _WIN32
    auto com_init_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif

    // Init cubeb
    if (cubeb_init(&ctx, "Eden Latency Getter", nullptr) != CUBEB_OK) {
        LOG_ERROR(Audio_Sink, "Cubeb failed to init, it is not suitable.");
        return false;
    }

    SCOPE_EXIT {
        cubeb_destroy(ctx);
    };

#ifdef _WIN32
    if (SUCCEEDED(com_init_result)) {
        CoUninitialize();
    }
#endif

    // Get min latency
    cubeb_stream_params params{};
    params.rate = TargetSampleRate;
    params.channels = 2;
    params.format = CUBEB_SAMPLE_S16LE;
    params.prefs = CUBEB_STREAM_PREF_NONE;
    params.layout = CUBEB_LAYOUT_STEREO;

    u32 latency{0};
    const auto latency_error = cubeb_get_min_latency(ctx, &params, &latency);
    if (latency_error != CUBEB_OK) {
        LOG_ERROR(Audio_Sink, "Cubeb could not get min latency, it is not suitable.");
        return false;
    }
    latency = (std::max)(latency, TargetSampleCount * 2);

    // Test opening a device with standard parameters
    cubeb_devid output_device{0};
    cubeb_devid input_device{0};
    std::string name{"Eden test"};
    cubeb_stream* stream{nullptr};

    if (cubeb_stream_init(ctx, &stream, name.c_str(), input_device, nullptr, output_device, &params,
                          latency, &TmpDataCallback, &TmpStateCallback, nullptr) != CUBEB_OK) {
        LOG_CRITICAL(Audio_Sink, "Cubeb could not open a device, it is not suitable.");
        return false;
    }

    cubeb_stream_stop(stream);
    cubeb_stream_destroy(stream);
    return true;
#endif
}
*/

} // namespace AudioCore::Sink
