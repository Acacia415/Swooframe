#include <QComboBox>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QtTest>

#include "swooframe/fakes/fake_screen_recorder.hpp"
#include "ui/workflows/recorder_hud_window.hpp"

using namespace swooframe::contracts;
using namespace swooframe::ui;

class RecordingDevicesTest final : public QObject {
    Q_OBJECT

private slots:
    void recordingStartsAfterDelayedCountdownAndRetakeDiscardsTheStoppedClip() {
        swooframe::fakes::FakeScreenRecorder recorder;
        RecorderHudWindow hud({70, 80, 320, 220}, {}, &recorder);
        hud.setSavePathPicker([](QWidget*, const QString&, const QString&) { return QString{}; });

        QVERIFY(hud.beginCountdown(2));
        QTest::qSleep(2100);
        QCoreApplication::processEvents();
        QCOMPARE(hud.recorderState(), RecorderState::Recording);
        QCOMPARE(hud.countdownRemaining(), 0);
        QVERIFY(hud.stopAndFinalize());
        QVERIFY(hud.stopSaveButton()->isEnabled());
        QVERIFY(hud.lastStats().encodedFrames > 0);

        auto* options = hud.findChild<QToolButton*>();
        auto* retake = hud.findChild<QPushButton*>(QStringLiteral("ReRecordButton"));
        QVERIFY(options && options->menu() && retake && retake->isEnabled());
        auto* countdownSelector = options->menu()->actions().first()->menu();
        QVERIFY(countdownSelector);
        countdownSelector->actions().at(1)->trigger();
        retake->click();
        QCOMPARE(hud.recorderState(), RecorderState::Countdown);
        QCOMPARE(hud.lastStats().encodedFrames, 0);
        QCOMPARE(recorder.stats().encodedFrames, 0);
        QTest::keyClick(&hud, Qt::Key_Escape);
        QCOMPARE(hud.recorderState(), RecorderState::Idle);
        QVERIFY(!hud.stopSaveButton()->isEnabled());
    }

    void selectedAudioDevicesArePassedToTheMp4Recording() {
        swooframe::fakes::FakeScreenRecorder recorder;
        RecorderHudWindow hud({70, 80, 320, 220}, {}, &recorder);
        auto* system = hud.findChild<QMenu*>(QStringLiteral("recordSystemAudioDevices"));
        auto* microphone = hud.findChild<QMenu*>(QStringLiteral("recordMicrophoneDevices"));
        QVERIFY(system && microphone);
        for (auto* menu : {system, microphone}) {
            QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow"));
            QCOMPARE(menu->actions().size(), 2);
            QVERIFY(menu->actions().first()->isChecked());
            menu->actions().last()->trigger();
            QVERIFY(!menu->actions().first()->isChecked());
            QVERIFY(menu->actions().last()->isChecked());
        }
        QVERIFY(hud.systemAudioButton()->toolTip().contains(QStringLiteral("Test Speakers")));
        QVERIFY(hud.microphoneButton()->toolTip().contains(QStringLiteral("Test Microphone")));
        hud.systemAudioButton()->setChecked(true);
        hud.microphoneButton()->setChecked(true);
        QVERIFY(hud.beginCountdown(0));
        const auto& config = recorder.recordingConfig();
        QVERIFY(config.captureSystemAudio && config.captureMicrophone);
        QCOMPARE(config.systemAudioDevice, std::u16string(u"fake-speakers"));
        QCOMPARE(config.microphoneDevice, std::u16string(u"fake-mic"));
        hud.cancelRecording();
        QVERIFY(hud.isSessionClosed());
    }

    void cameraPreviewUsesLogicalGeometryAndTheSameLiveSettingsAsTheRecording() {
        swooframe::fakes::FakeScreenRecorder recorder;
        RecorderHudWindow hud({700, 800, 600, 500}, {}, &recorder);
        hud.showSession({350, 400, 300, 250});
        hud.cameraPipButton()->setChecked(true);
        auto* camera = hud.findChild<RecorderCameraOverlay*>();
        QVERIFY(camera && camera->hasFrame());
        QVERIFY(camera->isVisible());
        QVERIFY(camera->windowFlags().testFlag(Qt::WindowTransparentForInput));
        QCOMPARE(camera->geometry(), QRect(571, 571, 72, 72));
        const auto pixel = camera->grab().toImage().pixelColor(36, 36);
        QCOMPARE(pixel, QColor(65, 124, 211));

        QVERIFY(hud.beginCountdown(0));
        auto* cameraSize = hud.findChild<QComboBox*>(QStringLiteral("recordCameraSize"));
        QVERIFY(cameraSize && cameraSize->isEnabled());
        cameraSize->setCurrentIndex(2);
        QCOMPARE(camera->geometry(), QRect(543, 543, 100, 100));
        QCOMPARE(recorder.recordingConfig().cameraPipBounds, (PixelRect{386, 286, 200, 200}));
        hud.keyMouseHintButton()->setChecked(false);
        QVERIFY(!recorder.recordingConfig().showKeyBubbles);
        hud.cameraPipButton()->setChecked(false);
        QVERIFY(!camera->isVisible());
        QVERIFY(!recorder.recordingConfig().enableCameraPip);
        hud.cancelRecording();
    }

    void recordingHasNoGlobalEscapePollAndSavesWithWarningOnLowDiskAutoStop() {
        class WarningStopRecorder final : public IScreenRecorder {
        public:
            bool start(const RecordConfig& config, StatsCallback onStats = {}) override {
                observer_ = onStats;
                return inner_.start(config, std::move(onStats));
            }
            bool pause() override { return inner_.pause(); }
            bool resume() override { return inner_.resume(); }
            RecordStats stop() override {
                auto result = inner_.stop();
                result.errorMessage = "磁盘剩余空间不足，已自动停止并保存当前录屏。";
                return result;
            }
            RecordStats stats() const override { return inner_.stats(); }
            void discard() override { inner_.discard(); }
            void setCameraPreviewEnabled(bool enabled) override { inner_.setCameraPreviewEnabled(enabled); }
            RecorderCameraPreview cameraPreview() const override { return inner_.cameraPreview(); }
            void setRecordingVisuals(const RecordingVisuals& visuals) override { inner_.setRecordingVisuals(visuals); }
            std::vector<RecordingAudioDevice> audioDevices(RecordingAudioSource source) const override {
                return inner_.audioDevices(source);
            }
            RecordExportResult exportRecording(const RecordExportRequest& req, std::stop_token st = {},
                                               ProgressCallback prog = {}) override {
                return inner_.exportRecording(req, st, std::move(prog));
            }
            void triggerAutoStopWithWarning() {
                auto s = stop();
                if (observer_) observer_(s);
            }
        private:
            swooframe::fakes::FakeScreenRecorder inner_;
            StatsCallback observer_;
        };

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        WarningStopRecorder recorder;
        SettingsData cfg;
        cfg.capture_directory = temp.path().toStdString();
        cfg.save_quick_recording_enabled = true;
        cfg.record_exit_after_encode = false;

        RecorderHudWindow hud({70, 80, 320, 220}, cfg, &recorder);
        hud.showSession({70, 80, 320, 220});

        // No 50ms global VK_ESCAPE polling timer should exist on RecorderHudWindow.
        for (const auto* timer : hud.findChildren<QTimer*>()) {
            QVERIFY2(timer->interval() != 50, "Global 50ms Escape poll timer must not exist");
        }

        QSignalSpy warnSpy(&hud, &RecorderHudWindow::recordingWarning);
        QSignalSpy saveSpy(&hud, &RecorderHudWindow::recordingSaved);
        QVERIFY(hud.beginCountdown(0));
        QCOMPARE(hud.recorderState(), RecorderState::Recording);

        // Simulate low-disk automatic stop: must warn AND still save the finalized recording.
        recorder.triggerAutoStopWithWarning();
        QTRY_COMPARE(saveSpy.count(), 1);
        QCOMPARE(warnSpy.count(), 1);
        QVERIFY(warnSpy.first().first().toString().contains(QStringLiteral("磁盘剩余空间不足")));
        QVERIFY(QFileInfo::exists(saveSpy.first().first().toString()));
        hud.cancelRecording();
    }
};

QTEST_MAIN(RecordingDevicesTest)
#include "test_ui_recording_devices.moc"
