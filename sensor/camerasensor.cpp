#include "camerasensor.h"
#include "sensordata.h"

CameraSensor::CameraSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void CameraSensor::enqueue(const QString& folderPath)
{
    enqueueFiles(folderPath, {"*.raw"});
}

QImage CameraSensor::readLatestFrame(const QSize& size, const QString& pixelFormat, QString& displayedPath) const
{
    for (QQueue<QString>::const_reverse_iterator path = files.crbegin();
         path != files.crend() && *path != displayedPath; ++path) {
        QString error;
        const QImage image = SensorData::readRawImage(*path, size, pixelFormat, error);
        if (!image.isNull()) {
            displayedPath = *path;
            return image;
        }
    }
    return {};
}
