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

QString cameraFileInGroup(const FileMap& files, qint64 group, qint64 minimumTimestamp, qint64 rawBytes)
{
    FileMap::const_iterator file = files.lowerBound(qMax(group * timestampGroupWidthMs, minimumTimestamp));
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
    clearBatch();
    mission = value;
    dispatchId = mission.value("dispatchId").toString().trimmed();
    lastLidarTimestamps.clear();
    savedScenes = 0;
    targetScenes = 0;
    requiredFrames = 0;
    pendingScenes.clear();
    setStage(Stage::WaitingForFrames);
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
    preparePrompt();
}

void MissionCapture::prepareMission()
{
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
    const qint64 frames = qint64(volume.value("clipLengthSec").toInt()) * clipFramesPerSecond;
    if (rawBytes == 0 || archiveSensors.size() < 2 || frames <= 0 || frames > Sensor::queueCapacity()) {
        failMission(tr("RAW 형식, 저장 카메라 또는 클립 길이를 확인하세요."));
        return;
    }
    requiredFrames = int(frames);
    emit manualSaveAvailable(canStartManualSave());
    preparePrompt();
}

void MissionCapture::preparePrompt()
{
    if (!promptsReceived || requiredFrames == 0 || !prompt.isEmpty() || stage == Stage::Complete)
        return;

    QString error;
    if (vlmCameras.isEmpty())
        error = tr("추론 카메라가 설정되지 않았습니다.");
    else
        prompt = MissionLogic::createPrompt(mission, prompts, templatePath, error);

    if (prompt.isEmpty()) {
        emit logMessage(tr("[WARN] 자동 추론 준비 실패 · %1").arg(error));
        if (stage == Stage::WaitingForFrames)
            emit statusChanged(tr("수동 저장 가능 · %1").arg(error));
    } else if (stage == Stage::WaitingForFrames) {
        emit statusChanged(tr("LiDAR 기준 센서 묶음 %1개 대기 중").arg(requiredFrames));
    }
}

bool MissionCapture::canStartManualSave() const
{
    return requiredFrames > 0 && !pendingScenes.isEmpty()
        && (stage == Stage::WaitingForFrames || stage == Stage::Encoding || stage == Stage::Inferring);
}

void MissionCapture::setStage(Stage value)
{
    stage = value;
    emit manualSaveAvailable(canStartManualSave());
}

void MissionCapture::startManualSave(qint64 clickedAt)
{
    if (!canStartManualSave() || clickedAt <= 0) {
        emit manualSaveAvailable(canStartManualSave());
        return;
    }
    if (stage == Stage::Encoding || stage == Stage::Inferring)
        emit logMessage(tr("[INFO] 수동 저장을 시작하여 진행 중인 자동 작업을 취소합니다."));
    clearBatch();
    manualStartTimestamp = clickedAt;
    setStage(Stage::CollectingManual);
    emit statusChanged(tr("수동 저장 수집 중 · 0 / %1묶음").arg(requiredFrames));
}

void MissionCapture::poll(const QString& sessionPath, const QHash<QString, Sensor*>& sensors)
{
    if (sessionPath.isEmpty())
        return;

    if (stage == Stage::CollectingManual) {
        const qint64 afterLidar = clip.isEmpty() ? 0 : clip.last().timestamp;
        const QList<SynchronizedFrame> frames = findFrames(sensors, afterLidar, manualStartTimestamp,
                                                          requiredFrames - clip.size());
        if (frames.isEmpty())
            return;
        clip.append(frames);
        qint64& lastLidarTimestamp = lastLidarTimestamps[sessionPath];
        lastLidarTimestamp = qMax(lastLidarTimestamp, frames.last().timestamp);
        if (clip.size() == requiredFrames) {
            saveClip();
        } else {
            emit statusChanged(tr("수동 저장 수집 중 · %1 / %2묶음").arg(clip.size()).arg(requiredFrames));
        }
        return;
    }

    if (prompt.isEmpty() || stage != Stage::WaitingForFrames)
        return;

    qint64& lastLidarTimestamp = lastLidarTimestamps[sessionPath];
    const QList<SynchronizedFrame> frames = findFrames(sensors, lastLidarTimestamp, 0, requiredFrames);
    if (frames.size() < requiredFrames)
        return;
    clip = frames;
    lastLidarTimestamp = clip.last().timestamp;
    encodeClips();
}

QList<SynchronizedFrame> MissionCapture::findFrames(const QHash<QString, Sensor*>& sensors, qint64 afterLidar,
                                                    qint64 minimumTimestamp, int limit) const
{
    const Sensor* lidarSensor = sensors.value(QStringLiteral("lidar"));
    if (!lidarSensor)
        return {};
    for (const QString& name : archiveSensors) {
        const Sensor* sensor = sensors.value(name);
        if (!sensor || sensor->queuedFiles().isEmpty())
            return {};
    }

    const FileMap& reference = lidarSensor->queuedFiles();
    qint64 lastGroup = afterLidar > 0 ? timestampGroup(afterLidar) : -1;
    FileMap::const_iterator lidar = afterLidar >= minimumTimestamp
        ? reference.upperBound(afterLidar) : reference.lowerBound(minimumTimestamp);
    QList<SynchronizedFrame> result;
    for (; lidar != reference.cend(); ++lidar) {
        const qint64 group = timestampGroup(lidar.key());
        if (group == lastGroup || QFileInfo(lidar.value()).size() <= 0)
            continue;
        lastGroup = group;

        SynchronizedFrame frame{lidar.key(), {{QStringLiteral("lidar"), lidar.value()}}};
        for (const QString& name : archiveSensors) {
            if (name == "lidar")
                continue;
            const QString path = cameraFileInGroup(sensors.value(name)->queuedFiles(), group, minimumTimestamp, rawBytes);
            if (path.isEmpty())
                break;
            frame.files.insert(name, path);
        }
        if (frame.files.size() != archiveSensors.size())
            continue;

        result.append(frame);
        if (result.size() == limit)
            break;
    }
    return result;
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
    setStage(Stage::Encoding);
    emit statusChanged(tr("%1개 카메라의 임시 영상 생성 중").arg(vlmCameras.size()));
    pending.clear();
    for (const QString& camera : vlmCameras)
        pending.insert(camera);

    const quint64 batch = generation;
    const QSize size = rawSize;
    const QString format = rawFormat;
    const QSharedPointer<QTemporaryDir> directory = temporaryClips;
    encodingCancelled.reset(new std::atomic_bool(false));
    const QSharedPointer<std::atomic_bool> cancelled = encodingCancelled;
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
        watcher->setFuture(QtConcurrent::run([directory, filename, paths, size, format, cancelled] {
            return CaptureFiles::encodeClip(paths, QDir(directory->path()).filePath(filename), size, format,
                                            clipFramesPerSecond, *cancelled);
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
    setStage(Stage::Inferring);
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
        saveClip();
    } else {
        emit logMessage(tr("[INFO] %1 · %2").arg(camera, message));
        if (pending.isEmpty())
            finishBatch();
    }
}

void MissionCapture::saveClip()
{
    const bool manual = stage == Stage::CollectingManual;
    setStage(Stage::Saving);
    emit statusChanged(manual ? tr("수동 저장 · 원본 파일 저장 중") : tr("동기화된 원본 파일 저장 중"));
    const QList<SynchronizedFrame> frames = clip;
    const QString destination = pendingScenes.first();
    const QString id = dispatchId;
    const qint64 frameBytes = rawBytes;
    const quint64 batch = generation;
    QFutureWatcher<QString>* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, destination, batch, manual] {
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
        emit logMessage(manual ? tr("[INFO] 수동 저장 완료 · %1").arg(destination)
                               : tr("[INFO] 동기화 장면 저장 완료 · %1").arg(destination));
        finishBatch();
    });
    watcher->setFuture(QtConcurrent::run([frames, destination, id, frameBytes] {
        return CaptureFiles::saveScene(frames, destination, id, frameBytes);
    }));
}

void MissionCapture::clearBatch()
{
    ++generation;
    if (encodingCancelled)
        encodingCancelled->store(true);
    encodingCancelled.clear();
    for (VLMController* controller : controllers)
        controller->cancel();
    temporaryClips.clear();
    pending.clear();
    videos.clear();
    clip.clear();
    manualStartTimestamp = 0;
}

void MissionCapture::finishBatch()
{
    clearBatch();
    if (targetScenes > 0 && savedScenes == targetScenes) {
        requestMissionCompletion();
    } else {
        setStage(Stage::WaitingForFrames);
        if (prompt.isEmpty())
            emit statusChanged(tr("수동 저장 가능"));
        else
            emit statusChanged(tr("다음 클립의 LiDAR 기준 센서 묶음 %1개 대기 중").arg(requiredFrames));
    }
}

void MissionCapture::requestMissionCompletion()
{
    setStage(Stage::Complete);
    emit statusChanged(tr("목표 장면 저장 완료 · 서버 확인 대기 중"));
    emit completionRequested(dispatchId);
}

void MissionCapture::failMission(const QString& reason)
{
    prompt.clear();
    clearBatch();
    setStage(Stage::Complete);
    emit statusChanged(reason);
    emit logMessage(tr("[ERROR] 미션 수집 중지 · %1").arg(reason));
}
