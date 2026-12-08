#ifndef SENSOR_H
#define SENSOR_H

#include <QObject>
#include <QMap>
#include <QQueue>
#include <QStringList>

class Sensor : public QObject
{
    Q_OBJECT
public:
    explicit Sensor(const QString& name, const QStringList& filters, QObject* parent = nullptr);
    QString getSensorName();
    const QMap<qint64, QString>& queuedFiles() const;
    void clearFiles();
    static constexpr int queueCapacity() { return 3000; }

    QStringList fileNames(const QString& folderPath) const;
    void enqueue(const QString& folderPath, const QStringList& entries);

protected:
    QString sensorName;
    QQueue<QString> files;

private:
    const QStringList filters;
    QMap<qint64, QString> timestampedFiles;

};

#endif // SENSOR_H
