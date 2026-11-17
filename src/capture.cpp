#include "capture.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>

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

static std::atomic<quint64> g_sessions{0};

Session::Session() : serial(++g_sessions) {}

Session::~Session() {
    for (int dmabuf : dmabufs)
        if (dmabuf >= 0)
            close(dmabuf);
    for (const auto &[data, length] : maps)
        if (data != MAP_FAILED)
            munmap(data, length);
    v4l2_requestbuffers none{};
    none.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    none.memory = V4L2_MEMORY_MMAP;
    xioctl(fd, VIDIOC_REQBUFS, &none);
    close(fd);
}

void Session::requeue(unsigned index) {
    if (!streaming)
        return;
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buffer.memory = V4L2_MEMORY_MMAP;
    buffer.index = index;
    xioctl(fd, VIDIOC_QBUF, &buffer);
}

Capture::Capture(QObject *parent) : QObject(parent) {}

Capture::~Capture() { stop(); }

std::shared_ptr<const Frame> Capture::latest() const {
    QMutexLocker lock(&m_mutex);
    return m_latest;
}

void Capture::setLatest(std::shared_ptr<const Frame> frame) {
    // The frame replaced here, if nothing else holds it, goes back to the
    // driver right away; done outside the lock.
    std::shared_ptr<const Frame> old;
    {
        QMutexLocker lock(&m_mutex);
        old = std::move(m_latest);
        m_latest = std::move(frame);
    }
}

QString Capture::state() const { QMutexLocker lock(&m_mutex); return m_state; }
QString Capture::detail() const { QMutexLocker lock(&m_mutex); return m_detail; }
QString Capture::mode() const { QMutexLocker lock(&m_mutex); return m_mode; }

double Capture::frameAge() const {
    const qint64 stamp = m_lastStampNs;
    return stamp ? (monotonicNs() - stamp) / 1e6 : 0;
}

QString Capture::findDevice(const QString &sysfsRoot) {
    // Read the names from sysfs instead of opening every camera: opening one
    // wakes it (and the laptop's webcam) from USB sleep twice a second.
    const QDir sysfs(sysfsRoot);
    for (const QString &node : sysfs.entryList({"video*"}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
        auto read = [&](const QString &file) {
            QFile f(sysfs.filePath(node + "/" + file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
        };
        const QString driver = QFileInfo(sysfs.filePath(node + "/device/driver")).symLinkTarget().section('/', -1);
        if (read("index") == "0" && isCaptureCard(read("name"), driver))
            return "/dev/" + node;
    }
    return {};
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
        const QString path = findDevice();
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
        const int error = errno;
        setState(error == EBUSY ? "busy" : "error", QString::fromLocal8Bit(strerror(error)));
        sleepMs(1000, m_stop);
        return error != ENODEV;
    }

    auto session = std::make_shared<Session>();
    session->fd = dup(fd);
    session->maps.assign(request.count, {MAP_FAILED, 0});
    session->dmabufs.assign(request.count, -1);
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
            // The same buffer as a DMABUF, so the GPU reads it where it is.
            v4l2_exportbuffer exported{};
            exported.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            exported.index = i;
            exported.flags = O_RDONLY | O_CLOEXEC;
            if (xioctl(fd, VIDIOC_EXPBUF, &exported) == 0)
                session->dmabufs[i] = exported.fd;
            ok = data != MAP_FAILED && xioctl(fd, VIDIOC_QBUF, &buffer) == 0;
        }
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ok = ok && xioctl(fd, VIDIOC_STREAMON, &type) == 0;
    const int setupError = errno;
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
        m_statsClock.start();
        bool sawFrame = false;
        int quiet = 0;

        while (!m_stop) {
            pollfd watch{fd, POLLIN | POLLPRI, 0};
            const int ready = poll(&watch, 1, 100);
            if (ready < 0 && errno == EINTR)
                continue;
            if (watch.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                again = false;
                break;
            }
            if (ready == 0) {
                // A tenth of a second without a picture: the console is gone.
                // The card's sound stops with it and PipeWire would loop the
                // last scrap it got (a scratched-record noise), so say so now
                // for the sound to be silenced. After half a second, start
                // over, which shows "no signal" until it returns.
                setFlowing(false);
                if (++quiet >= 5)
                    break;
                continue;
            }
            quiet = 0;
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
                setFlowing(true);
                const qint64 stamp = qint64(newest.timestamp.tv_sec) * 1000000000 + qint64(newest.timestamp.tv_usec) * 1000;
                auto frame = std::make_shared<Frame>();
                frame->session = session;
                frame->index = newest.index;
                frame->width = width;
                frame->height = height;
                frame->stride = stride;
                frame->stampNs = stamp;
                deliver(std::move(frame));   // goes back to the driver once it has been replaced on screen
            } else {
                xioctl(fd, VIDIOC_QBUF, &newest);
            }
        }
    } else {
        setState("error", QString::fromLocal8Bit(strerror(setupError)));
        sleepMs(1000, m_stop);
    }

    setFlowing(false);
    session->streaming = false;
    xioctl(fd, VIDIOC_STREAMOFF, &type);
    // Let go of the last frame on screen so the buffers can be freed, and give
    // the screen a moment to release it before the device is set up again.
    setLatest(nullptr);
    emit frameReady();
    std::weak_ptr<Session> left = session;
    session.reset();
    for (int i = 0; i < 25 && !left.expired(); ++i)
        usleep(20000);
    m_lastStampNs = 0;
    return again;
}

void Capture::setFlowing(bool flowing) {
    if (m_flowing == flowing)
        return;
    m_flowing = flowing;
    emit flowingChanged(flowing);
}

void Capture::deliver(std::shared_ptr<const Frame> frame) {
    m_lastStampNs = frame->stampNs;
    setLatest(std::move(frame));
    emit frameReady();

    ++m_frames;
    if (m_statsClock.elapsed() >= 1000) {
        m_fps = m_frames * 1000.0 / m_statsClock.restart();
        m_frames = 0;
        QMetaObject::invokeMethod(this, &Capture::statsChanged, Qt::QueuedConnection);
    }
}
