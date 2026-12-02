#ifndef WORKMANAGER_H
#define WORKMANAGER_H

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include "sensor/sensor.h"

const QString CONFIG_PATH = "../config/config.ini";

class WorkManager : public QObject
{
    Q_OBJECT
public:
    explicit WorkManager(QObject *parent = nullptr);
    void init();
    void addToWatcher(const QString& path);
    void onFileSystemChanged(const QString& path);
signals:

private:
    void watchDirectory(const QString& path);

    QFileSystemWatcher watcher;

    // 설정 변수들
    QString rootPath;
    QString savePath;
    QStringList camNameList;
    int saveDataTime;

    QString currDir;
    QHash<QString, Sensor*> connectedSensor;

};

#endif // WORKMANAGER_H
