#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "audio.h"
#include "capture.h"
#include "captureview.h"
#include "theme.h"
#include "translator.h"

class CapturadoraTests : public QObject {
    Q_OBJECT

private slots:
    void findsTheCardByItsDriverName()
    {
        QVERIFY(Capture::isCaptureCard("Elgato Game Capture HD60 S", "hd60s"));
        QVERIFY(Capture::isCaptureCard("Something else", "hd60s"));
        QVERIFY(Capture::isCaptureCard("HD60 S", ""));   // the short name sysfs reports
        QVERIFY(!Capture::isCaptureCard("Integrated_Webcam_HD", "uvcvideo"));
        QVERIFY(!Capture::isCaptureCard("iPhone", "v4l2 loopback"));
    }

    void findsTheCardInSysfs()
    {
        QTemporaryDir dir;
        auto node = [&](const QString &name, const QString &card, const QString &index, const QString &driver) {
            QDir(dir.path()).mkpath(name + "/device");
            QDir(dir.path()).mkpath("drivers/" + driver);
            for (const auto &[file, text] : {std::pair{QString("name"), card}, std::pair{QString("index"), index}}) {
                QFile f(dir.path() + "/" + name + "/" + file);
                QVERIFY(f.open(QIODevice::WriteOnly));
                f.write(text.toUtf8() + "\n");
            }
            QVERIFY(QFile::link(dir.path() + "/drivers/" + driver, dir.path() + "/" + name + "/device/driver"));
        };
        node("video0", "Integrated_Webcam_HD", "0", "uvcvideo");
        QCOMPARE(Capture::findDevice(dir.path()), QString());
        node("video3", "HD60 S", "1", "hd60s");            // a second node of the card: not the picture
        QCOMPARE(Capture::findDevice(dir.path()), QString());
        node("video2", "HD60 S", "0", "hd60s");
        QCOMPARE(Capture::findDevice(dir.path()), QString("/dev/video2"));
    }

    void fitsThePictureWithoutStretching()
    {
        // 16:9 on a 16:10 screen: full width, bands above and below.
        QCOMPARE(CaptureView::fit(QSizeF(1920, 1080), QRectF(0, 0, 1920, 1200)), QRectF(0, 60, 1920, 1080));
        // 4:3 (a retro console) on 16:9: full height, bands at the sides.
        QCOMPARE(CaptureView::fit(QSizeF(640, 480), QRectF(0, 0, 1920, 1080)), QRectF(240, 0, 1440, 1080));
        QVERIFY(CaptureView::fit(QSizeF(), QRectF(0, 0, 10, 10)).isEmpty());
    }

    void picksOnlyTheCardsSoundAsSource()
    {
        const QString card = "alsa_input.usb-Elgato_Systems_Game_Capture_HD60_S_0000000000-00.stereo-fallback";
        QVERIFY(Audio::isCardSource(card, "Audio/Source"));
        QVERIFY(!Audio::isCardSource(card, "Stream/Input/Audio"));
        QVERIFY(!Audio::isCardSource("alsa_input.pci-0000_00_1f.3.analog-stereo", "Audio/Source"));
    }

    void loopbackNeverFallsBackToTheMicrophone()
    {
        const QString args = Audio::loopbackArguments("card.source");
        QVERIFY(args.contains("target.object = \"card.source\""));
        QVERIFY(args.contains("node.dont-fallback = true"));
        QVERIFY(args.contains("node.dont-reconnect = true"));
        QVERIFY(args.contains("node.latency = \"256/48000\""));
    }

    void volumeStaysInRange()
    {
        QCOMPARE(Audio::clampVolume(-0.2), 0.0);
        QCOMPARE(Audio::clampVolume(1.3), 1.0);
        QCOMPARE(Audio::clampVolume(0.374), 0.37);
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
    }

    void speaksSpanishWithoutAnOmarchyLanguage()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        QCOMPARE(translator.language(), QString("es"));
    }

    void followsTheOmarchyLanguage()
    {
        QTemporaryDir dir;
        QFile file(dir.path() + "/language");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("en\n");
        file.close();
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "No signal").isNull());
    }
};

QTEST_MAIN(CapturadoraTests)
#include "capturadora_tests.moc"
