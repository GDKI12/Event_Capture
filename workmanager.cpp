#include "workmanager.h"

#include <QSettings>
#include <QDebug>
#include <QDir>
#include <QFileInfoList>
#include <qdatetime.h>
#include <sensor/camerasensor.h>
#include <sensor/lidarsensor.h>

#include "define.h"

WorkManager::WorkManager(QObject *parent) : QObject(parent)
{
    connect(&watcher, &QFileSystemWatcher::directoryChanged,
            this, &WorkManager::onFileSystemChanged);
    init();
}

void WorkManager::init()
{
    // 설정값들 초기화
    QSettings settings(CONFIG_PATH, QSettings::IniFormat);
    rootPath = settings.value("setting/root_path").toString();
    if (!rootPath.isEmpty())
        rootPath = QDir(rootPath).absolutePath();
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


    if (rootPath.isEmpty())
    {
        qWarning() << "[WARN] setting/root_path is empty";
        return;
    }

    watchDirectory(rootPath);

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
    QFileInfoList lidarFiList = lidarDir.entryInfoList(Lidar_Extention, QDir::Files);

    if (saveDataTime <= 0 || lidarFiList.size() < saveDataTime)
        addToWatcher(sensorPath);

    // end

}

void WorkManager::addToWatcher(const QString& path)
{
    if (currDir != path)
    {
        const QStringList watchedPaths = watcher.directories();
        for (const QString& watchedPath : watchedPaths)
        {
            if (watchedPath != rootPath)
                watcher.removePath(watchedPath);
        }
        currDir = path;
    }

    watchDirectory(path);
    const QDir dir(path);
    for (auto sensor = connectedSensor.cbegin(); sensor != connectedSensor.cend(); ++sensor)
        watchDirectory(dir.filePath(sensor.key()));
}

void WorkManager::watchDirectory(const QString& path)
{
    if (watcher.directories().contains(path))
        return;

    if (QFileInfo(path).isDir() && watcher.addPath(path))
        qDebug() << "[INFO] Watching directory" << path;
    else
        qWarning() << "[WARN] Failed to watch directory" << path;
}

void WorkManager::onFileSystemChanged(const QString& path)
{
    if (path == rootPath)
    {
        const QDir dir(path);
        const QFileInfoList sessions = dir.entryInfoList({"Sensor_Data*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        if (!sessions.isEmpty() && sessions.last().absoluteFilePath() != currDir)
            addToWatcher(sessions.last().absoluteFilePath());
        return;
    }

    const QFileInfo directory(path);
    if (path == currDir)
    {
        if (directory.isDir())
            addToWatcher(path);
        return;
    }

    if (!directory.isDir() || directory.absolutePath() != currDir)
        return;

    if (Sensor* sensor = connectedSensor.value(directory.fileName()))
        sensor->enqueue(path);
}
