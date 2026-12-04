#include "missioncapture.h"
#include "missionlogic.h"
#include "sensordata.h"
#include "sensor/sensor.h"
#include "vlmcontroller.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QSettings>
#include <QTemporaryDir>
#include <QtConcurrentRun>

namespace {
using FileMap = QMap<qint64, QString>;

FileMap::const_iterator nearest(const FileMap& files, qint64 time, qint64 previous, int toleranceMs)
{
    FileMap::const_iterator after = previous >= time ? files.upperBound(previous) : files.lowerBound(time);
    FileMap::const_iterator best = files.cend();
    qint64 bestDistance = qint64(toleranceMs) + 1;
    if (after != files.cend() && after.key() > previous && after.key() - time < bestDistance) {
        best = after;
        bestDistance = after.key() - time;
    }
    if (after != files.cbegin()) {
        --after;
        if (after.key() > previous && time - after.key() <= bestDistance && time - after.key() <= toleranceMs)
            best = after;
    }
    return best;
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
    const QSettings settings(configPath, QSettings::IniFormat);
    fps = qMax(1, settings.value("raw/fps", 10).toInt());
    toleranceMs = qMax(0, settings.value("capture/sync_tolerance_ms", 100).toInt());
    const int frameIntervalMs = qMax(1, 1000 / fps);
    const int defaultGapMs = qMax(180, frameIntervalMs + frameIntervalMs / 2);
    maxFrameGapMs = qMax(frameIntervalMs, settings.value("shared_memory/max_frame_gap_ms", defaultGapMs).toInt());
    syncWaitMs = qMax(0, settings.value("lidar/wait_timeout_ms", 2000).toInt());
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
    lastReference = 0;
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

    const qint64 frames = qint64(volume.value("clipLengthSec").toInt()) * fps;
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
    emit statusChanged(tr("추론 카메라별 RAW %1프레임 대기 중").arg(requiredFrames));
}

void MissionCapture::poll(const QString& sessionPath, const QHash<QString, Sensor*>& sensors)
{
    if (sessionPath.isEmpty() || prompt.isEmpty() || stage == Stage::Complete || stage == Stage::Saving)
        return;

    if (stage == Stage::WaitingForFrames) {
        if (currentSession != sessionPath) {
            currentSession = sessionPath;
            lastReference = 0;
        }
        clip = findClip(sensors);
        if (clip.isEmpty())
            return;
        lastReference = clip.last().timestamp;
        archive = synchronize(sensors);
        encodeClips();
        return;
    }

    if (archive.isEmpty() && currentSession == sessionPath)
        archive = synchronize(sensors);
    if (stage != Stage::WaitingForSync)
        return;
    if (!archive.isEmpty()) {
        saveMatchedScene();
    } else if (currentSession != sessionPath || syncWait.elapsed() >= syncWaitMs) {
        emit logMessage(tr("[WARN] 허용 오차 내 카메라·LiDAR 파일이 부족해 다음 클립으로 진행합니다."));
        finishBatch();
    }
}

QList<SynchronizedFrame> MissionCapture::findClip(const QHash<QString, Sensor*>& sensors)
{
    for (const QString& camera : vlmCameras) {
        if (!sensors.contains(camera) || sensors.value(camera)->queuedFiles().size() < requiredFrames)
            return {};
    }

    const FileMap& reference = sensors.value(vlmCameras.first())->queuedFiles();
    QList<SynchronizedFrame> result;
    QHash<QString, qint64> previous;
    for (FileMap::const_iterator ref = reference.upperBound(lastReference); ref != reference.cend(); ++ref) {
        if (!result.isEmpty() && ref.key() - result.last().timestamp > maxFrameGapMs) {
            lastReference = result.last().timestamp;
            result.clear();
            previous.clear();
        }
        SynchronizedFrame frame{ref.key(), {{vlmCameras.first(), ref.value()}}};
        QHash<QString, qint64> times;
        bool ready = QFileInfo(ref.value()).size() == rawBytes;
        bool expired = !ready && reference.lastKey() - ref.key() > toleranceMs;
        for (int index = 1; index < vlmCameras.size(); ++index) {
            const QString& camera = vlmCameras.at(index);
            const FileMap& files = sensors.value(camera)->queuedFiles();
            const FileMap::const_iterator match = nearest(files, ref.key(), previous.value(camera), toleranceMs);
            if (match == files.cend() || QFileInfo(match.value()).size() != rawBytes) {
                ready = false;
                expired |= files.lastKey() - ref.key() > toleranceMs;
                continue;
            }
            frame.files.insert(camera, match.value());
            times.insert(camera, match.key());
        }
        if (!ready) {
            if (!expired)
                return {};
            lastReference = ref.key();
            result.clear();
            previous.clear();
            continue;
        }
        result.append(frame);
        if (result.size() == requiredFrames)
            return result;
        previous = times;
    }
    return {};
}

QList<SynchronizedFrame> MissionCapture::synchronize(const QHash<QString, Sensor*>& sensors) const
{
    QList<SynchronizedFrame> result = clip;
    QHash<QString, qint64> previous;
    for (SynchronizedFrame& frame : result) {
        for (const QString& name : archiveSensors) {
            if (frame.files.contains(name))
                continue;
            const Sensor* sensor = sensors.value(name);
            if (!sensor)
                return {};
            const bool lidar = name == "lidar";
            const FileMap& files = sensor->queuedFiles();
            const FileMap::const_iterator match = nearest(files, frame.timestamp, lidar ? 0 : previous.value(name), toleranceMs);
            if (match == files.cend())
                return {};
            const qint64 size = QFileInfo(match.value()).size();
            if (size <= 0 || (!lidar && size != rawBytes))
                return {};
            frame.files.insert(name, match.value());
            previous.insert(name, match.key());
        }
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
    stage = Stage::Encoding;
    emit statusChanged(tr("%1개 카메라의 임시 영상 생성 중").arg(vlmCameras.size()));
    pending.clear();
    for (const QString& camera : vlmCameras)
        pending.insert(camera);

    const quint64 batch = generation;
    const QSize size = rawSize;
    const QString format = rawFormat;
    const int rate = fps;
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
        watcher->setFuture(QtConcurrent::run([directory, filename, paths, size, format, rate] {
            return CaptureFiles::encodeClip(paths, QDir(directory->path()).filePath(filename), size, format, rate);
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
        stage = Stage::WaitingForSync;
        for (VLMController* controller : controllers)
            controller->cancel();
        pending.clear();
        syncWait.start();
        emit statusChanged(tr("전체 카메라·LiDAR 동기화 확인 중"));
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
    const QList<SynchronizedFrame> frames = archive;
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
    archive.clear();
    stage = Stage::WaitingForFrames;
    if (!prompt.isEmpty()) {
        if (savedScenes == targetScenes) {
            requestMissionCompletion();
        } else {
            emit statusChanged(tr("다음 클립의 RAW %1프레임 대기 중").arg(requiredFrames));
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
