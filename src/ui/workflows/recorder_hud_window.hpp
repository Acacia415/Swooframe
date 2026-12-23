#pragma once

#include <memory>

#include <QColor>
#include <QDeadlineTimer>
#include <QImage>
#include <QRect>
#include <QString>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_screen_recorder.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "common/save_filename_template.hpp"
#include "ui/workflows/recorder_preview_windows.hpp"
#include "ui/workflows/workflow_hud_controls.hpp"

class QComboBox;
class QLabel;
class QMenu;
class QProgressBar;
class QToolButton;
class QPushButton;

namespace swooframe::ui {

class RecorderHudWindow final : public WorkflowPanel {
    Q_OBJECT

public:
    explicit RecorderHudWindow(
        const contracts::PixelRect& captureRegion,
        const contracts::SettingsData& settings = {},
        contracts::IScreenRecorder* recorder = nullptr,
        contracts::ISettingsStore* settingsStore = nullptr,
        QWidget* parent = nullptr);
    ~RecorderHudWindow() override;

    using SavePathPicker = std::function<QString(QWidget*, const QString&, const QString&)>;

    void setSavePathPicker(SavePathPicker picker) { savePathPicker_ = std::move(picker); }
    void setSaveFilenameContext(SaveFilenameContext context) { filenameContext_ = std::move(context); }
    [[nodiscard]] bool isSessionClosed() const noexcept { return closed_; }
    void showSession(const QRect& logicalRegion = {});
    void setOutputFilePath(const QString& filePath) { explicitOutputPath_ = filePath; }
    [[nodiscard]] QString resolvedOutputFilePath() const;

    bool beginCountdown(int seconds = 3);
    bool startRecordingNow();
    bool togglePauseResume();
    bool stopAndFinalize();
    void cancelRecording();
    bool exportManual();

    [[nodiscard]] contracts::RecorderState recorderState() const noexcept { return state_; }
    [[nodiscard]] int countdownRemaining() const noexcept { return countdownRemaining_; }
    [[nodiscard]] const contracts::RecordStats& lastStats() const noexcept { return lastStats_; }
    [[nodiscard]] RecorderRegionOverlay* regionOverlay() const noexcept { return regionOverlay_.get(); }

    [[nodiscard]] QComboBox* formatCombo() const noexcept { return formatCombo_; }
    [[nodiscard]] QComboBox* fpsCombo() const noexcept { return fpsCombo_; }
    [[nodiscard]] QPushButton* systemAudioButton() const noexcept { return sysAudioBtn_; }
    [[nodiscard]] QPushButton* microphoneButton() const noexcept { return micBtn_; }
    [[nodiscard]] QPushButton* cameraPipButton() const noexcept { return camPipBtn_; }
    [[nodiscard]] QPushButton* keyMouseHintButton() const noexcept { return keyMouseBtn_; }
    [[nodiscard]] QPushButton* startPauseButton() const noexcept { return startPauseBtn_; }
    [[nodiscard]] QPushButton* stopSaveButton() const noexcept { return stopSaveBtn_; }
    [[nodiscard]] QLabel* statusTimerLabel() const noexcept { return timerLabel_; }

signals:
    void stateChanged(contracts::RecorderState newState);
    void statsUpdated(const contracts::RecordStats& stats);
    void recordingSaved(const QString& outputPath, const contracts::RecordStats& finalStats, bool quick);
    void recordingFailed(const QString& reason);
    void recordingWarning(const QString& message);
    void cancelled();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    [[nodiscard]] contracts::RecordConfig buildRecordConfig() const;
    void buildLayout();
    void populateAudioMenu(QMenu& menu, contracts::RecordingAudioSource source);
    void positionControls();
    [[nodiscard]] contracts::RecordingVisuals currentVisuals() const;
    void updateRecordingVisuals();
    void setCameraPreview(bool enabled);
    void pollCamera();
    void updateStats(const contracts::RecordStats& stats);
    bool beginExport(const QString& path, bool quick);
    void completeExport(const contracts::RecordExportResult& result, bool quick);
    void handleEscape();
    void refreshCountdown();
    void cancelCountdown();
    void rerecord();
    void cancelExport();
    void applyStateVisuals(contracts::RecorderState nextState);

    contracts::PixelRect region_{};
    contracts::SettingsData settings_{};
    std::unique_ptr<contracts::IScreenRecorder> fallbackRecorder_;
    contracts::IScreenRecorder* recorder_ = nullptr;
    contracts::ISettingsStore* settingsStore_ = nullptr;

    std::unique_ptr<RecorderRegionOverlay> regionOverlay_;
    RecorderCameraOverlay* cameraOverlay_ = nullptr;
    contracts::RecorderState state_ = contracts::RecorderState::Idle;
    contracts::RecordStats lastStats_{};
    QString explicitOutputPath_;
    QString savedDirectory_;
    SaveFilenameContext filenameContext_;
    SavePathPicker savePathPicker_;
    QThreadPool exportPool_;
    std::stop_source exportStop_;
    QTimer countdownTimer_, cameraTimer_;
    QDeadlineTimer countdownDeadline_;
    bool hasRecording_ = false;
    bool saveCompleted_ = false;
    bool chooserOpen_ = false;
    bool closed_ = false;
    bool endedByExport_ = false;
    uint64_t recordingGeneration_ = 0;
    int countdownRemaining_ = 0;
    int countdownSeconds_ = 0;
    QRect logicalRegion_;

    QComboBox* formatCombo_ = nullptr;
    QComboBox* fpsCombo_ = nullptr;
    QComboBox* cameraSizeCombo_ = nullptr;
    bool mirrorCamera_ = false;
    contracts::CameraBorder cameraBorder_ = contracts::CameraBorder::Accent;
    std::u16string systemDevice_, microphoneDevice_;
    uint8_t reportedAudioWarnings_ = 0;
    QPushButton* sysAudioBtn_ = nullptr;
    QPushButton* micBtn_ = nullptr;
    QPushButton* camPipBtn_ = nullptr;
    QPushButton* keyMouseBtn_ = nullptr;
    QLabel* timerLabel_ = nullptr;
    HudButton* startPauseBtn_ = nullptr;
    QPushButton* stopSaveBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    HudButton* pauseBtn_ = nullptr;
    QPushButton* rerecordBtn_ = nullptr;
    QPushButton* cancelEncodeBtn_ = nullptr;
    QLabel* sizeLabel_ = nullptr;
    QToolButton* optionsBtn_ = nullptr;
    QMenu* systemAudioMenu_ = nullptr;
    QMenu* microphoneMenu_ = nullptr;
    QProgressBar* encodeProgress_ = nullptr;
};

}  // namespace swooframe::ui
