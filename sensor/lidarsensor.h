#ifndef LIDARSENSOR_H
#define LIDARSENSOR_H
#include "sensor.h"

class LidarSensor : public Sensor
{
public:
    LidarSensor(const QString& sensorName, QObject* parent = nullptr);
    void enqueue(const QString& folderPath) override;
};

#endif // LIDARSENSOR_H
