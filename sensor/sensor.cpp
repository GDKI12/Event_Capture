#include "sensor.h"

#include <QDebug>
#include <QDir>
#include <QFileInfoList>

Sensor::Sensor(QString sensorName, QObject *parent) : QObject(parent), sensorName(sensorName)
{

}

QString Sensor::getSensorName(){return sensorName;}

void Sensor::enqueueLatestFile(const QString& folderPath, const QStringList& filter)
{
    const QDir dir(folderPath);
    const QFileInfoList entries = dir.entryInfoList({filter}, QDir::Files, QDir::Name);
    if (entries.isEmpty())
        return;

    const QString filePath = entries.last().absoluteFilePath();
    if (files.contains(filePath))
        return;

    if (files.size() == 3000)
        files.dequeue();

    files.enqueue(filePath);
    qDebug() << sensorName << "file enqueued" << filePath;
}

