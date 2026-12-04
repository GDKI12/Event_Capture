#include "lidarsensor.h"
#include "define.h"

LidarSensor::LidarSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void LidarSensor::enqueue(const QString& folderPath)
{
    enqueueFiles(folderPath, Lidar_Extention);
}
