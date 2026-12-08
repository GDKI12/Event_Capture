#ifndef LIDARSENSOR_H
#define LIDARSENSOR_H
#include "sensor.h"

class LidarSensor : public Sensor
{
public:
    LidarSensor(const QString& sensorName, QObject* parent = nullptr);
};

#endif // LIDARSENSOR_H
