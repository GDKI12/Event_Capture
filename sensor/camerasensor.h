#ifndef CAMERASENSOR_H
#define CAMERASENSOR_H
#include "sensor.h"

class CameraSensor : public Sensor
{
public:
    CameraSensor(const QString& sensorName, QObject* parent = nullptr);

    void enqueue(const QString& folderPath) override;
};

#endif // CAMERASENSOR_H
