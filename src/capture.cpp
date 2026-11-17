#include "capture.h"

#include <QAbstractVideoBuffer>
#include <QDir>
#include <QMutexLocker>
#include <QVideoFrame>
#include <QVideoFrameFormat>

#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {

// Six buffers: the driver fills one, the screen holds one or two, and the
// rest absorb USB jitter. Old frames never wait in line: only the newest is shown.
constexpr int kBuffers = 6;

int xioctl(int fd, unsigned long request, void *arg) {
    int result;
    do result = ioctl(fd, request, arg);
    while (result < 0 && errno == EINTR);
    return result;
}

qint64 monotonicNs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return qint64(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

void sleepMs(int ms, const std::atomic<bool> &stop) {
    for (int waited = 0; waited < ms && !stop; waited += 20)
        usleep(20000);
}

} // namespace

// One streaming session's buffers, shared with every frame still on screen.
// A frame hands its buffer back to the driver when Qt lets go of it, so the
// picture goes from the card's memory to the GPU without being copied. The
// buffers are only freed once no frame uses them anymore.
struct Capture::Session {
    int fd = -1;
    std::vector<std::pair<void *, size_t>> maps;
    std::atomic<bool> streaming{false};

    ~Session() {
        for (const auto &[data, length] : maps)
            if (data != MAP_FAILED)
                munmap(data, length);
        v4l2_requestbuffers none{};
        none.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        none.memory = V4L2_MEMORY_MMAP;
        xioctl(fd, VIDIOC_REQBUFS, &none);
        close(fd);
    }
    void requeue(unsigned index) {
        if (!streaming)
            return;
        v4l2_buffer buffer{};
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buffer.memory = V4L2_MEMORY_MMAP;
        buffer.index = index;
        xioctl(fd, VIDIOC_QBUF, &buffer);
    }
};

namespace {

class DriverBuffer : public QAbstractVideoBuffer {
public:
    DriverBuffer(std::shared_ptr<Capture::Session> session, unsigned index, QVideoFrameFormat format, int stride)
        : m_session(std::move(session)), m_index(index), m_format(std::move(format)), m_stride(stride) {}
    ~DriverBuffer() override { m_session->requeue(m_index); }

    MapData map(QVideoFrame::MapMode) override {
        MapData map;
        map.planeCount = 1;
        map.bytesPerLine[0] = m_stride;
        map.data[0] = static_cast<uchar *>(m_session->maps[m_index].first);
        map.dataSize[0] = int(m_session->maps[m_index].second);
        return map;
    }
    QVideoFrameFormat format() const override { return m_format; }

private:
    std::shared_ptr<Capture::Session> m_session;
    unsigned m_index;
    QVideoFrameFormat m_format;
    int m_stride;
};

} // namespace

Capture::Capture(QObject *parent) : QObject(parent) {}

Capture::~Capture() { stop(); }

void Capture::setVideoSink(QVideoSink *sink) {
    if (m_sink == sink)
        return;
    m_sink = sink;
    emit videoSinkChanged();
}

QString Capture::state() const { QMutexLocker lock(&m_mutex); return m_state; }
QString Capture::detail() const { QMutexLocker lock(&m_mutex); return m_detail; }
QString Capture::mode() const { QMutexLocker lock(&m_mutex); return m_mode; }

double Capture::frameAge() const {
    const qint64 stamp = m_lastStampNs;
    return stamp ? (monotonicNs() - stamp) / 1e6 : 0;
}

bool Capture::isCaptureCard(const QString &card, const QString &driver) {
    return driver == "hd60s" || card.contains("HD60 S", Qt::CaseInsensitive);
}

void Capture::start() {
    if (m_thread.joinable())
        return;
    m_stop = false;
    m_thread = std::thread([this] { run(); });
}

void Capture::stop() {
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
}

void Capture::setState(const QString &state, const QString &detail) {
    {
        QMutexLocker lock(&m_mutex);
        if (m_state == state && m_detail == detail)
            return;
        m_state = state;
        m_detail = detail;
    }
    QMetaObject::invokeMethod(this, &Capture::stateChanged, Qt::QueuedConnection);
}

void Capture::run() {
    pthread_setname_np(pthread_self(), "captura");
    while (!m_stop) {
        // Find the card by name each time, so the /dev/video number it gets
        // after a replug or on another machine doesn't matter.
        QString path;
        for (const QString &node : QDir("/dev").entryList({"video*"}, QDir::System)) {
            const int probe = open(("/dev/" + node).toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
            if (probe < 0)
                continue;
            v4l2_capability cap{};
            if (xioctl(probe, VIDIOC_QUERYCAP, &cap) == 0 && (cap.device_caps & V4L2_CAP_VIDEO_CAPTURE)
                && isCaptureCard(QString::fromUtf8(reinterpret_cast<char *>(cap.card)),
                                 QString::fromUtf8(reinterpret_cast<char *>(cap.driver))))
                path = "/dev/" + node;
            close(probe);
            if (!path.isEmpty())
                break;
        }
        if (path.isEmpty()) {
            setState("searching");
            sleepMs(500, m_stop);
            continue;
        }

        const int fd = open(path.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
        if (fd < 0) {
            setState("error", QString::fromLocal8Bit(strerror(errno)));
            sleepMs(1000, m_stop);
            continue;
        }
        // The driver signals a new HDMI mode (the console switching resolution)
        // with this event; we restart on the new size instead of freezing.
        v4l2_event_subscription sub{};
        sub.type = V4L2_EVENT_SOURCE_CHANGE;
        xioctl(fd, VIDIOC_SUBSCRIBE_EVENT, &sub);

        while (!m_stop && stream(fd)) {}
        close(fd);
    }
}

// One streaming session. Returns true to try again on the same device, false
// when the device went away.
bool Capture::stream(int fd) {
    v4l2_dv_timings timings{};
    if (xioctl(fd, VIDIOC_QUERY_DV_TIMINGS, &timings) < 0) {
        if (errno == ENODEV)
            return false;
        setState("nosignal");
        sleepMs(250, m_stop);
        return true;
    }
    xioctl(fd, VIDIOC_S_DV_TIMINGS, &timings);

    v4l2_format format{};
    format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(fd, VIDIOC_G_FMT, &format) < 0)
        return errno != ENODEV;
    format.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    if (xioctl(fd, VIDIOC_S_FMT, &format) < 0 && errno == EBUSY) {
        setState("busy");
        sleepMs(1000, m_stop);
        return true;
    }
    const int width = int(format.fmt.pix.width), height = int(format.fmt.pix.height);
    const int stride = int(format.fmt.pix.bytesperline);
    if (format.fmt.pix.pixelformat != V4L2_PIX_FMT_YUYV || width <= 0 || height <= 0) {
        setState("error", tr("The capture card sent an unexpected picture format."));
        sleepMs(1000, m_stop);
        return true;
    }

    v4l2_requestbuffers request{};
    request.count = kBuffers;
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    request.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd, VIDIOC_REQBUFS, &request) < 0 || request.count < 2) {
        setState(errno == EBUSY ? "busy" : "error", QString::fromLocal8Bit(strerror(errno)));
        sleepMs(1000, m_stop);
        return errno != ENODEV;
    }

    auto session = std::make_shared<Session>();
    session->fd = dup(fd);
    session->maps.assign(request.count, {MAP_FAILED, 0});
    bool ok = session->fd >= 0;
    for (unsigned i = 0; i < request.count && ok; ++i) {
        v4l2_buffer buffer{};
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buffer.memory = V4L2_MEMORY_MMAP;
        buffer.index = i;
        ok = xioctl(fd, VIDIOC_QUERYBUF, &buffer) == 0;
        if (ok) {
            void *data = mmap(nullptr, buffer.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buffer.m.offset);
            session->maps[i] = {data, buffer.length};
            ok = data != MAP_FAILED && xioctl(fd, VIDIOC_QBUF, &buffer) == 0;
        }
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ok = ok && xioctl(fd, VIDIOC_STREAMON, &type) == 0;
    session->streaming = ok;

    bool again = true;
    if (ok) {
        {
            QMutexLocker lock(&m_mutex);
            const double rate = timings.bt.pixelclock && V4L2_DV_BT_FRAME_WIDTH(&timings.bt) && V4L2_DV_BT_FRAME_HEIGHT(&timings.bt)
                ? double(timings.bt.pixelclock) / (V4L2_DV_BT_FRAME_WIDTH(&timings.bt) * V4L2_DV_BT_FRAME_HEIGHT(&timings.bt)) : 0;
            m_mode = rate > 0 ? QString("%1×%2 · %3 Hz").arg(width).arg(height).arg(qRound(rate)) : QString("%1×%2").arg(width).arg(height);
        }
        m_frames = 0;
        m_latencySum = 0;
        m_statsClock.start();
        bool sawFrame = false;

        while (!m_stop) {
            pollfd watch{fd, POLLIN | POLLPRI, 0};
            const int ready = poll(&watch, 1, 500);
            if (ready < 0 && errno == EINTR)
                continue;
            if (watch.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                again = false;
                break;
            }
            if (ready == 0) {
                // Half a second without a frame: the cable or the console went
                // away. Start over, which shows "no signal" until it returns.
                break;
            }
            if (watch.revents & POLLPRI) {
                v4l2_event event{};
                bool changed = false;
                while (xioctl(fd, VIDIOC_DQEVENT, &event) == 0)
                    changed |= event.type == V4L2_EVENT_SOURCE_CHANGE;
                if (changed)
                    break;
            }
            if (!(watch.revents & POLLIN))
                continue;

            // Take everything that is ready and keep only the newest; the rest
            // go straight back to the driver unseen.
            v4l2_buffer newest{};
            bool have = false;
            for (;;) {
                v4l2_buffer buffer{};
                buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
                buffer.memory = V4L2_MEMORY_MMAP;
                if (xioctl(fd, VIDIOC_DQBUF, &buffer) < 0)
                    break;
                if (have)
                    xioctl(fd, VIDIOC_QBUF, &newest);
                newest = buffer;
                have = true;
            }
            if (!have)
                continue;
            if (!(newest.flags & V4L2_BUF_FLAG_ERROR) && newest.bytesused >= unsigned(stride * height)) {
                if (!sawFrame) {
                    sawFrame = true;
                    setState("live");
                }
                const qint64 stamp = qint64(newest.timestamp.tv_sec) * 1000000000 + qint64(newest.timestamp.tv_usec) * 1000;
                deliver(session, newest.index, width, height, stride, stamp);   // goes back to the driver when shown
            } else {
                xioctl(fd, VIDIOC_QBUF, &newest);
            }
        }
    } else {
        setState("error", QString::fromLocal8Bit(strerror(errno)));
        sleepMs(1000, m_stop);
    }

    session->streaming = false;
    xioctl(fd, VIDIOC_STREAMOFF, &type);
    // Let go of the last frame on screen so the buffers can be freed, and give
    // the screen a moment to release it before the device is set up again.
    if (QVideoSink *sink = m_sink.data())
        sink->setVideoFrame(QVideoFrame());
    std::weak_ptr<Session> left = session;
    session.reset();
    for (int i = 0; i < 25 && !left.expired(); ++i)
        usleep(20000);
    m_lastStampNs = 0;
    return again;
}

void Capture::deliver(const std::shared_ptr<Session> &session, unsigned index, int width, int height, int stride, qint64 stampNs) {
    QVideoFrameFormat format(QSize(width, height), QVideoFrameFormat::Format_YUYV);
    // HDMI from a console is BT.709 with limited (TV) range; telling the GPU
    // so keeps blacks black and colours as the console intended.
    format.setColorSpace(QVideoFrameFormat::ColorSpace_BT709);
    format.setColorTransfer(QVideoFrameFormat::ColorTransfer_BT709);
    format.setColorRange(QVideoFrameFormat::ColorRange_Video);
    QVideoFrame frame(std::make_unique<DriverBuffer>(session, index, format, stride));

    m_lastStampNs = stampNs;
    if (QVideoSink *sink = m_sink.data())
        sink->setVideoFrame(frame);

    // The card stamps each frame when it arrives; how old it is when we hand
    // it on is the capture delay.
    ++m_frames;
    m_latencySum += (monotonicNs() - stampNs) / 1e6;
    if (m_statsClock.elapsed() >= 1000) {
        m_fps = m_frames * 1000.0 / m_statsClock.restart();
        m_latency = m_latencySum / m_frames;
        m_frames = 0;
        m_latencySum = 0;
        QMetaObject::invokeMethod(this, &Capture::statsChanged, Qt::QueuedConnection);
    }
}
