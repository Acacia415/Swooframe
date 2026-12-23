#include "recorder_internal.hpp"
#include "mf_support.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <QScopeGuard>

namespace swooframe::core::recorder {
namespace {

void copyBgrxToRgba(const BYTE* top, LONG stride, int srcWidth, int srcHeight, ImageBuffer& dst) {
    const int width = std::min(srcWidth, dst.width());
    const int height = std::min(srcHeight, dst.height());
    for (int y = 0; y < height; ++y) {
        const BYTE* srcRow = top + static_cast<std::ptrdiff_t>(y) * stride;
        uint8_t* dstRow = dst.rowPtr(y);
        for (int x = 0; x < width; ++x) {
            const BYTE* px = srcRow + std::size_t(x) * 4;
            uint8_t* out = dstRow + std::size_t(x) * 4;
            out[0] = px[2];
            out[1] = px[1];
            out[2] = px[0];
            out[3] = 255;
        }
    }
}

bool decodeVideoSample(IMFSample& sample, int srcWidth, int srcHeight, LONG defaultStride, ImageBuffer& dst) {
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample.ConvertToContiguousBuffer(buffer.GetAddressOf())) || !buffer) return false;

    ComPtr<IMF2DBuffer> buffer2d;
    if (SUCCEEDED(buffer.As(&buffer2d)) && buffer2d) {
        BYTE* scan0 = nullptr;
        LONG pitch = 0;
        if (SUCCEEDED(buffer2d->Lock2D(&scan0, &pitch))) {
            const auto unlock = qScopeGuard([&] { buffer2d->Unlock2D(); });
            const BYTE* top = pitch < 0 ? scan0 + static_cast<std::ptrdiff_t>(srcHeight - 1) * (-pitch) : scan0;
            copyBgrxToRgba(top, pitch, srcWidth, srcHeight, dst);
            return true;
        }
    }

    MediaBufferLock bytes(*buffer.Get());
    const auto absStride = std::abs(defaultStride);
    if (absStride < srcWidth * 4 || std::size_t(absStride) * srcHeight > bytes.size) return false;
    const BYTE* top = defaultStride < 0
        ? bytes.data + static_cast<std::ptrdiff_t>(srcHeight - 1) * absStride
        : bytes.data;
    copyBgrxToRgba(top, defaultStride, srcWidth, srcHeight, dst);
    return true;
}

void readVideoTypeMetrics(IMFSourceReader& reader, int& width, int& height, LONG& stride) {
    ComPtr<IMFMediaType> current;
    requireHr(reader.GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, current.GetAddressOf()),
              "Could not query decoded video type");
    UINT32 w = 0, h = 0;
    requireHr(MFGetAttributeSize(current.Get(), MF_MT_FRAME_SIZE, &w, &h), "Could not read decoded video size");
    width = static_cast<int>(w);
    height = static_cast<int>(h);
    UINT32 rawStride = 0;
    if (SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride))) {
        stride = static_cast<LONG>(rawStride);
    } else if (FAILED(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, w, &stride))) {
        stride = static_cast<LONG>(w * 4);
    }
}

Tick queryDuration(IMFSourceReader& reader) {
    PROPVARIANT value{};
    PropVariantInit(&value);
    const auto clear = qScopeGuard([&] { PropVariantClear(&value); });
    if (SUCCEEDED(reader.GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &value))) {
        if (value.vt == VT_UI8) return static_cast<Tick>(value.uhVal.QuadPart);
        if (value.vt == VT_I8) return static_cast<Tick>(value.hVal.QuadPart);
    }
    return 0;
}

}  // namespace

void replayMp4ToEncoder(const QString& mp4Path, const PixelRect& region, int fps, Encoder& encoder,
                        std::stop_token stop, const IScreenRecorder::ProgressCallback& progress, int finishShare) {
    ComPtr<IMFAttributes> attrs;
    requireHr(MFCreateAttributes(attrs.GetAddressOf(), 1), "Could not allocate MP4 reader attributes");
    requireHr(attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE),
              "Could not enable MP4 video conversion");

    ComPtr<IMFSourceReader> reader;
    requireHr(MFCreateSourceReaderFromURL(mp4Path.toStdWString().c_str(), attrs.Get(), reader.GetAddressOf()),
              "Could not open staged MP4 recording");
    requireHr(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE), "Could not reset MP4 streams");
    requireHr(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE), "Could not select MP4 video");

    ComPtr<IMFMediaType> rgbType;
    requireHr(MFCreateMediaType(rgbType.GetAddressOf()), "Could not create RGB32 reader type");
    requireHr(rgbType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Could not set reader major type");
    requireHr(rgbType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32), "Could not set RGB32 reader subtype");
    requireHr(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, rgbType.Get()),
              "Could not configure RGB32 MP4 decoding");

    int srcWidth = region.width, srcHeight = region.height;
    LONG stride = srcWidth * 4;
    readVideoTypeMetrics(*reader.Get(), srcWidth, srcHeight, stride);
    const Tick totalDuration = queryDuration(*reader.Get());
    const Tick fallbackDuration = std::max<Tick>(1, ticksPerSecond / std::max(1, fps));
    const int replayCap = std::max(1, 100 - finishShare - 1);

    ImageBuffer frame(region.width, region.height);
    int lastPercent = -1;
    int64_t decodedFrames = 0;

    while (!stop.stop_requested()) {
        DWORD flags = 0;
        LONGLONG timestamp = 0;
        ComPtr<IMFSample> sample;
        requireHr(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &timestamp,
                                     sample.GetAddressOf()), "Could not read staged MP4 frame");
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            readVideoTypeMetrics(*reader.Get(), srcWidth, srcHeight, stride);
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!sample) continue;
        if (!decodeVideoSample(*sample.Get(), srcWidth, srcHeight, stride, frame)) {
            throw std::runtime_error("Could not decode staged MP4 video frame");
        }
        LONGLONG duration = 0;
        if (FAILED(sample->GetSampleDuration(&duration)) || duration <= 0) duration = fallbackDuration;
        const Tick startTick = std::max<Tick>(0, timestamp);
        encoder.video(frame, startTick, std::max<Tick>(1, duration));
        ++decodedFrames;

        if (progress && totalDuration > 0) {
            const int percent = std::clamp(static_cast<int>((startTick + duration) * replayCap / totalDuration), 0, replayCap);
            if (percent > lastPercent) {
                progress(percent);
                lastPercent = percent;
            }
        }
    }

    if (!stop.stop_requested() && decodedFrames == 0) {
        throw std::runtime_error("No video frames could be decoded from staged MP4 recording");
    }
}

}  // namespace swooframe::core::recorder
