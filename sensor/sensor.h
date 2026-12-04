#ifndef SENSOR_H
#define SENSOR_H

#include <QObject>
#include <QMap>
#include <QQueue>

class Sensor : public QObject
{
    Q_OBJECT
public:
    explicit Sensor(QString name, QObject *parent = nullptr);
    QString getSensorName();
    const QMap<qint64, QString>& queuedFiles() const;
    void clearFiles();
    static constexpr int queueCapacity() { return 3000; }

    virtual void enqueue(const QString& folderPath) = 0;
signals:

protected:
    void enqueueFiles(const QString& folderPath, const QStringList& filters);

    QString sensorName;
    QQueue<QString> files;

private:
    QMap<qint64, QString> timestampedFiles;

};

#endif // SENSOR_H
