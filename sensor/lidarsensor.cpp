#include "lidarsensor.h"
#include "define.h"

LidarSensor::LidarSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void LidarSensor::enqueue(const QString& folderPath)
{
    enqueueLatestFile(folderPath, Lidar_Extention);
}
