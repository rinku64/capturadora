// capturadora — shows the Elgato HD60 S, picture and sound, as close to real time as it gets.

#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QSurfaceFormat>
#include <QUrl>

#include "audio.h"
#include "capture.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // Draw only with the GPU driving the screen (Intel, through Mesa). Without
    // this the NVIDIA EGL driver loads too (about 150 MB) and wakes that GPU,
    // though nothing is drawn on it.
    const char *mesa = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
    if (qEnvironmentVariableIsEmpty("__EGL_VENDOR_LIBRARY_FILENAMES") && QFile::exists(mesa))
        qputenv("__EGL_VENDOR_LIBRARY_FILENAMES", mesa);
    // Qt's media plugin looks for hardware video decoders on start, which loads
    // CUDA and opens the NVIDIA GPU (about 65 MB). We never decode video: the
    // card sends raw pictures. "," means "no hardware devices".
    for (const char *name : {"QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES"})
        if (!qEnvironmentVariableIsSet(name))
            qputenv(name, ",");

    // Don't wait for the compositor's go-ahead before each frame. With vsync
    // waits a frame can sit a refresh or two before it shows, and a window on
    // another workspace gets no go-ahead at all, which is what froze mpv.
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    // CAPTURADORA_VSYNC=1 turns the waits back on, only to compare the two.
    format.setSwapInterval(qEnvironmentVariableIntValue("CAPTURADORA_VSYNC") == 1 ? 1 : 0);
    QSurfaceFormat::setDefaultFormat(format);

    QGuiApplication app(argc, argv);
    app.setApplicationName("capturadora");
    app.setApplicationDisplayName("Capturadora");
    app.setApplicationVersion("0.2.1");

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

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("capture", &capture);
    engine.rootContext()->setContextProperty("audio", &audio);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    capture.start();
    const int result = app.exec();
    // Stop reading before QML and its video sink go away.
    capture.stop();
    return result;
}
