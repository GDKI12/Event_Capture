#ifndef SENSORDATA_H
#define SENSORDATA_H

#include <QImage>
#include <QString>

namespace SensorData {
int cameraChannels(const QString& pixelFormat);
QImage cameraImage(const uchar* data, int width, int height, const QString& pixelFormat, QString& error);
}

#endif
