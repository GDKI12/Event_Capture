#include "camerasensor.h"
#include <QDir>
#include <QFileInfoList>
#include <QDebug>
CameraSensor::CameraSensor(const QString& sensorName, QObject* parent) : Sensor(sensorName, parent)
{

}

void CameraSensor::enqueue(const QString& folderPath)
{
    QDir dir(folderPath);

    QFileInfoList fiList = dir.entryInfoList({"*.raw"}, QDir::Files, QDir::Name);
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
