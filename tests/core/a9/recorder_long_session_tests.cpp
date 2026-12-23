#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

#include <QFile>
#include <QTemporaryDir>

#include "recorder_internal.hpp"

namespace swooframe::core::recorder {
namespace {

using namespace std::chrono_literals;

QByteArray readAll(const std::filesystem::path& path) {
    QFile file(qtPath(path));
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

ImageBuffer tinyPatternFrame(int width, int height, int phase) {
    ImageBuffer frame(width, height);
    const uint8_t r = static_cast<uint8_t>((phase * 17) & 0xff);
    const uint8_t g = static_cast<uint8_t>((phase * 31 + 40) & 0xff);
    const uint8_t b = static_cast<uint8_t>((phase * 7 + 120) & 0xff);
    frame.fillRgba(r, g, b, 255);
    return frame;
}

TEST(RecorderTest, DeferredMp4StreamsPastOld3600FrameLimitAndInstantExports) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());

    std::atomic<Tick> fakeClock{0};
    std::atomic<int> captured{0};
    const int fps = 60;
    const Tick frameStep = ticksPerSecond / fps + 1;
    const ImageBuffer baseA = tinyPatternFrame(64, 64, 1);
    const ImageBuffer baseB = tinyPatternFrame(64, 64, 5);

    auto recorder = makeRecorder(
        [&](const PixelRect&) {
            const int n = captured.fetch_add(1, std::memory_order_relaxed);
            fakeClock.fetch_add(frameStep, std::memory_order_relaxed);
            return (n & 1) ? baseA : baseB;
        },
        {},
        [&]() { return fakeClock.load(std::memory_order_relaxed); },
        [](const QString&) { return 8LL * 1024 * 1024 * 1024; });

    RecordConfig config;
    config.region = {0, 0, 64, 64};
    config.format = RecordingFormat::Mp4H264;
    config.fps = fps;
    config.showKeyBubbles = false;
    config.showMouseRipples = false;
    config.deferExport = true;
    ASSERT_TRUE(recorder->start(config)) << recorder->stats().errorMessage;

    const auto deadline = std::chrono::steady_clock::now() + 20s;
    while (recorder->stats().encodedFrames < 3700 &&
           recorder->stats().state == RecorderState::Recording &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }

    const auto mid = recorder->stats();
    ASSERT_GE(mid.encodedFrames, 3700) << "error=" << mid.errorMessage;
    EXPECT_EQ(mid.state, RecorderState::Recording);

    const auto stopped = recorder->stop();
    ASSERT_EQ(stopped.state, RecorderState::Idle) << stopped.errorMessage;
    EXPECT_TRUE(stopped.errorMessage.empty()) << stopped.errorMessage;
    EXPECT_GE(stopped.encodedFrames, 3700);
    EXPECT_GT(stopped.outputBytes, 0u);

    const auto outPath = std::filesystem::path(temp.filePath(QStringLiteral("long_clip.mp4")).toStdWString());
    const auto exported = recorder->exportRecording({outPath, RecordingFormat::Mp4H264, true});
    ASSERT_TRUE(exported.errorMessage.empty()) << exported.errorMessage;
    EXPECT_EQ(exported.outputPath, outPath);
    EXPECT_EQ(exported.outputBytes, std::filesystem::file_size(outPath));
    EXPECT_EQ(readAll(outPath).mid(4, 4), QByteArray("ftyp"));
}

TEST(RecorderTest, LowDiskSpaceGracefullyStopsAndPreservesPlayableMp4) {
    const QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());

    std::atomic<Tick> fakeClock{0};
    std::atomic<int> captured{0};
    const int fps = 30;
    const Tick frameStep = ticksPerSecond / fps + 1;
    const ImageBuffer frame = tinyPatternFrame(96, 64, 3);

    auto recorder = makeRecorder(
        [&](const PixelRect&) {
            captured.fetch_add(1, std::memory_order_relaxed);
            fakeClock.fetch_add(frameStep, std::memory_order_relaxed);
            return frame;
        },
        {},
        [&]() { return fakeClock.load(std::memory_order_relaxed); },
        [&](const QString&) {
            return captured.load(std::memory_order_relaxed) >= 90
                ? (64LL * 1024 * 1024)
                : (4LL * 1024 * 1024 * 1024);
        });

    RecordConfig config;
    config.region = {0, 0, 96, 64};
    config.format = RecordingFormat::Mp4H264;
    config.fps = fps;
    config.showKeyBubbles = false;
    config.showMouseRipples = false;
    config.deferExport = true;
    ASSERT_TRUE(recorder->start(config)) << recorder->stats().errorMessage;

    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (recorder->stats().state == RecorderState::Recording &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }

    const auto stopped = recorder->stop();
    ASSERT_EQ(stopped.state, RecorderState::Idle);
    EXPECT_GE(stopped.encodedFrames, 90);
    EXPECT_NE(stopped.errorMessage.find("磁盘剩余空间不足"), std::string::npos) << stopped.errorMessage;

    const auto outPath = std::filesystem::path(temp.filePath(QStringLiteral("low_disk_saved.mp4")).toStdWString());
    const auto exported = recorder->exportRecording({outPath, RecordingFormat::Mp4H264, true});
    ASSERT_TRUE(exported.errorMessage.empty()) << exported.errorMessage;
    EXPECT_GT(exported.outputBytes, 100u);
    EXPECT_EQ(readAll(outPath).mid(4, 4), QByteArray("ftyp"));
}

}  // namespace
}  // namespace swooframe::core::recorder
