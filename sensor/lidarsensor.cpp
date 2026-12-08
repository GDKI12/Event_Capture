#include "lidarsensor.h"
#include "define.h"

LidarSensor::LidarSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, Lidar_Extention, parent)
{

}
