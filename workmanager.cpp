#include "workmanager.h"

#include <QSettings>
#include <QDebug>
#include <QDir>
#include <QFileInfoList>
#include <qdatetime.h>
#include <sensor/camerasensor.h>
#include <sensor/lidarsensor.h>

WorkManager::WorkManager(QObject *parent) : QObject(parent)
{
    init();
}

void WorkManager::init()
{
    // 설정값들 초기화
    QSettings settings(CONFIG_PATH, QSettings::IniFormat);
    rootPath = settings.value("setting/root_path").toString();
    savePath = settings.value("setting/save_path").toString();
    camNameList = settings.value("setting/cam_list").toStringList();
    saveDataTime = settings.value("setting/save_data_time").toInt();
    // end

    // 연결된 센서들 인스턴스 생성
    for(const QString& camName : camNameList)
    {
        connectedSensor[camName] = new CameraSensor(camName, this);
    }

    connectedSensor["lidar"] = new LidarSensor("lidar", this);
    // end


    // 현재 작업중인 폴더 획득
    QDir dir(rootPath);
    QFileInfoList fiList = dir.entryInfoList({"Sensor_Data*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    if(fiList.isEmpty())
    {
        qDebug() << "센서 데이터가 존재하지 않습니다.";
        return;
    }

    QFileInfo fi = fiList.last();
    QString sensorPath = fi.absoluteFilePath();


    QDir lidarDir(sensorPath + "/lidar");
    QFileInfoList lidarFiList = lidarDir.entryInfoList({"*.raw"}, QDir::Files);

    if(lidarFiList.size() < saveDataTime)
        currDir = sensorPath;
    else
        currDir = QString();

    if(!currDir.isEmpty())
    {
        qDebug() << "[INFO] add to watchr - " + fi.absoluteFilePath();
        addToWatcher(currDir);
    }

    // end

}

void WorkManager::addToWatcher(const QString& path)
{
    if(camNameList.isEmpty())
        return;

    QString lidarPath = path + "/lidar";
    if(!watcher.directories().contains(lidarPath))
    {
        qDebug() << "[INFO] add to watchr - " + lidarPath;
        watcher.addPath(lidarPath);
    }

    for(const QString& camName : camNameList)
    {
        QString camPath = path + "/" + camName;

        if(!watcher.directories().contains(camPath))
        {
            qDebug() << "[INFO] add to watchr - " + camPath;
            watcher.addPath(camPath);
        }
    }

}

void WorkManager::onFileSystemChanged(const QString& path)
{
    QFileInfo fi(path);
    QString folderName = fi.baseName();
    QDir dir(path);
    QString baseName = fi.baseName();

    if(path == rootPath)
    {
        QFileInfoList fiList = dir.entryInfoList({"Sensor_Data*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        QFileInfo fi = fiList.last();

        qDebug() << "[INFO] add to watchr - " + fi.absoluteFilePath();
        addToWatcher(fi.absoluteFilePath());


    }else if(path != rootPath && folderName.startsWith("cam"))
    {
        connectedSensor[baseName]->enqueue(fi.absolutePath());
    }else if(path != rootPath && folderName == "lidar")
    {
        connectedSensor["lidar"]->enqueue(fi.absolutePath());
    }
}
