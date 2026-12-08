#ifndef MISSIONCAPTURE_H
#define MISSIONCAPTURE_H

#include "capturefiles.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QSharedPointer>
#include <atomic>

class Sensor;
class QTemporaryDir;
class VLMController;

class MissionCapture : public QObject
{
    Q_OBJECT
public:
    MissionCapture(const QString& configPath, const QString& savePath, const QStringList& vlmCameras,
                   const QStringList& archiveSensors, const QSize& rawSize, const QString& rawFormat,
                   QObject* parent = nullptr);
    void acceptMission(const QJsonObject& value);
    void setPrompts(const QJsonObject& value);
    void startManualSave(qint64 clickedAt);
    void poll(const QString& sessionPath, const QHash<QString, Sensor*>& sensors);

signals:
    void logMessage(const QString& message);
    void statusChanged(const QString& status);
    void progressChanged(int saved, int target);
    void completionRequested(const QString& dispatchId);
    void manualSaveAvailable(bool available);

private:
    enum class Stage { WaitingForFrames, CollectingManual, Encoding, Inferring, Saving, Complete };

    void prepareMission();
    void preparePrompt();
    QList<SynchronizedFrame> findFrames(const QHash<QString, Sensor*>& sensors, qint64 afterLidar,
                                       qint64 minimumTimestamp, int limit) const;
    void encodeClips();
    void beginInference();
    void inferenceFinished(const QString& camera, bool matched, const QString& message);
    void saveClip();
    bool canStartManualSave() const;
    void setStage(Stage value);
    void clearBatch();
    void finishBatch();
    void requestMissionCompletion();
    void failMission(const QString& reason);

    const QString savePath;
    const QString templatePath;
    const QStringList vlmCameras;
    const QStringList archiveSensors;
    const QSize rawSize;
    const QString rawFormat;
    const qint64 rawBytes;

    QJsonObject mission;
    QJsonObject prompts;
    bool promptsReceived = false;
    QString dispatchId;
    QString prompt;
    int requiredFrames = 0;
    int savedScenes = 0;
    QStringList pendingScenes;
    int targetScenes = 0;

    Stage stage = Stage::WaitingForFrames;
    quint64 generation = 0;
    QString currentSession;
    qint64 lastLidarTimestamp = 0;
    qint64 manualStartTimestamp = 0;
    QHash<QString, VLMController*> controllers;
    QSharedPointer<QTemporaryDir> temporaryClips;
    QSharedPointer<std::atomic_bool> encodingCancelled;
    QHash<QString, QString> videos;
    QSet<QString> pending;
    QList<SynchronizedFrame> clip;
};

#endif
