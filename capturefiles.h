#ifndef CAPTUREFILES_H
#define CAPTUREFILES_H

#include <QList>
#include <QMap>
#include <QSize>
#include <QStringList>
#include <atomic>

struct SynchronizedFrame
{
    qint64 timestamp;
    QMap<QString, QString> files;
};

namespace CaptureFiles {
QString encodeClip(const QStringList& files, const QString& output, const QSize& size,
                   const QString& pixelFormat, int fps, const std::atomic_bool& cancelled);
QString saveScene(const QList<SynchronizedFrame>& frames, const QString& destination,
                  const QString& dispatchId, qint64 cameraBytes);
bool isSavedScene(const QString& path, const QString& dispatchId);
}

#endif
