#include "lidarsensor.h"

#include <QDir>
#include <QFileInfoList>
#include <QDebug>
LidarSensor::LidarSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void LidarSensor::enqueue(const QString& folderPath)
{
    QDir dir(folderPath);

    QFileInfoList fiList = dir.entryInfoList({"*.bin"}, QDir::Files, QDir::Name);
    QFileInfo fi = fiList.last();

    if(files.size() == 300)
        files.pop_back();

    if(files.isEmpty())
    {
        qDebug() << "lidar file enqueued (" + fi.absoluteFilePath() + ")";
        files.enqueue(fi.absoluteFilePath());
    }
    else
    {
        if(files.contains(fi.absoluteFilePath()))
            return;

        QString lastFileName = files.last().split('/')[-1];
        int prevTimestamp = lastFileName.toInt();

        QString currFileName = fi.baseName();
        int currTimestamp = currFileName.toInt();

        if(currTimestamp - prevTimestamp == 0)
        {

            qDebug() << "lidar file enqueued (" + fi.absoluteFilePath() + ")";
            files.enqueue(fi.absoluteFilePath());
        }
    }
}
