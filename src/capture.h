#pragma once

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>

#include <atomic>
#include <memory>
#include <thread>

#include "frame.h"

// Reads the Elgato HD60 S straight from V4L2 on its own thread and keeps only
// the newest frame. Older frames go back to the driver the moment a newer one
// exists, so delay can never pile up. Nothing is copied: the screen reads the
// picture from the driver's own buffer.
class Capture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY stateChanged)
    Q_PROPERTY(QString mode READ mode NOTIFY statsChanged)
    Q_PROPERTY(double fps READ fps NOTIFY statsChanged)

public:
    // "searching": no capture card; "nosignal": card but nothing on HDMI;
    // "live": picture; "busy": another program holds it; "error": see detail.
    explicit Capture(QObject *parent = nullptr);
    ~Capture() override;

    QString state() const;
    QString detail() const;
    QString mode() const;
    double fps() const { return m_fps; }

    // The newest picture, for the screen to draw. Safe from any thread.
    std::shared_ptr<const Frame> latest() const;

    // Milliseconds from the card stamping the newest frame until now; QML asks
    // right after a frame reaches the screen.
    Q_INVOKABLE double frameAge() const;

    // The HD60 S's /dev/video node, found by name in sysfs; empty if unplugged.
    static QString findDevice(const QString &sysfsRoot = "/sys/class/video4linux");

    // Picks the HD60 S among V4L2 devices by the name its driver reports.
    static bool isCaptureCard(const QString &card, const QString &driver);

    void start();
    void stop();

signals:
    void stateChanged();
    void statsChanged();
    void frameReady();   // emitted on the capture thread; connect queued
    // Pictures (and with them the card's sound) are arriving, or just stopped.
    // Emitted on the capture thread when it changes; connect queued.
    void flowingChanged(bool flowing);

private:
    void run();
    void setState(const QString &state, const QString &detail = {});
    bool stream(int fd);
    void deliver(std::shared_ptr<const Frame> frame);
    void setLatest(std::shared_ptr<const Frame> frame);
    void setFlowing(bool flowing);

    std::thread m_thread;
    std::atomic<bool> m_stop{false};

    mutable QMutex m_mutex;
    QString m_state = "searching", m_detail, m_mode;
    std::shared_ptr<const Frame> m_latest;
    std::atomic<qint64> m_lastStampNs{0};
    bool m_flowing = false;   // capture thread only
    std::atomic<double> m_fps{0};   // written by the capture thread, read by QML

    int m_frames = 0;
    QElapsedTimer m_statsClock;
};
