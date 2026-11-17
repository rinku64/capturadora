// capturadora — shows the Elgato HD60 S, picture and sound, as close to real time as it gets.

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
    // Don't wait for the compositor's go-ahead before each frame. With vsync
    // waits a frame can sit a refresh or two before it shows, and a window on
    // another workspace gets no go-ahead at all, which is what froze mpv.
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setSwapInterval(0);
    QSurfaceFormat::setDefaultFormat(format);

    QGuiApplication app(argc, argv);
    app.setApplicationName("capturadora");
    app.setApplicationDisplayName("Capturadora");
    app.setApplicationVersion("0.1.0");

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
