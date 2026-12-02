#ifndef SENSOR_H
#define SENSOR_H

#include <QObject>
#include <QQueue>

class Sensor : public QObject
{
    Q_OBJECT
public:
    explicit Sensor(QString name, QObject *parent = nullptr);
    QString getSensorName();

    virtual void enqueue(const QString& folderPath) = 0;
signals:

protected:
    void enqueueLatestFile(const QString& folderPath, const QStringList& filter);

    QString sensorName;
    QQueue<QString> files;

};

#endif // SENSOR_H
