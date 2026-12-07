#include "missioncapture.h"
#include "missionlogic.h"
#include "sensordata.h"
#include "sensor/sensor.h"
#include "vlmcontroller.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QtConcurrentRun>

namespace {
using FileMap = QMap<qint64, QString>;

constexpr qint64 timestampGroupWidthMs = 100;
constexpr int clipFramesPerSecond = 1000 / timestampGroupWidthMs;

qint64 timestampGroup(qint64 timestamp)
{
    // The last two digits of the millisecond filename identify the position inside its group.
    return timestamp / timestampGroupWidthMs;
}

QString cameraFileInGroup(const FileMap& files, qint64 group, qint64 rawBytes)
{
    FileMap::const_iterator file = files.lowerBound(group * timestampGroupWidthMs);
    while (file != files.cend() && timestampGroup(file.key()) == group) {
        if (QFileInfo(file.value()).size() == rawBytes)
            return file.value();
        ++file;
    }
    return {};
}

}

MissionCapture::MissionCapture(const QString& configPath, const QString& savePath, const QStringList& vlmCameras,
                               const QStringList& archiveSensors, const QSize& rawSize, const QString& rawFormat,
                               QObject* parent)
    : QObject(parent), savePath(savePath),
      templatePath(QFileInfo(configPath).dir().filePath("prompt.json")), vlmCameras(vlmCameras),
      archiveSensors(archiveSensors),
      rawSize(rawSize), rawFormat(rawFormat), rawBytes(SensorData::rawFrameBytes(rawSize, rawFormat))
{
    for (const QString& camera : vlmCameras) {
        VLMController* controller = new VLMController(this);
        controller->configure(configPath);
        controllers.insert(camera, controller);
        connect(controller, &VLMController::logMessage, this, &MissionCapture::logMessage);
        connect(controller, &VLMController::finished, this, [this, camera](const QString&, const QString& answer, double) {
            QString reason;
            const bool matched = MissionLogic::matches(mission, answer, reason);
            inferenceFinished(camera, matched, reason);
        });
        connect(controller, &VLMController::failed, this, [this, camera](const QString& error) {
            inferenceFinished(camera, false, error);
        });
    }
}

void MissionCapture::acceptMission(const QJsonObject& value)
{
    if (value == mission)
        return;
    prompt.clear();
    finishBatch();
    mission = value;
    dispatchId = mission.value("dispatchId").toString().trimmed();
    lastLidarTimestamp = 0;
    savedScenes = 0;
    targetScenes = 0;
    pendingScenes.clear();
    emit progressChanged(0, 0);
    if (mission.isEmpty())
        return;
    emit statusChanged(tr("미션 프롬프트 준비 중"));
    prepareMission();
}

void MissionCapture::setPrompts(const QJsonObject& value)
{
    prompts = value;
    promptsReceived = true;
    prepareMission();
}

void MissionCapture::prepareMission()
{
    if (mission.isEmpty() || !prompt.isEmpty() || stage == Stage::Complete)
        return;

    const QJsonObject volume = mission.value("volume").toObject();
    if (dispatchId.isEmpty() || savePath.isEmpty()) {
        failMission(tr("미션 ID와 저장 경로를 확인하세요."));
        return;
    }

    const QJsonObject storage = mission.value("storageTarget").toObject();
    const QJsonArray scenes = storage.value("scenes").toArray();
    targetScenes = volume.value("targetSceneCount").toInt(scenes.size());
    if (targetScenes < 1 || scenes.size() < targetScenes) {
        failMission(tr("목표 장면 수와 미션 저장 목록을 확인하세요."));
        return;
    }

    savedScenes = 0;
    pendingScenes.clear();
    QString error;
    QSet<QString> destinations;
    for (int index = 0; index < targetScenes; ++index) {
        const QString destination = MissionLogic::scenePath(savePath, storage, index, error);
        if (destination.isEmpty() || destinations.contains(destination)) {
            failMission(error.isEmpty() ? tr("미션의 장면 저장 경로가 중복됩니다.") : error);
            return;
        }
        destinations.insert(destination);
        if (CaptureFiles::isSavedScene(destination, dispatchId))
            ++savedScenes;
        else if (QFileInfo::exists(destination)) {
            failMission(tr("사용 중인 장면 경로: %1").arg(destination));
            return;
        } else {
            pendingScenes.append(destination);
        }
    }
    emit progressChanged(savedScenes, targetScenes);
    if (savedScenes == targetScenes) {
        requestMissionCompletion();
        return;
    }
    if (!promptsReceived)
        return;

    const qint64 frames = qint64(volume.value("clipLengthSec").toInt()) * clipFramesPerSecond;
    if (rawBytes == 0 || vlmCameras.isEmpty() || frames <= 0 || frames > Sensor::queueCapacity()) {
        failMission(tr("RAW 형식, 추론 카메라 또는 클립 길이를 확인하세요."));
        return;
    }
    requiredFrames = int(frames);
    prompt = MissionLogic::createPrompt(mission, prompts, templatePath, error);
    if (prompt.isEmpty()) {
        failMission(error);
        return;
    }
    emit statusChanged(tr("LiDAR 기준 센서 묶음 %1개 대기 중").arg(requiredFrames));
}

void MissionCapture::poll(const QString& sessionPath, const QHash<QString, Sensor*>& sensors)
{
    if (sessionPath.isEmpty() || prompt.isEmpty() || stage != Stage::WaitingForFrames)
        return;

    if (currentSession != sessionPath) {
        currentSession = sessionPath;
        lastLidarTimestamp = 0;
    }
    clip = findClip(sensors);
    if (clip.isEmpty())
        return;
    lastLidarTimestamp = clip.last().timestamp;
    encodeClips();
}

QList<SynchronizedFrame> MissionCapture::findClip(const QHash<QString, Sensor*>& sensors) const
{
    const Sensor* lidarSensor = sensors.value(QStringLiteral("lidar"));
    if (!lidarSensor)
        return {};
    for (const QString& name : archiveSensors) {
        const Sensor* sensor = sensors.value(name);
        if (!sensor || sensor->queuedFiles().size() < requiredFrames)
            return {};
    }

    const FileMap& reference = lidarSensor->queuedFiles();
    qint64 lastGroup = lastLidarTimestamp > 0 ? timestampGroup(lastLidarTimestamp) : -1;
    QList<SynchronizedFrame> result;
    for (FileMap::const_iterator lidar = reference.upperBound(lastLidarTimestamp); lidar != reference.cend(); ++lidar) {
        const qint64 group = timestampGroup(lidar.key());
        if (group == lastGroup || QFileInfo(lidar.value()).size() <= 0)
            continue;
        lastGroup = group;

        SynchronizedFrame frame{lidar.key(), {{QStringLiteral("lidar"), lidar.value()}}};
        for (const QString& name : archiveSensors) {
            if (name == "lidar")
                continue;
            const QString path = cameraFileInGroup(sensors.value(name)->queuedFiles(), group, rawBytes);
            if (path.isEmpty())
                break;
            frame.files.insert(name, path);
        }
        if (frame.files.size() != archiveSensors.size())
            continue;

        result.append(frame);
        if (result.size() == requiredFrames)
            return result;
    }
    return {};
}

void MissionCapture::encodeClips()
{
    if (!QDir().mkpath(savePath)) {
        failMission(tr("임시 영상 저장 경로를 만들 수 없습니다: %1").arg(savePath));
        return;
    }
    temporaryClips.reset(new QTemporaryDir(QDir(savePath).filePath(".vlm-XXXXXX")));
    if (!temporaryClips->isValid()) {
        failMission(temporaryClips->errorString());
        return;
    }
    stage = Stage::Encoding;
    emit statusChanged(tr("%1개 카메라의 임시 영상 생성 중").arg(vlmCameras.size()));
    pending.clear();
    for (const QString& camera : vlmCameras)
        pending.insert(camera);

    const quint64 batch = generation;
    const QSize size = rawSize;
    const QString format = rawFormat;
    const QSharedPointer<QTemporaryDir> directory = temporaryClips;
    for (int cameraIndex = 0; cameraIndex < vlmCameras.size(); ++cameraIndex) {
        const QString camera = vlmCameras.at(cameraIndex);
        const QString filename = QStringLiteral("camera-%1.mp4").arg(cameraIndex);
        const QString output = QDir(directory->path()).filePath(filename);
        QStringList paths;
        for (const SynchronizedFrame& frame : clip)
            paths.append(frame.files.value(camera));

        QFutureWatcher<QString>* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, batch, camera, output] {
            const QString error = watcher->result();
            watcher->deleteLater();
            if (batch != generation)
                return;
            pending.remove(camera);
            if (error.isEmpty())
                videos.insert(camera, output);
            else
                emit logMessage(tr("[WARN] %1 · %2").arg(camera, error));
            if (pending.isEmpty())
                beginInference();
        });
        watcher->setFuture(QtConcurrent::run([directory, filename, paths, size, format] {
            return CaptureFiles::encodeClip(paths, QDir(directory->path()).filePath(filename), size, format, clipFramesPerSecond);
        }));
    }
}

void MissionCapture::beginInference()
{
    if (videos.size() != vlmCameras.size()) {
        emit logMessage(tr("[WARN] 모든 추론용 영상을 만들지 못해 다음 클립으로 진행합니다."));
        finishBatch();
        return;
    }
    stage = Stage::Inferring;
    emit statusChanged(tr("VLM 추론 중"));
    for (const QString& camera : vlmCameras)
        pending.insert(camera);
    for (const QString& camera : vlmCameras)
        controllers.value(camera)->isVLMAlive(videos.value(camera), prompt);
}

void MissionCapture::inferenceFinished(const QString& camera, bool matched, const QString& message)
{
    if (stage != Stage::Inferring || !pending.remove(camera))
        return;

    if (matched) {
        emit logMessage(tr("[INFO] %1 · 미션 조건 일치").arg(camera));
        for (VLMController* controller : controllers)
            controller->cancel();
        pending.clear();
        saveMatchedScene();
    } else {
        emit logMessage(tr("[INFO] %1 · %2").arg(camera, message));
        if (pending.isEmpty())
            finishBatch();
    }
}

void MissionCapture::saveMatchedScene()
{
    stage = Stage::Saving;
    emit statusChanged(tr("동기화된 원본 파일 저장 중"));
    const QList<SynchronizedFrame> frames = clip;
    const QString destination = pendingScenes.first();
    const QString id = dispatchId;
    const qint64 frameBytes = rawBytes;
    const quint64 batch = generation;
    QFutureWatcher<QString>* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, destination, batch] {
        const QString error = watcher->result();
        watcher->deleteLater();
        if (batch != generation)
            return;
        if (!error.isEmpty()) {
            failMission(error);
            return;
        }
        pendingScenes.removeFirst();
        ++savedScenes;
        emit progressChanged(savedScenes, targetScenes);
        emit logMessage(tr("[INFO] 동기화 장면 저장 완료 · %1").arg(destination));
        finishBatch();
    });
    watcher->setFuture(QtConcurrent::run([frames, destination, id, frameBytes] {
        return CaptureFiles::saveScene(frames, destination, id, frameBytes);
    }));
}

void MissionCapture::finishBatch()
{
    ++generation;
    for (VLMController* controller : controllers)
        controller->cancel();
    temporaryClips.clear();
    pending.clear();
    videos.clear();
    clip.clear();
    stage = Stage::WaitingForFrames;
    if (!prompt.isEmpty()) {
        if (savedScenes == targetScenes) {
            requestMissionCompletion();
        } else {
            emit statusChanged(tr("다음 클립의 LiDAR 기준 센서 묶음 %1개 대기 중").arg(requiredFrames));
        }
    }
}

void MissionCapture::requestMissionCompletion()
{
    stage = Stage::Complete;
    emit statusChanged(tr("목표 장면 저장 완료 · 서버 확인 대기 중"));
    emit completionRequested(dispatchId);
}

void MissionCapture::failMission(const QString& reason)
{
    prompt.clear();
    finishBatch();
    stage = Stage::Complete;
    emit statusChanged(reason);
    emit logMessage(tr("[ERROR] 미션 수집 중지 · %1").arg(reason));
}
