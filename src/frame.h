#pragma once

#include <QtGlobal>

#include <atomic>
#include <memory>
#include <vector>

// The driver's buffers for one streaming session. Each buffer is mapped for
// the CPU (the fallback path) and exported as a DMABUF so the GPU can read it
// in place. The buffers are freed only when no frame on screen still uses them.
struct Session {
    Session();
    ~Session();
    void requeue(unsigned index);

    int fd = -1;
    quint64 serial = 0;                       // tells sessions apart in the GPU's cache
    std::vector<std::pair<void *, size_t>> maps;
    std::vector<int> dmabufs;                  // -1 where the driver couldn't export
    std::atomic<bool> streaming{false};
};

// One captured picture, still in the driver's buffer. When the last holder
// lets go, the buffer goes back to the driver to be filled again.
struct Frame {
    std::shared_ptr<Session> session;
    unsigned index = 0;
    int width = 0, height = 0, stride = 0;
    qint64 stampNs = 0;                        // when the card captured it (CLOCK_MONOTONIC)

    const uchar *data() const { return static_cast<const uchar *>(session->maps[index].first); }
    int dmabuf() const { return session->dmabufs[index]; }
    ~Frame() { session->requeue(index); }
};
