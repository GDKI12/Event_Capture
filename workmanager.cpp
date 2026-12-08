#include "workmanager.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

#include "define.h"
#include "missioncapture.h"
#include "sensor/camerasensor.h"
#include "sensor/lidarsensor.h"

namespace {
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

    if (rootPath.isEmpty()) {
        emit logMessage(tr("[WARN] 설정 파일(%1)에 setting/root_path가 비어 있습니다.").arg(settings.fileName()));
    } else {
        watchDirectory(rootPath);
        refreshSessions(true);
        emit logMessage(tr("[INFO] 새 센서 파일 대기 중 · %1").arg(rootPath));
    }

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

void WorkManager::refreshSessions(bool starting)
{
    const QDir root(rootPath);
    const QFileInfoList entries = root.entryInfoList({"Sensor_Data*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QSet<QString> found;
    for (const QFileInfo& entry : entries)
        found.insert(entry.absoluteFilePath());

    const QSet<QString> removed = sessions - found;
    for (const QString& sessionPath : removed) {
        refreshSensorDirectories(sessionPath);
        if (currDir == sessionPath)
            setCurrentSession(QString());
    }
    const QSet<QString> previous = sessions;
    sessions = found;
    for (const QFileInfo& entry : entries) {
        const QString sessionPath = entry.absoluteFilePath();
        if (!previous.contains(sessionPath)) {
            watchDirectory(sessionPath);
            refreshSensorDirectories(sessionPath, starting);
        }
    }
}

void WorkManager::refreshSensorDirectories(const QString& sessionPath, bool starting)
{
    const QDir directory(sessionPath);
    for (QHash<QString, Sensor*>::const_iterator sensor = connectedSensor.cbegin(); sensor != connectedSensor.cend(); ++sensor) {
        const QString path = directory.filePath(sensor.key());
        if (!QFileInfo(path).isDir()) {
            if (sensorDirectories.remove(path) && currDir == sessionPath)
                sensor.value()->clearFiles();
            continue;
        }
        if (!sensorDirectories.contains(path)) {
            watchDirectory(path);
            if (starting) {
                const QStringList names = sensor.value()->fileNames(path);
                sensorDirectories[path].filesAtStartup = QSet<QString>(names.cbegin(), names.cend());
            } else {
                refreshSensorFiles(path, sessionPath, *sensor.value());
            }
        }
    }
}

void WorkManager::refreshSensorFiles(const QString& path, const QString& sessionPath, Sensor& sensor)
{
    SensorDirectory& directory = sensorDirectories[path];
    const QStringList entries = sensor.fileNames(path);
    const QSet<QString> previous(directory.newFiles.cbegin(), directory.newFiles.cend());
    QStringList newFiles;
    bool added = false;
    for (const QString& name : entries) {
        if (!directory.filesAtStartup.contains(name)) {
            newFiles.append(name);
            added |= !previous.contains(name);
        }
    }
    if (directory.newFiles == newFiles)
        return;
    directory.newFiles = newFiles;
    if (added && currDir != sessionPath)
        setCurrentSession(sessionPath);
    else if (currDir == sessionPath)
        sensor.enqueue(path, directory.newFiles);
}

void WorkManager::setCurrentSession(const QString& path)
{
    currDir = path;
    displayedPath.clear();
    const QDir directory(path);
    for (QHash<QString, Sensor*>::const_iterator sensor = connectedSensor.cbegin(); sensor != connectedSensor.cend(); ++sensor) {
        const QString sensorPath = directory.filePath(sensor.key());
        const QHash<QString, SensorDirectory>::const_iterator files = sensorDirectories.constFind(sensorPath);
        if (path.isEmpty() || files == sensorDirectories.cend())
            sensor.value()->clearFiles();
        else
            sensor.value()->enqueue(sensorPath, files->newFiles);
    }
    if (!path.isEmpty())
        emit logMessage(tr("[INFO] 현재 센서 폴더 · %1").arg(path));
}

void WorkManager::watchDirectory(const QString& path)
{
    if (watcher.directories().contains(path))
        return;

    if (!QFileInfo(path).isDir() || !watcher.addPath(path))
        emit logMessage(tr("[WARN] 폴더를 감시할 수 없습니다 · %1").arg(path));
}

void WorkManager::onFileSystemChanged(const QString& path)
{
    if (path == rootPath) {
        refreshSessions();
        return;
    }

    const QFileInfo directory(path);
    if (sessions.contains(path)) {
        refreshSensorDirectories(path);
        return;
    }

    const QString sessionPath = directory.absolutePath();
    if (sessions.contains(sessionPath) && sensorDirectories.contains(path)) {
        if (Sensor* sensor = connectedSensor.value(directory.fileName()))
            refreshSensorFiles(path, sessionPath, *sensor);
    }
}
