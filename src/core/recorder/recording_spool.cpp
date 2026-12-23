#include "recorder_internal.hpp"
#include "mf_support.hpp"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace swooframe::core::recorder {

namespace {

enum class Packet : quint8 { Video, RepeatedVideo, Audio };

void writePacket(QFile& file, Packet type, int64_t start, Tick duration, const QByteArray& bytes) {
    QDataStream stream(&file);
    stream << static_cast<quint8>(type) << qint64(start) << qint64(duration) << quint32(bytes.size());
    if (stream.status() != QDataStream::Ok || file.write(bytes) != bytes.size())
        throw std::runtime_error("Could not store a recording frame");
}

QString publishRecording(const QString& staged, const QString& requested, bool replace, std::stop_token stop) {
    const QFileInfo info(requested);
    const QDir folder = info.absoluteDir();
    for (int number = 0; number <= 99999 && !stop.stop_requested(); ++number) {
        const QString path = number == 0 ? requested : folder.filePath(
            QStringLiteral("%1_%2.%3").arg(info.completeBaseName()).arg(number).arg(info.suffix()));
        const auto flags = replace ? MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING : MOVEFILE_WRITE_THROUGH;
        if (MoveFileExW(staged.toStdWString().c_str(), path.toStdWString().c_str(), flags)) return path;
        const auto error = GetLastError();
        if (replace || (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS))
            requireHr(HRESULT_FROM_WIN32(error), "Could not publish recording output");
    }
    return {};
}

const wchar_t* formatSuffix(RecordingFormat format) {
    switch (format) {
    case RecordingFormat::Mp4H264: return L".mp4";
    case RecordingFormat::Gif: return L".gif";
    case RecordingFormat::Webp: return L".webp";
    }
    throw std::runtime_error("Unsupported recording format");
}

}  // namespace

class RecordingSpool final : public Encoder {
public:
    RecordingSpool(const RecordConfig& config, bool withAudio)
        : config(config), withAudio(withAudio), liveMp4(config.format == RecordingFormat::Mp4H264),
          folder_(QDir::temp().filePath(QStringLiteral("swooframe-recording-XXXXXX"))) {
        if (!folder_.isValid()) throw std::runtime_error("Could not create temporary recording storage");
        if (liveMp4) {
            path = folder_.filePath(QStringLiteral("staged.mp4"));
            auto staged = config;
            staged.outputPath = std::filesystem::path(path.toStdWString());
            staged.deferExport = false;
            liveEncoder_ = mp4Encoder(staged, withAudio);
            return;
        }
        path = folder_.filePath(QStringLiteral("capture.frames"));
        file_.setFileName(path);
        if (!file_.open(QIODevice::WriteOnly)) throw std::runtime_error("Could not open temporary recording storage");
    }

    void video(const ImageBuffer& frame, Tick start, Tick duration) override {
        if (liveEncoder_) {
            liveEncoder_->video(frame, start, duration);
            return;
        }
        const int stride = config.region.width * 4;
        const int height = config.region.height;
        const qsizetype byteCount = qsizetype(stride) * height;
        QByteArrayView rgba(reinterpret_cast<const char*>(frame.data()), byteCount);
        QByteArray packed;
        if (stride != frame.stride()) {
            packed.resize(byteCount);
            for (int y = 0; y < height; ++y) std::memcpy(packed.data() + qsizetype(y) * stride, frame.rowPtr(y), stride);
            rgba = packed;
        }

        if (rgba == QByteArrayView(previous_)) {
            writePacket(file_, Packet::RepeatedVideo, start, duration, {});
        } else {
            const auto compressed = qCompress(reinterpret_cast<const uchar*>(rgba.data()), rgba.size(), 1);
            if (compressed.isEmpty()) throw std::runtime_error("Could not compress a recorded frame");
            writePacket(file_, Packet::Video, start, duration, compressed);
            previous_ = packed.isEmpty() ? QByteArray(rgba.data(), rgba.size()) : std::move(packed);
        }
        const auto ratio = config.format == RecordingFormat::Gif ? 28 : config.format == RecordingFormat::Webp ? 12 : 4;
        estimated_ += uint64_t(byteCount / 4) * ratio / 100;
    }

    void audio(std::span<const int16_t> samples, int64_t firstFrame) override {
        if (liveEncoder_) {
            liveEncoder_->audio(samples, firstFrame);
            return;
        }
        writePacket(file_, Packet::Audio, firstFrame, 0,
                    QByteArray::fromRawData(reinterpret_cast<const char*>(samples.data()), samples.size_bytes()));
    }

    void finish(std::stop_token stop, const IScreenRecorder::ProgressCallback& progress) override {
        if (liveEncoder_) {
            liveEncoder_->finish(stop, progress);
            finalBytes_ = liveEncoder_->bytes();
            liveEncoder_.reset();
            return;
        }
        if (stop.stop_requested()) return;
        if (!file_.flush()) throw std::runtime_error("Could not flush recorded frames");
        file_.close();
        previous_ = {};
    }

    uint64_t bytes() const override {
        if (liveMp4) return liveEncoder_ ? liveEncoder_->bytes() : finalBytes_;
        return estimated_;
    }

    const RecordConfig config;
    const bool withAudio;
    const bool liveMp4;
    QString path;

private:
    QTemporaryDir folder_;
    QFile file_;
    QByteArray previous_;
    std::unique_ptr<Encoder> liveEncoder_;
    uint64_t estimated_ = 0;
    uint64_t finalBytes_ = 0;
};

namespace {

void replaySpool(const RecordingSpool& spool, Encoder& encoder, std::stop_token stop,
                 const IScreenRecorder::ProgressCallback& progress, int finishShare, bool withAudio) {
    QFile file(spool.path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Could not reopen recorded frames");
    QDataStream reader(&file);
    ImageBuffer frame(spool.config.region.width, spool.config.region.height);
    bool loadedFrame = false;
    int lastPercent = -1;
    while (!file.atEnd() && !stop.stop_requested()) {
        quint8 kind = 0;
        qint64 position = 0, duration = 0;
        quint32 size = 0;
        reader >> kind >> position >> duration >> size;
        if (reader.status() != QDataStream::Ok || size > file.size() - file.pos())
            throw std::runtime_error("Could not read recorded frame timing");
        const auto data = file.read(size);
        if (data.size() != size) throw std::runtime_error("Could not read a recorded frame");
        if (kind == static_cast<quint8>(Packet::Audio)) {
            if (withAudio) {
                if (size % (audioChannels * sizeof(int16_t))) throw std::runtime_error("Invalid recorded audio");
                std::vector<int16_t> samples(size / sizeof(int16_t));
                std::memcpy(samples.data(), data.constData(), size);
                encoder.audio(samples, position);
            }
        } else {
            if (kind == static_cast<quint8>(Packet::Video)) {
                const auto rgba = qUncompress(data);
                if (static_cast<size_t>(rgba.size()) != frame.byteCount())
                    throw std::runtime_error("Could not decompress a recorded frame");
                std::memcpy(frame.data(), rgba.constData(), frame.byteCount());
                loadedFrame = true;
            } else if (kind != static_cast<quint8>(Packet::RepeatedVideo) || !loadedFrame || size) {
                throw std::runtime_error("Invalid recorded video frame");
            }
            encoder.video(frame, position, duration);
        }

        const int percent = static_cast<int>(file.pos() * (100 - finishShare - 1) / file.size());
        if (percent != lastPercent && progress) progress(percent);
        lastPercent = percent;
    }
}

uint64_t copyStagedFile(const QString& sourcePath, const QString& destPath, std::stop_token stop,
                        const IScreenRecorder::ProgressCallback& progress) {
    QFile src(sourcePath);
    if (!src.open(QIODevice::ReadOnly)) throw std::runtime_error("Could not reopen staged MP4 recording");
    QFile dst(destPath);
    if (!dst.open(QIODevice::WriteOnly)) throw std::runtime_error("Could not stage MP4 recording export");
    const qint64 total = src.size();
    QByteArray chunk(1024 * 1024, Qt::Uninitialized);
    qint64 copied = 0;
    int lastPercent = -1;
    while (!src.atEnd() && !stop.stop_requested()) {
        const qint64 read = src.read(chunk.data(), chunk.size());
        if (read < 0) throw std::runtime_error("Could not read staged MP4 recording");
        if (read == 0) break;
        if (dst.write(chunk.constData(), read) != read) throw std::runtime_error("Could not write MP4 recording output");
        copied += read;
        if (progress && total > 0) {
            const int percent = std::min(99, static_cast<int>(copied * 99 / total));
            if (percent > lastPercent) {
                progress(percent);
                lastPercent = percent;
            }
        }
    }
    if (stop.stop_requested()) return 0;
    if (!dst.flush()) throw std::runtime_error("Could not flush MP4 recording output");
    dst.close();
    return static_cast<uint64_t>(copied);
}

}  // namespace

std::shared_ptr<RecordingSpool> createRecordingSpool(const RecordConfig& config, bool withAudio) {
    return std::make_shared<RecordingSpool>(config, withAudio);
}

Encoder& spoolEncoder(RecordingSpool& spool) { return spool; }
QString spoolStoragePath(const RecordingSpool& spool) { return spool.path; }
bool spoolUsesLiveMp4(const RecordingSpool& spool) { return spool.liveMp4; }

RecordExportResult exportSpool(const RecordingSpool& spool, const RecordExportRequest& request,
                               std::stop_token stop, const IScreenRecorder::ProgressCallback& progress) {
    if (stop.stop_requested()) return {.cancelled = true};
    auto config = spool.config;
    config.format = request.format;
    const auto target = validatedRecordingPath(request.outputPath);
    const auto suffix = formatSuffix(config.format);
    if (QString::fromStdWString(target.extension().native()).compare(QString::fromWCharArray(suffix), Qt::CaseInsensitive))
        throw std::runtime_error("Recording suffix does not match the selected output format");

    std::filesystem::create_directories(target.parent_path());
    QTemporaryDir stage(qtPath(target.parent_path() / ".swooframe-export-XXXXXX"));
    if (!stage.isValid()) throw std::runtime_error("Could not stage recording output");
    config.outputPath = std::filesystem::path(stage.filePath(
        QStringLiteral("recording") + QString::fromWCharArray(suffix)).toStdWString());

    const bool mp4 = config.format == RecordingFormat::Mp4H264;
    uint64_t bytes = 0;
    if (spool.liveMp4 && mp4) {
        bytes = copyStagedFile(spool.path, qtPath(config.outputPath), stop, progress);
        if (stop.stop_requested()) return {.cancelled = true};
    } else {
        const bool withAudio = mp4 && spool.withAudio;
        std::optional<ComApartment> apartment;
        std::optional<MediaFoundation> media;
        if (mp4 || spool.liveMp4) {
            apartment.emplace();
            media.emplace();
        }
        auto encoder = mp4 ? mp4Encoder(config, withAudio) : animatedEncoder(config);
        const int finalShare = config.format == RecordingFormat::Gif ? 45 : 5;
        if (spool.liveMp4) {
            replayMp4ToEncoder(spool.path, spool.config.region, spool.config.fps, *encoder, stop, progress, finalShare);
        } else {
            replaySpool(spool, *encoder, stop, progress, finalShare, withAudio);
        }
        if (stop.stop_requested()) return {.cancelled = true};
        encoder->finish(stop, [&](int percent) {
            if (progress && !stop.stop_requested()) progress(99 - finalShare + percent * finalShare / 100);
        });
        if (stop.stop_requested()) return {.cancelled = true};
        bytes = encoder->bytes();
        encoder.reset();
    }
    const auto published = publishRecording(qtPath(config.outputPath), qtPath(target), request.replaceExisting, stop);
    if (published.isEmpty()) {
        if (stop.stop_requested()) return {.cancelled = true};
        throw std::runtime_error("Could not choose an available recording filename");
    }
    if (progress) progress(100);
    return {std::filesystem::path(published.toStdWString()), bytes, {}, false};
}

}  // namespace swooframe::core::recorder
