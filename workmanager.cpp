#include "workmanager.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

#include "define.h"
#include "missioncapture.h"
#include "sensor/camerasensor.h"
#include "sensor/lidarsensor.h"

namespace {
QFileInfo latestSession(const QString& rootPath)
{
    const QFileInfoList sessions = QDir(rootPath).entryInfoList({"Sensor_Data*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    return sessions.isEmpty() ? QFileInfo() : sessions.last();
}

QString configPath()
{
    const QString relativePath = QStringLiteral("config/config.ini");
    if (QFileInfo::exists(relativePath))
        return relativePath;
    const QString executableConfig = QDir(QCoreApplication::applicationDirPath()).filePath(CONFIG_PATH);
    return QFileInfo::exists(executableConfig) ? executableConfig : CONFIG_PATH;
}
}

WorkManager::WorkManager(QObject *parent) : QObject(parent), watcher(this), previewTimer(this)
{
    connect(&watcher, &QFileSystemWatcher::directoryChanged,
            this, &WorkManager::onFileSystemChanged);
    previewTimer.setInterval(100);
    connect(&previewTimer, &QTimer::timeout, this, &WorkManager::publishPreview);
}

void WorkManager::start()
{
    const QSettings settings(configPath(), QSettings::IniFormat);
    rootPath = settings.value("setting/root_path").toString().trimmed();
    if (!rootPath.isEmpty())
        rootPath = QFileInfo(rootPath).absoluteFilePath();
    savePath = settings.value("setting/save_path").toString().trimmed();
    if (!savePath.isEmpty())
        savePath = QFileInfo(savePath).absoluteFilePath();

    QStringList camNameList = settings.value("setting/cam_list").toStringList();
    camNameList.removeAll(QString());
    camNameList.removeAll(QStringLiteral("lidar"));
    camNameList.removeDuplicates();

    rawSize = QSize(settings.value("raw/width", 2048).toInt(), settings.value("raw/height", 1536).toInt());
    rawFormat = settings.value("raw/pixel_format", "bayer_rggb8").toString().trimmed().toLower();

    for (const QString& camName : camNameList) {
        CameraSensor* camera = new CameraSensor(camName, this);
        cameras.insert(camName, camera);
        connectedSensor.insert(camName, camera);
    }

    connectedSensor["lidar"] = new LidarSensor("lidar", this);
    emit cameraNamesChanged(camNameList);

    QStringList vlmCameras;
    const QStringList configuredVlmCameras = settings.value("setting/vlm_cam_list").toStringList();
    for (const QString& name : configuredVlmCameras) {
        if (cameras.contains(name) && !vlmCameras.contains(name))
            vlmCameras.append(name);
        else if (!name.isEmpty() && !cameras.contains(name))
            emit logMessage(tr("[WARN] vlm_cam_list에서 설정되지 않은 카메라를 제외합니다: %1").arg(name));
    }
    const QString configFile = QFileInfo(settings.fileName()).absoluteFilePath();
    QStringList archiveSensors = camNameList;
    archiveSensors.append(QStringLiteral("lidar"));
    missionCapture = new MissionCapture(configFile, savePath, vlmCameras, archiveSensors, rawSize, rawFormat, this);
    connect(missionCapture, &MissionCapture::logMessage, this, &WorkManager::logMessage);
    connect(missionCapture, &MissionCapture::statusChanged, this, &WorkManager::missionStatusChanged);
    connect(missionCapture, &MissionCapture::progressChanged, this, &WorkManager::missionProgressChanged);
    connect(missionCapture, &MissionCapture::completionRequested, this, &WorkManager::missionCompletionRequested);
    connect(missionCapture, &MissionCapture::manualSaveAvailable, this, &WorkManager::manualSaveAvailable);
    QTimer* missionTimer = new QTimer(this);
    connect(missionTimer, &QTimer::timeout, this, [this] { missionCapture->poll(currDir, connectedSensor); });
    missionTimer->start(200);
    emit configurationLoaded(configFile);

    if (rootPath.isEmpty())
    {
        emit logMessage(tr("[WARN] 설정 파일(%1)에 setting/root_path가 비어 있습니다.").arg(settings.fileName()));
        return;
    }

    watchDirectory(rootPath);
    const QFileInfo session = latestSession(rootPath);
    if (!session.exists()) {
        emit logMessage(tr("[INFO] 센서 데이터 폴더 대기 중 · %1").arg(rootPath));
        return;
    }

    addToWatcher(session.absoluteFilePath());
}

void WorkManager::acceptMission(const QJsonObject& mission)
{
    missionCapture->acceptMission(mission);
}

void WorkManager::setPrompts(const QJsonObject& prompts)
{
    missionCapture->setPrompts(prompts);
}

void WorkManager::startManualSave(qint64 clickedAt)
{
    missionCapture->startManualSave(clickedAt);
}

void WorkManager::selectCamera(const QString& name)
{
    selectedCamera = cameras.value(name);
    displayedPath.clear();
    if (selectedCamera) {
        previewTimer.start();
        publishPreview();
    } else {
        previewTimer.stop();
    }
}

void WorkManager::acknowledgeFrame()
{
    framePending = false;
}

void WorkManager::publishPreview()
{
    if (!selectedCamera || framePending)
        return;

    const QImage image = selectedCamera->readLatestFrame(rawSize, rawFormat, displayedPath);
    if (!image.isNull()) {
        framePending = true;
        emit frameReady(selectedCamera->getSensorName(), image);
    }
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
        for (Sensor* sensor : connectedSensor)
            sensor->clearFiles();
        currDir = path;
    }

    watchDirectory(path);

    const QDir dir(path);
    for (QHash<QString, Sensor*>::const_iterator sensor = connectedSensor.cbegin(); sensor != connectedSensor.cend(); ++sensor) {
        const QString sensorPath = dir.filePath(sensor.key());
        if (!QFileInfo(sensorPath).isDir())
            continue;
        watchDirectory(sensorPath);
        sensor.value()->enqueue(sensorPath);
    }
}

void WorkManager::watchDirectory(const QString& path)
{
    if (watcher.directories().contains(path))
        return;

    if (QFileInfo(path).isDir() && watcher.addPath(path))
        emit logMessage(tr("[INFO] 폴더 감시 시작 · %1").arg(path));
    else
        emit logMessage(tr("[WARN] 폴더를 감시할 수 없습니다 · %1").arg(path));
}

void WorkManager::onFileSystemChanged(const QString& path)
{
    // 새로운 세션으로
    if (path == rootPath)
    {
        const QFileInfo session = latestSession(path);
        if (session.exists() && session.absoluteFilePath() != currDir)
            addToWatcher(session.absoluteFilePath());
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
