#include "ui/workflows/recorder_hud_window.hpp"

#include <algorithm>

#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>

namespace swooframe::ui {

using contracts::RecorderState;

void RecorderHudWindow::buildLayout() {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(2);
    timerLabel_ = new QLabel(QStringLiteral("00:00.0"), this);
    timerLabel_->setObjectName(QStringLiteral("PixRecordTimeLabel"));
    row->addWidget(timerLabel_);
    sizeLabel_ = new QLabel(QStringLiteral("0 B"), this);
    sizeLabel_->setToolTip(QStringLiteral("录制中显示当前体积（动图格式为估算值），保存后显示最终大小"));
    row->addWidget(sizeLabel_);

    fpsCombo_ = new HudCombo(this);
    fpsCombo_->setObjectName(QStringLiteral("PixRecordFpsCombo"));
    for (const int fps : {15, 24, 30, 60}) fpsCombo_->addItem(QStringLiteral("%1 FPS").arg(fps), fps);
    const int currentFps = fpsCombo_->findData(settings_.record_fps);
    fpsCombo_->setCurrentIndex(currentFps < 0 ? 1 : currentFps);
    row->addWidget(fpsCombo_);
    formatCombo_ = new HudCombo(this);
    formatCombo_->setObjectName(QStringLiteral("RecordModeCombo"));
    formatCombo_->addItem(QStringLiteral("MP4 视频"), QStringLiteral("mp4"));
    formatCombo_->addItem(QStringLiteral("GIF 动图"), QStringLiteral("gif"));
    formatCombo_->addItem(QStringLiteral("WebP 动图"), QStringLiteral("webp"));
    formatCombo_->setCurrentIndex(std::max(0, formatCombo_->findData(QString::fromStdString(settings_.record_format))));
    row->addWidget(formatCombo_);
    connect(formatCombo_, &QComboBox::currentIndexChanged, this, [this] { applyStateVisuals(state_); });

    const auto button = [this, row](const QString& glyph, const QString& label, const char* name) {
        auto* control = new HudButton(glyph, label, this);
        control->setObjectName(QString::fromLatin1(name));
        row->addWidget(control);
        return control;
    };
    startPauseBtn_ = button(QStringLiteral("record_start"), QStringLiteral("开始录制"), "PixRecordButton");
    pauseBtn_ = button(QStringLiteral("pause"), QStringLiteral("暂停"), "PixRecordPauseButton");
    keyMouseBtn_ = button(QStringLiteral("keyboard"), QStringLiteral("键鼠显示"), "KeyboardMouseCtrlButton");
    keyMouseBtn_->setCheckable(true);
    keyMouseBtn_->setChecked(settings_.record_show_key_mouse);
    sysAudioBtn_ = button(QStringLiteral("speaker"), QStringLiteral("系统声音"), "recordSystemAudio");
    micBtn_ = button(QStringLiteral("mic"), QStringLiteral("麦克风"), "recordMicrophone");
    camPipBtn_ = button(QStringLiteral("record"), QStringLiteral("摄像头"), "CameraCtrlButton");
    for (auto* toggle : {sysAudioBtn_, micBtn_, camPipBtn_}) toggle->setCheckable(true);
    cameraSizeCombo_ = new HudCombo(this);
    cameraSizeCombo_->setObjectName(QStringLiteral("recordCameraSize"));
    cameraSizeCombo_->addItem(QStringLiteral("小"), 96);
    cameraSizeCombo_->addItem(QStringLiteral("中"), 144);
    cameraSizeCombo_->addItem(QStringLiteral("大"), 200);
    cameraSizeCombo_->setCurrentIndex(1);
    row->addWidget(cameraSizeCombo_);
    connect(camPipBtn_, &QPushButton::toggled, this, &RecorderHudWindow::setCameraPreview);
    connect(keyMouseBtn_, &QPushButton::toggled, this, &RecorderHudWindow::updateRecordingVisuals);
    connect(cameraSizeCombo_, &QComboBox::currentIndexChanged, this, &RecorderHudWindow::updateRecordingVisuals);

    optionsBtn_ = new HudOptionsButton(this);
    auto* options = new QMenu(optionsBtn_);
    optionsBtn_->setMenu(options);
    auto* countdown = options->addMenu(QStringLiteral("开录倒计时"));
    auto* choices = new QActionGroup(countdown);
    choices->setExclusive(true);
    for (const int seconds : {0, 3, 5, 10}) {
        auto* action = countdown->addAction(seconds ? QStringLiteral("%1 秒").arg(seconds) : QStringLiteral("立即开始"));
        choices->addAction(action);
        action->setCheckable(true);
        action->setChecked(countdownSeconds_ == seconds);
        connect(action, &QAction::triggered, this, [this, seconds] { countdownSeconds_ = seconds; });
    }
    auto* mirror = options->addAction(QStringLiteral("水平镜像摄像头"));
    auto* borders = options->addMenu(QStringLiteral("摄像头边框"));
    auto* borderChoices = new QActionGroup(borders);
    using contracts::CameraBorder;
    for (const auto& [style, label] : {
            std::pair{CameraBorder::Accent, QStringLiteral("双色描边")},
            std::pair{CameraBorder::White, QStringLiteral("白色描边")},
            std::pair{CameraBorder::None, QStringLiteral("无边框")}}) {
        auto* action = borders->addAction(label);
        borderChoices->addAction(action);
        action->setCheckable(true);
        action->setChecked(style == cameraBorder_);
        connect(action, &QAction::triggered, this, [this, style] {
            cameraBorder_ = style;
            updateRecordingVisuals();
        });
    }
    mirror->setCheckable(true);
    mirror->setChecked(mirrorCamera_);
    connect(mirror, &QAction::toggled, this, [this](bool enabled) {
        mirrorCamera_ = enabled;
        updateRecordingVisuals();
    });
    systemAudioMenu_ = options->addMenu(QStringLiteral("系统声音设备"));
    systemAudioMenu_->setObjectName(QStringLiteral("recordSystemAudioDevices"));
    microphoneMenu_ = options->addMenu(QStringLiteral("麦克风设备"));
    microphoneMenu_->setObjectName(QStringLiteral("recordMicrophoneDevices"));
    connect(systemAudioMenu_, &QMenu::aboutToShow, this, [this] {
        populateAudioMenu(*systemAudioMenu_, contracts::RecordingAudioSource::System);
    });
    connect(microphoneMenu_, &QMenu::aboutToShow, this, [this] {
        populateAudioMenu(*microphoneMenu_, contracts::RecordingAudioSource::Microphone);
    });
    row->addWidget(optionsBtn_);

    rerecordBtn_ = button(QStringLiteral("refresh"), QStringLiteral("重录"), "ReRecordButton");
    stopSaveBtn_ = button(QStringLiteral("save"), QStringLiteral("保存录制"), "recordSave");
    encodeProgress_ = new QProgressBar(this);
    encodeProgress_->setObjectName(QStringLiteral("recordEncodeProgress"));
    encodeProgress_->setRange(0, 100);
    encodeProgress_->setMinimumWidth(155);
    row->addWidget(encodeProgress_);
    cancelEncodeBtn_ = button(QStringLiteral("stop"), QStringLiteral("取消转码"), "recordCancelEncode");
    cancelBtn_ = button(QStringLiteral("cancel"), QStringLiteral("关闭"), "recordClose");

    connect(startPauseBtn_, &QPushButton::clicked, this, [this] {
        if (state_ == RecorderState::Countdown) cancelCountdown();
        else if (state_ == RecorderState::Recording || state_ == RecorderState::Paused) stopAndFinalize();
        else beginCountdown(countdownSeconds_);
    });
    connect(pauseBtn_, &QPushButton::clicked, this, &RecorderHudWindow::togglePauseResume);
    connect(rerecordBtn_, &QPushButton::clicked, this, &RecorderHudWindow::rerecord);
    connect(stopSaveBtn_, &QPushButton::clicked, this, &RecorderHudWindow::exportManual);
    connect(cancelEncodeBtn_, &QPushButton::clicked, this, &RecorderHudWindow::cancelExport);
    connect(cancelBtn_, &QPushButton::clicked, this, &RecorderHudWindow::cancelRecording);
    applyStateVisuals(RecorderState::Idle);
}

void RecorderHudWindow::applyStateVisuals(RecorderState nextState) {
    const auto previous = state_;
    state_ = nextState;
    regionOverlay_->setRecorderState(state_);
    const bool recording = state_ == RecorderState::Recording || state_ == RecorderState::Paused;
    const bool countdown = state_ == RecorderState::Countdown;
    const bool encoding = state_ == RecorderState::Encoding;
    const bool busy = encoding || chooserOpen_ || closed_;
    const bool editable = !recording && !countdown && !busy;
    const bool hasAudio = formatCombo_->currentData().toString() == QStringLiteral("mp4");
    fpsCombo_->setEnabled(editable);
    formatCombo_->setEnabled(editable);
    optionsBtn_->setEnabled(editable);
    sysAudioBtn_->setEnabled(editable && hasAudio);
    micBtn_->setEnabled(editable && hasAudio);
    systemAudioMenu_->setEnabled(hasAudio);
    microphoneMenu_->setEnabled(hasAudio);
    cameraSizeCombo_->setEnabled(!busy);
    camPipBtn_->setEnabled(!busy);
    keyMouseBtn_->setEnabled(!busy);
    startPauseBtn_->setEnabled(!busy);
    if (countdown) startPauseBtn_->setAction(QStringLiteral("cancel"), QStringLiteral("取消倒计时"));
    else if (recording) startPauseBtn_->setAction(QStringLiteral("stop"), QStringLiteral("停止录制"));
    else startPauseBtn_->setAction(QStringLiteral("record_start"), QStringLiteral("开始录制"));
    pauseBtn_->setEnabled(recording);
    pauseBtn_->setAction(state_ == RecorderState::Paused ? QStringLiteral("play") : QStringLiteral("pause"),
        state_ == RecorderState::Paused ? QStringLiteral("继续") : QStringLiteral("暂停"));
    rerecordBtn_->setEnabled(editable && hasRecording_);
    stopSaveBtn_->setEnabled(editable && hasRecording_);
    encodeProgress_->setVisible(encoding);
    cancelEncodeBtn_->setVisible(encoding);
    if (isVisible()) positionControls();
    if (previous != nextState) emit stateChanged(nextState);
}

void RecorderHudWindow::updateStats(const contracts::RecordStats& stats) {
    lastStats_ = stats;
    const qint64 tenths = std::max<int64_t>(0, stats.elapsedMs) / 100;
    const qint64 totalSeconds = tenths / 10;
    if (totalSeconds >= 3600) {
        timerLabel_->setText(QStringLiteral("%1:%2:%3").arg(totalSeconds / 3600, 2, 10, QLatin1Char('0'))
                                      .arg((totalSeconds / 60) % 60, 2, 10, QLatin1Char('0'))
                                      .arg(totalSeconds % 60, 2, 10, QLatin1Char('0')));
    } else {
        timerLabel_->setText(QStringLiteral("%1:%2.%3").arg(tenths / 600, 2, 10, QLatin1Char('0'))
                                      .arg(tenths / 10 % 60, 2, 10, QLatin1Char('0')).arg(tenths % 10));
    }
    const auto bytes = stats.outputBytes;
    QString value;
    if (bytes >= 1024ULL * 1024 * 1024) value = QStringLiteral("%1 GiB").arg(double(bytes) / (1024.0 * 1024 * 1024), 0, 'f', 2);
    else if (bytes >= 1024 * 1024) value = QStringLiteral("%1 MiB").arg(double(bytes) / (1024 * 1024), 0, 'f', 1);
    else if (bytes >= 1024) value = QStringLiteral("%1 KiB").arg(double(bytes) / 1024, 0, 'f', 1);
    else value = QStringLiteral("%1 B").arg(bytes);
    const bool isEstimated = bytes && !saveCompleted_ && formatCombo_->currentData().toString() != QStringLiteral("mp4");
    sizeLabel_->setText(isEstimated ? QStringLiteral("约 %1").arg(value) : value);
    if (stats.unavailableAudio && reportedAudioWarnings_ != stats.unavailableAudio) {
        reportedAudioWarnings_ = stats.unavailableAudio;
        const auto source = stats.unavailableAudio == uint8_t(contracts::RecordingAudioSource::System)
            ? QStringLiteral("系统声音") : stats.unavailableAudio == uint8_t(contracts::RecordingAudioSource::Microphone)
            ? QStringLiteral("麦克风") : QStringLiteral("系统声音和麦克风");
        emit recordingWarning(QStringLiteral("无法录制%1，继续录制画面。").arg(source));
    }
    emit statsUpdated(stats);
}

void RecorderHudWindow::positionControls() {
    adjustSize();
    QPoint position = logicalRegion_.bottomLeft() + QPoint(0, 8);
    const auto* screen = QApplication::screenAt(logicalRegion_.center());
    if (!screen) screen = QApplication::primaryScreen();
    if (screen) {
        const auto available = screen->availableGeometry();
        if (position.y() + height() > available.bottom() && logicalRegion_.top() - height() - 7 >= available.top())
            position.setY(logicalRegion_.top() - height() - 7);
        position.setX(std::clamp(position.x(), available.left(), std::max(available.left(), available.right() - width() + 1)));
        position.setY(std::clamp(position.y(), available.top(), std::max(available.top(), available.bottom() - height() + 1)));
    }
    move(position);
}

}  // namespace swooframe::ui
