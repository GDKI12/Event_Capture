#include "camerasensor.h"

CameraSensor::CameraSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void CameraSensor::enqueue(const QString& folderPath)
{
    enqueueLatestFile(folderPath, {"*.raw"});
}
