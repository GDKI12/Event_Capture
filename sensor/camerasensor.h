#ifndef CAMERASENSOR_H
#define CAMERASENSOR_H
#include "sensor.h"
#include <QImage>

class CameraSensor : public Sensor
{
public:
    CameraSensor(const QString& sensorName, QObject* parent = nullptr);

    void enqueue(const QString& folderPath) override;
    QImage readLatestFrame(const QSize& size, const QString& pixelFormat, QString& displayedPath) const;
};

#endif // CAMERASENSOR_H
