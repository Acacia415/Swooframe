#include "ui/foundation/builtin_key_router.hpp"
#include "ui/workflows/recorder_hud_window.hpp"

#include <algorithm>

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QThread>

#include "swooframe/fakes/fake_screen_recorder.hpp"
#include "ui/foundation/capture_window_geometry.hpp"
#include "ui/foundation/native_save_dialog.hpp"

namespace swooframe::ui {

namespace {

using contracts::RecorderState;

constexpr int kHideToolbarInCapture = 2;

}  // namespace

RecorderHudWindow::RecorderHudWindow(
    const contracts::PixelRect& captureRegion, const contracts::SettingsData& settings,
    contracts::IScreenRecorder* recorder, contracts::ISettingsStore* settingsStore, QWidget* parent)
    : WorkflowPanel(parent),
      region_(captureRegion), settings_(settings),
      fallbackRecorder_(recorder ? nullptr : std::make_unique<fakes::FakeScreenRecorder>()),
      recorder_(recorder ? recorder : fallbackRecorder_.get()), settingsStore_(settingsStore),
      savePathPicker_(pickNativeRecordingPath), logicalRegion_(captureLogicalRect(region_, nullptr)) {
    setObjectName(QStringLiteral("recorderHudWindow"));
    setWindowTitle(QStringLiteral("Swooframe 区域录屏"));
    setFocusPolicy(Qt::StrongFocus);
    exportPool_.setMaxThreadCount(1);
    regionOverlay_ = std::make_unique<RecorderRegionOverlay>(logicalRegion_);
    regionOverlay_->setIdleColor(QColor(QString::fromStdString(settings_.theme_color)));
    cameraOverlay_ = new RecorderCameraOverlay(this);
    buildLayout();
    initializeToolbar(settings_);
    cameraTimer_.setInterval(33);
    connect(&cameraTimer_, &QTimer::timeout, this, &RecorderHudWindow::pollCamera);

    countdownTimer_.setInterval(80);
    connect(&countdownTimer_, &QTimer::timeout, this, &RecorderHudWindow::refreshCountdown);
}

RecorderHudWindow::~RecorderHudWindow() {
    exportStop_.request_stop();
    if (!closed_) {
        recorder_->setCameraPreviewEnabled(false);
        recorder_->discard();
    }
    exportPool_.waitForDone();
}

contracts::RecordConfig RecorderHudWindow::buildRecordConfig() const {
    contracts::RecordConfig cfg;
    cfg.region = region_;
    const auto format = formatCombo_->currentData().toString();
    cfg.format = format == QStringLiteral("gif") ? contracts::RecordingFormat::Gif
        : format == QStringLiteral("webp") ? contracts::RecordingFormat::Webp : contracts::RecordingFormat::Mp4H264;
    cfg.fps = fpsCombo_->currentData().toInt();
    cfg.captureSystemAudio = sysAudioBtn_->isChecked();
    cfg.captureMicrophone = micBtn_->isChecked();
    cfg.systemAudioDevice = systemDevice_;
    cfg.microphoneDevice = microphoneDevice_;
    const auto visuals = currentVisuals();
    cfg.enableCameraPip = visuals.cameraEnabled;
    cfg.mirrorCamera = visuals.mirrorCamera;
    cfg.cameraPipBounds = visuals.cameraBounds;
    cfg.cameraBorder = visuals.cameraBorder;
    cfg.showKeyBubbles = visuals.showKeyBubbles;
    cfg.showMouseRipples = visuals.showMouseRipples;
    cfg.smoothMouseTrack = settings_.record_smooth_mouse_track;
    cfg.maxKeyHistory = settings_.record_keyboard_max_history;
    cfg.keyKeepSeconds = settings_.record_keyboard_keep_time;
    cfg.deferExport = true;
    return cfg;
}

bool RecorderHudWindow::beginCountdown(int seconds) {
    if (closed_ || chooserOpen_ || (state_ != RecorderState::Idle && state_ != RecorderState::Error)) return false;
    if (!isVisible()) showSession();
    if (seconds <= 0) return startRecordingNow();
    countdownDeadline_.setRemainingTime(qint64(seconds) * 1000, Qt::PreciseTimer);
    countdownRemaining_ = seconds;
    regionOverlay_->setCountdown(seconds);
    countdownTimer_.start();
    applyStateVisuals(RecorderState::Countdown);
    return true;
}

void RecorderHudWindow::refreshCountdown() {
    if (state_ != RecorderState::Countdown) return;
    const auto seconds = static_cast<int>((countdownDeadline_.remainingTime() + 999) / 1000);
    if (seconds == 0) {
        startRecordingNow();
    } else if (seconds != countdownRemaining_) {
        countdownRemaining_ = seconds;
        regionOverlay_->setCountdown(seconds);
    }
}

void RecorderHudWindow::cancelCountdown() {
    countdownTimer_.stop();
    countdownRemaining_ = 0;
    regionOverlay_->setCountdown(0);
    applyStateVisuals(RecorderState::Idle);
}

void RecorderHudWindow::rerecord() {
    ++recordingGeneration_;
    recorder_->discard();
    hasRecording_ = false;
    saveCompleted_ = false;
    updateStats({});
    beginCountdown(countdownSeconds_);
}

bool RecorderHudWindow::startRecordingNow() {
    if (closed_ || chooserOpen_ || (state_ != RecorderState::Idle && state_ != RecorderState::Countdown &&
                                   state_ != RecorderState::Error)) return false;
    countdownTimer_.stop();
    countdownRemaining_ = 0;
    regionOverlay_->setCountdown(0);
    hasRecording_ = false;
    saveCompleted_ = false;
    reportedAudioWarnings_ = 0;
    updateStats({});
    const auto config = buildRecordConfig();
    const bool excludeToolbar = isVisible() && settings_.record_toolbar_display_mode == kHideToolbarInCapture &&
                                geometry().intersects(logicalRegion_);
    if (excludeToolbar) setCaptureExcluded(this);
    const auto generation = ++recordingGeneration_;
    const auto observer = [this, generation](const contracts::RecordStats& stats) {
        auto apply = [this, generation, stats] {
            if (closed_ || generation != recordingGeneration_ || state_ == RecorderState::Encoding) return;
            updateStats(stats);
            if ((state_ == RecorderState::Recording || state_ == RecorderState::Paused) &&
                (stats.state == RecorderState::Idle || stats.state == RecorderState::Error)) {
                stopAndFinalize();
            }
        };
        if (QThread::currentThread() == thread() && stats.state != RecorderState::Idle &&
            stats.state != RecorderState::Error) apply();
        else QMetaObject::invokeMethod(this, std::move(apply), Qt::QueuedConnection);
    };
    if (!recorder_->start(config, observer)) {
        if (excludeToolbar) setCaptureExcluded(this, false);
        lastStats_ = recorder_->stats();
        applyStateVisuals(RecorderState::Error);
        emit recordingFailed(lastStats_.errorMessage.empty() ? QStringLiteral("启动录屏引擎失败")
                                                              : QString::fromStdString(lastStats_.errorMessage));
        return false;
    }
    applyStateVisuals(RecorderState::Recording);
    updateStats(recorder_->stats());
    return true;
}

bool RecorderHudWindow::togglePauseResume() {
    if (state_ == RecorderState::Recording && recorder_->pause()) applyStateVisuals(RecorderState::Paused);
    else if (state_ == RecorderState::Paused && recorder_->resume()) applyStateVisuals(RecorderState::Recording);
    else return false;
    updateStats(recorder_->stats());
    return true;
}

bool RecorderHudWindow::stopAndFinalize() {
    if (state_ != RecorderState::Recording && state_ != RecorderState::Paused) return false;
    const auto stopped = recorder_->stop();
    if (isVisible()) setCaptureExcluded(this, false);
    hasRecording_ = stopped.state != RecorderState::Error && stopped.encodedFrames > 0;
    applyStateVisuals(hasRecording_ ? RecorderState::Idle : RecorderState::Error);
    updateStats(stopped);
    if (!hasRecording_) {
        const auto error = stopped.errorMessage.empty() ? QStringLiteral("尚无已录制的视频帧")
                                                        : QString::fromStdString(stopped.errorMessage);
        emit recordingFailed(error);
        return false;
    }
    if (!stopped.errorMessage.empty()) {
        emit recordingWarning(QString::fromStdString(stopped.errorMessage));
    }
    if (!explicitOutputPath_.isEmpty()) return beginExport(explicitOutputPath_, false);
    if (settings_.save_quick_recording_enabled) return beginExport(resolvedOutputFilePath(), true);
    exportManual();
    return true;
}

void RecorderHudWindow::cancelRecording() { close(); }

void RecorderHudWindow::closeEvent(QCloseEvent* event) {
    if (!closed_) {
        closed_ = true;
        exportStop_.request_stop();
        countdownTimer_.stop();
        setCameraPreview(false);
        regionOverlay_->hide();
        recorder_->discard();
        if (!endedByExport_) emit cancelled();
    }
    QWidget::closeEvent(event);
}

void RecorderHudWindow::handleEscape() {
    if (closed_ || chooserOpen_) return;
    if (state_ == RecorderState::Countdown) cancelCountdown();
    else if (state_ == RecorderState::Encoding) cancelExport();
    else cancelRecording();
}

void RecorderHudWindow::keyPressEvent(QKeyEvent* event) {
    if (matchBuiltinKey(*event, contracts::ShortcutRecorder, settingsStore_, settings_.shortcuts_mix_keypad)
        == "capture.record_pause") {
        if (!event->isAutoRepeat()) togglePauseResume();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        if (!event->isAutoRepeat()) handleEscape();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void RecorderHudWindow::showSession(const QRect& logicalRegion) {
    if (closed_) return;
    if (logicalRegion.isValid()) {
        logicalRegion_ = logicalRegion;
        regionOverlay_->setTargetLogicalRect(logicalRegion);
        updateRecordingVisuals();
    }
    positionControls();
    setCaptureExcluded(regionOverlay_.get());
    regionOverlay_->show();
    show();
    raise();
    activateWindow();
    setFocus(Qt::ActiveWindowFocusReason);
}

}  // namespace swooframe::ui
