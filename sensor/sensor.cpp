#include "sensor.h"

#include <QDir>

Sensor::Sensor(const QString& name, const QStringList& filters, QObject* parent)
    : QObject(parent), sensorName(name), filters(filters)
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

QStringList Sensor::fileNames(const QString& folderPath) const
{
    return QDir(folderPath).entryList(filters, QDir::Files, QDir::Name);
}

void Sensor::enqueue(const QString& folderPath, const QStringList& entries)
{
    const QDir directory(folderPath);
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

