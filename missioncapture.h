#ifndef MISSIONCAPTURE_H
#define MISSIONCAPTURE_H

#include "capturefiles.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QSharedPointer>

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
    void poll(const QString& sessionPath, const QHash<QString, Sensor*>& sensors);

signals:
    void logMessage(const QString& message);
    void statusChanged(const QString& status);
    void progressChanged(int saved, int target);
    void completionRequested(const QString& dispatchId);

private:
    enum class Stage { WaitingForFrames, Encoding, Inferring, WaitingForSync, Saving, Complete };

    void prepareMission();
    QList<SynchronizedFrame> findClip(const QHash<QString, Sensor*>& sensors);
    QList<SynchronizedFrame> synchronize(const QHash<QString, Sensor*>& sensors) const;
    void encodeClips();
    void beginInference();
    void inferenceFinished(const QString& camera, bool matched, const QString& message);
    void saveMatchedScene();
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
    int fps = 10;
    int toleranceMs = 100;
    int maxFrameGapMs = 180;
    int syncWaitMs = 2000;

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
    qint64 lastReference = 0;
    QHash<QString, VLMController*> controllers;
    QSharedPointer<QTemporaryDir> temporaryClips;
    QHash<QString, QString> videos;
    QSet<QString> pending;
    QList<SynchronizedFrame> clip;
    QList<SynchronizedFrame> archive;
    QElapsedTimer syncWait;
};

#endif
