#ifndef WORKMANAGER_H
#define WORKMANAGER_H

#include <QFileSystemWatcher>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include "sensor/sensor.h"

class CameraSensor;
class MissionCapture;

class WorkManager : public QObject
{
    Q_OBJECT
public:
    explicit WorkManager(QObject *parent = nullptr);

public slots:
    void start();
    void selectCamera(const QString& name);
    void acknowledgeFrame();
    void acceptMission(const QJsonObject& mission);
    void setPrompts(const QJsonObject& prompts);
    void startManualSave(qint64 clickedAt);

signals:
    void cameraNamesChanged(const QStringList& names);
    void frameReady(const QString& name, const QImage& image);
    void logMessage(const QString& message);
    void configurationLoaded(const QString& configPath);
    void missionStatusChanged(const QString& status);
    void missionProgressChanged(int saved, int target);
    void missionCompletionRequested(const QString& dispatchId);
    void manualSaveAvailable(bool available);

private:
    void addToWatcher(const QString& path);
    void onFileSystemChanged(const QString& path);
    void watchDirectory(const QString& path);
    void publishPreview();

    QFileSystemWatcher watcher;
    QTimer previewTimer;

    // 설정 변수들
    QString rootPath;
    QString savePath;
    QSize rawSize;
    QString rawFormat;

    QString currDir;
    QHash<QString, Sensor*> connectedSensor;
    QHash<QString, CameraSensor*> cameras;
    CameraSensor* selectedCamera = nullptr;

    MissionCapture* missionCapture = nullptr;

    QString displayedPath;
    bool framePending = false;
};

#endif // WORKMANAGER_H
