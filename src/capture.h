#pragma once

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QVideoSink>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

// Reads the Elgato HD60 S straight from V4L2 on its own thread and hands only
// the newest frame to the screen. Older frames are dropped the moment a newer
// one exists, so delay can never pile up. The YUYV picture goes to the GPU as
// is; Qt's video shader turns it into colour there, not on the CPU.
class Capture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVideoSink *videoSink READ videoSink WRITE setVideoSink NOTIFY videoSinkChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY stateChanged)
    Q_PROPERTY(QString mode READ mode NOTIFY statsChanged)
    Q_PROPERTY(double fps READ fps NOTIFY statsChanged)
    Q_PROPERTY(double latency READ latency NOTIFY statsChanged)

public:
    // "searching": no capture card; "nosignal": card but nothing on HDMI;
    // "live": picture; "busy": another program holds it; "error": see detail.
    explicit Capture(QObject *parent = nullptr);
    ~Capture() override;

    QVideoSink *videoSink() const { return m_sink; }
    void setVideoSink(QVideoSink *sink);
    QString state() const;
    QString detail() const;
    QString mode() const;
    double fps() const { return m_fps; }
    double latency() const { return m_latency; }

    // Milliseconds from the card stamping the newest frame until now; QML asks
    // right after a frame reaches the screen.
    Q_INVOKABLE double frameAge() const;

    // Picks the HD60 S among V4L2 devices by the name its driver reports.
    static bool isCaptureCard(const QString &card, const QString &driver);

    void start();
    void stop();

    // The driver's buffers for one streaming session (public for the frame wrapper).
    struct Session;

signals:
    void videoSinkChanged();
    void stateChanged();
    void statsChanged();

private:
    void run();
    void setState(const QString &state, const QString &detail = {});
    bool stream(int fd);
    void deliver(const std::shared_ptr<Session> &session, unsigned index, int width, int height, int stride, qint64 stampNs);

    QPointer<QVideoSink> m_sink;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};

    mutable QMutex m_mutex;
    QString m_state = "searching", m_detail, m_mode;
    std::atomic<qint64> m_lastStampNs{0};
    double m_fps = 0, m_latency = 0;

    int m_frames = 0;
    double m_latencySum = 0;
    QElapsedTimer m_statsClock;
};
