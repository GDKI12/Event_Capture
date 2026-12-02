#ifndef WORKMANAGER_H
#define WORKMANAGER_H

#include <QFileSystemWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QTimer>
#include "sensor/sensor.h"

class CameraSensor;

class WorkManager : public QObject
{
    Q_OBJECT
public:
    explicit WorkManager(QObject *parent = nullptr);

public slots:
    void start();
    void selectCamera(const QString& name);
    void acknowledgeFrame();

signals:
    void cameraNamesChanged(const QStringList& names);
    void frameReady(const QString& name, const QImage& image);
    void sessionChanged(const QString& name);
    void logMessage(const QString& message);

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
    QStringList camNameList;
    int saveDataTime = 0;
    QSize rawSize;
    QString rawFormat;

    QString currDir;
    QHash<QString, Sensor*> connectedSensor;
    QHash<QString, CameraSensor*> cameras;
    CameraSensor* selectedCamera = nullptr;
    QString displayedPath;
    bool framePending = false;
};

#endif // WORKMANAGER_H
