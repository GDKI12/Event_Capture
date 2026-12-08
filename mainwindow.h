#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QThread>

#include "videowidget.h"
#include "missionwidget.h"
#include "missioncontroller.h"

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow();

signals:
    void cameraSelected(const QString& cameraName);
    void frameConsumed();
    void manualSaveRequested(qint64 clickedAt);

private slots:
    void appendLog(const QString& message);

private:
    QComboBox* cameraSelector = nullptr;
    VideoWidget* videoWidget = nullptr;
    QPlainTextEdit* logView = nullptr;
    QThread* receiverThread = nullptr;
};
#endif // MAINWINDOW_H
