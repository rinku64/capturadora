#pragma once

#include <QPointer>
#include <QQuickItem>

#include "capture.h"

// Draws the capture card's picture. The GPU reads each frame straight from the
// driver's buffer (DMABUF) and turns YUYV into colour itself, so the CPU only
// says which buffer to show. If the GPU can't read the buffer, it falls back to
// uploading it and converting in a shader of our own: same picture, more CPU.
class CaptureView : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(Capture *source READ capture WRITE setCapture NOTIFY captureChanged)
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)

public:
    explicit CaptureView(QQuickItem *parent = nullptr);

    Capture *capture() const { return m_capture; }
    void setCapture(Capture *capture);
    // "direct" (GPU reads the driver's buffer), "upload" (fallback), or empty.
    QString path() const { return m_path; }

    // Where a width×height picture goes inside the item: as big as fits, centred.
    static QRectF fit(const QSizeF &picture, const QRectF &area);

signals:
    void captureChanged();
    void pathChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;

private:
    void setPath(const QString &path);

    QPointer<Capture> m_capture;
    QString m_path;
};
