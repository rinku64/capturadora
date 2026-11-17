#pragma once

#include <QObject>
#include <QSettings>
#include <QString>
#include <QTimer>

#include <atomic>

#include <spa/utils/hook.h>

struct pw_thread_loop;
struct pw_context;
struct pw_core;
struct pw_registry;
struct pw_proxy;
struct pw_impl_module;

// Plays the capture card's sound through the speakers inside the app, the way
// pw-loopback did beside mpv: PipeWire's own loopback module, loaded into this
// process with a small buffer. It waits for the card's audio source to show
// up, starts when it does, and stops cleanly if it goes, never falling back to
// another input (that would play the microphone through the speakers).
class Audio : public QObject {
    Q_OBJECT
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    explicit Audio(QObject *parent = nullptr);
    ~Audio() override;

    // 0..1 on the same scale as Omarchy's volume, which is perceptual (cubic).
    double volume() const { return m_volume; }
    void setVolume(double volume);
    bool muted() const { return m_muted; }
    void setMuted(bool muted);
    bool active() const { return m_active; }

    Q_INVOKABLE void nudge(double step) { setVolume(m_volume + step); }
    Q_INVOKABLE void toggleMute() { setMuted(!m_muted); }

    // Follows whether pictures arrive. The driver sends the sound inside the
    // picture data, so with no picture there is no sound either, and reading
    // the card then stalls PipeWire: the speakers stutter like a scratched
    // record, for every app. So: silence at once, stop reading the card a
    // moment later, and start again with the first picture.
    void setSignal(bool present);

    static double clampVolume(double volume);
    static bool isCardSource(const QString &nodeName, const QString &mediaClass);
    static QString loopbackArguments(const QString &source);

    // PipeWire callbacks, called on its loop thread.
    void sourceAppeared(uint32_t id, const QString &name);
    void nodeRemoved(uint32_t id);
    void outputAppeared(uint32_t id);

signals:
    void volumeChanged();
    void activeChanged();

private:
    void applyVolume();
    void updateLoopback();
    void setActive(bool active);

    QSettings m_settings;
    double m_volume = 0.37;
    bool m_muted = false;
    bool m_noSignal = true;
    QString m_sourceName;              // the card's sound, while PipeWire lists it
    QTimer m_stopReading;
    std::atomic<bool> m_active{false};

    pw_thread_loop *m_loop = nullptr;
    pw_context *m_context = nullptr;
    pw_core *m_core = nullptr;
    pw_registry *m_registry = nullptr;
    spa_hook m_registryListener{};
    pw_impl_module *m_module = nullptr;
    pw_proxy *m_output = nullptr;
    uint32_t m_sourceId = 0, m_outputId = 0;
};
