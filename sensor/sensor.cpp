#include "sensor.h"

#include <QDir>

Sensor::Sensor(QString sensorName, QObject *parent) : QObject(parent), sensorName(sensorName)
{

}

QString Sensor::getSensorName(){return sensorName;}

const QMap<qint64, QString>& Sensor::queuedFiles() const
{
    return timestampedFiles;
}

void Sensor::clearFiles()
{
    files.clear();
    timestampedFiles.clear();
}

void Sensor::enqueueFiles(const QString& folderPath, const QStringList& filters)
{
    const QDir directory(folderPath);
    const QStringList entries = directory.entryList(filters, QDir::Files, QDir::Name);
    clearFiles();
    for (int index = qMax(0, entries.size() - queueCapacity()); index < entries.size(); ++index) {
        const QString& name = entries.at(index);
        const QString path = directory.absoluteFilePath(name);
        files.enqueue(path);

        bool valid = false;
        const qint64 timestamp = name.left(name.lastIndexOf('.')).toLongLong(&valid);
        if (valid && timestamp > 0)
            timestampedFiles.insert(timestamp, path);
    }
}

