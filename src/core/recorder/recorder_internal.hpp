#pragma once

#include <cmath>
#include <functional>
#include <memory>
#include <span>

#include <QString>

#include "swooframe/contracts/i_screen_recorder.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::core::recorder {

using namespace contracts;
using Tick = int64_t;
constexpr Tick ticksPerSecond = 10'000'000;
constexpr int audioRate = 48'000;
constexpr int audioChannels = 2;

inline Tick audioTicks(int64_t frames) {
    return frames * ticksPerSecond / audioRate;
}

inline int64_t audioFrames(Tick ticks) {
    return std::llround(static_cast<double>(ticks) * audioRate / ticksPerSecond);
}

QString qtPath(const std::filesystem::path& path);
void validateRecordingConfig(RecordConfig& config);
std::filesystem::path validatedRecordingPath(const std::filesystem::path& requested);
Tick clockTicks();

class Encoder {
public:
    virtual ~Encoder() = default;
    virtual void video(const ImageBuffer& frame, Tick start, Tick duration) = 0;
    virtual void audio(std::span<const int16_t>, int64_t) {}
    virtual void finish(std::stop_token stop = {}, const IScreenRecorder::ProgressCallback& progress = {}) = 0;
    virtual uint64_t bytes() const = 0;
};

std::unique_ptr<Encoder> mp4Encoder(const RecordConfig& config, bool withAudio);
std::unique_ptr<Encoder> animatedEncoder(const RecordConfig& config);
void replayMp4ToEncoder(const QString& mp4Path, const PixelRect& region, int fps, Encoder& encoder,
                        std::stop_token stop, const IScreenRecorder::ProgressCallback& progress, int finishShare);

class RecordingSpool;
std::shared_ptr<RecordingSpool> createRecordingSpool(const RecordConfig& config, bool withAudio);
Encoder& spoolEncoder(RecordingSpool& spool);
QString spoolStoragePath(const RecordingSpool& spool);
bool spoolUsesLiveMp4(const RecordingSpool& spool);
RecordExportResult exportSpool(const RecordingSpool& spool, const RecordExportRequest& request,
                               std::stop_token stop, const IScreenRecorder::ProgressCallback& progress);

struct OverlaySettings {
    bool simplifyMouse = false;
    int maxContinuedChars = 15;
};

constexpr int64_t kMinFreeRecordingBytes = 256LL * 1024 * 1024;
using CaptureFrame = std::function<ImageBuffer(const PixelRect&)>;
using ClockFn = std::function<Tick()>;
using FreeBytesFn = std::function<int64_t(const QString&)>;
OverlaySettings recordingOverlaySettings(const std::shared_ptr<const ISettingsStore>& settings);
std::unique_ptr<IScreenRecorder> makeRecorder(
    CaptureFrame capture, std::shared_ptr<const ISettingsStore> settings = {},
    ClockFn clock = {}, FreeBytesFn freeBytes = {});

}  // namespace swooframe::core::recorder
