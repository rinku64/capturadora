// capturadora — shows the Elgato HD60 S, picture and sound, as close to real time as it gets.

#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QMutex>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cstdio>

#include "audio.h"
#include "capture.h"
#include "captureview.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // Draw only with the GPU driving the screen (Intel, through Mesa). Without
    // this the NVIDIA EGL driver loads too (about 150 MB) and wakes that GPU,
    // though nothing is drawn on it.
    const char *mesa = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
    if (qEnvironmentVariableIsEmpty("__EGL_VENDOR_LIBRARY_FILENAMES") && QFile::exists(mesa))
        qputenv("__EGL_VENDOR_LIBRARY_FILENAMES", mesa);
    // Don't wait for the compositor's go-ahead before each frame. With vsync
    // waits a frame can sit a refresh or two before it shows, and a window on
    // another workspace gets no go-ahead at all, which is what froze mpv.
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    // CAPTURADORA_VSYNC=1 turns the waits back on, only to compare the two.
    format.setSwapInterval(qEnvironmentVariableIntValue("CAPTURADORA_VSYNC") == 1 ? 1 : 0);
    // OpenGL ES: the picture is drawn with our own GL code, and ES is where
    // Mesa lets a shader sample a YUYV buffer imported from the capture card.
    format.setRenderableType(QSurfaceFormat::OpenGLES);
    format.setVersion(3, 0);
    QSurfaceFormat::setDefaultFormat(format);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);

    QGuiApplication app(argc, argv);
    app.setApplicationName("capturadora");
    app.setApplicationDisplayName("Capturadora");
    app.setApplicationVersion("0.3.3");

    // Matches the window to capturadora.desktop, so Hyprland (Wayland app_id),
    // the launcher, and the dock pick up the installed icon.
    app.setDesktopFileName("capturadora");
    app.setWindowIcon(QIcon::fromTheme("capturadora"));

    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Capture capture;
    Audio audio;

    QObject::connect(&capture, &Capture::flowingChanged, &audio, &Audio::setSignal, Qt::QueuedConnection);

    qmlRegisterType<CaptureView>("Capturadora", 1, 0, "CaptureView");

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("capture", &capture);
    engine.rootContext()->setContextProperty("audio", &audio);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // CAPTURADORA_STATS=1 prints, once a second, how many frames reached the
    // screen and how old they were when they did, to compare settings by numbers.
    struct Stats { QMutex mutex; int frames = 0; double sum = 0, worst = 0; } stats;
    QTimer statsTimer;
    if (qEnvironmentVariableIntValue("CAPTURADORA_STATS") == 1) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [&] {
            if (capture.state() != "live")
                return;
            const double age = capture.frameAge();
            QMutexLocker lock(&stats.mutex);
            ++stats.frames;
            stats.sum += age;
            stats.worst = std::max(stats.worst, age);
        }, Qt::DirectConnection);
        QObject::connect(&statsTimer, &QTimer::timeout, [&] {
            QMutexLocker lock(&stats.mutex);
            if (stats.frames)
                fprintf(stderr, "screen %d fps  capture-to-screen %.1f ms (worst %.1f)\n", stats.frames,
                        stats.sum / stats.frames, stats.worst);
            stats.frames = 0;
            stats.sum = stats.worst = 0;
        });
        statsTimer.start(1000);
    }

    capture.start();
    const int result = app.exec();
    // Stop reading before the window and its frames go away.
    capture.stop();
    return result;
}
