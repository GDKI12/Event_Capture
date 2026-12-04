#include "camerasensor.h"
#include "sensordata.h"

#include <QFile>
#include <limits>

CameraSensor::CameraSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void CameraSensor::enqueue(const QString& folderPath)
{
    enqueueLatestFile(folderPath, {"*.raw"});
}

QImage CameraSensor::readLatestFrame(const QSize& size, const QString& pixelFormat, QString& displayedPath) const
{
    const int channels = SensorData::cameraChannels(pixelFormat);
    if (size.isEmpty() || channels == 0)
        return {};

    const quint64 byteCount = quint64(size.width()) * size.height() * channels;
    if (byteCount > std::numeric_limits<int>::max())
        return {};

    const qint64 expectedBytes = qint64(byteCount);
    for (QQueue<QString>::const_reverse_iterator path = files.crbegin();
         path != files.crend() && *path != displayedPath; ++path) {
        QFile file(*path);
        if (!file.open(QIODevice::ReadOnly) || file.size() != expectedBytes)
            continue;

        const QByteArray bytes = file.read(expectedBytes);
        if (bytes.size() != expectedBytes)
            continue;

        QString error;
        const QImage image = SensorData::cameraImage(reinterpret_cast<const uchar*>(bytes.constData()),
                                                     size.width(), size.height(), pixelFormat, error);
        if (!image.isNull()) {
            displayedPath = *path;
            return image;
        }
    }
    return {};
}
