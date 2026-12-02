#include "sensor.h"

#include <QDir>
#include <QFileInfoList>

Sensor::Sensor(QString sensorName, QObject *parent) : QObject(parent), sensorName(sensorName)
{

}

QString Sensor::getSensorName(){return sensorName;}

