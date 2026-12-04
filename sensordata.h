#ifndef SENSORDATA_H
#define SENSORDATA_H

#include <QImage>
#include <QString>

namespace SensorData {
int cameraChannels(const QString& pixelFormat);
qint64 rawFrameBytes(const QSize& size, const QString& pixelFormat);
QImage readRawImage(const QString& path, const QSize& size, const QString& pixelFormat, QString& error);
QImage cameraImage(const uchar* data, int width, int height, const QString& pixelFormat, QString& error);
}

#endif
