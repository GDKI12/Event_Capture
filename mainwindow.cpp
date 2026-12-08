#include "mainwindow.h"
#include "videowidget.h"
#include "workmanager.h"

#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QThread>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    // 중심 위젯설정
    setWindowTitle(tr("Event Capture"));
    resize(1100, 780);
    setMinimumSize(640, 480);

    QFrame* central = new QFrame(this);
    central->setObjectName("capturePanel");
    central->setStyleSheet("QFrame#capturePanel { background: white; border: 1px solid #315578; }");
    setCentralWidget(central);
    // end

    // 메인 레이아웃 설정
    QVBoxLayout* layout = new QVBoxLayout(central);
    layout->setContentsMargins(16, 12, 16, 16);
    layout->setSpacing(14);
    // end

    // 카메라 선택 combobox (최상단)
    QHBoxLayout* toolbar = new QHBoxLayout;
    cameraSelector = new QComboBox(central);
    cameraSelector->setObjectName("cameraSelector");
    cameraSelector->addItem(tr("캠 선택"), QString());
    cameraSelector->setMinimumWidth(140);
    cameraSelector->setEnabled(false);
    cameraSelector->setAccessibleName(tr("캠 선택"));
    cameraSelector->setToolTip(tr("표시할 카메라를 선택하세요."));
    toolbar->addWidget(cameraSelector);
    QPushButton* manualSaveButton = new QPushButton(tr("수동 저장"), central);
    manualSaveButton->setObjectName("manualSaveButton");
    manualSaveButton->setEnabled(false);
    toolbar->addWidget(manualSaveButton);
    toolbar->addStretch();
    layout->addLayout(toolbar);
    //end

    // 가운데 위젯들
    // 비디오 재생관련 위젯
    QHBoxLayout* content = new QHBoxLayout;
    content->setSpacing(20);
    videoWidget = new VideoWidget(central);
    videoWidget->setObjectName("cameraView");
    videoWidget->clear(tr("카메라를 선택하세요."));
    content->addWidget(videoWidget, 5);


    QFrame* rightWidget = new QFrame(central);
    rightWidget->setObjectName("rightWidget");
    rightWidget->setMinimumWidth(260);
    rightWidget->setStyleSheet("QFrame#rightWidget { background: white; border: 1px solid #315578; }");
    QVBoxLayout* missionLayout = new QVBoxLayout(rightWidget);
    missionLayout->setContentsMargins(0, 0, 0, 0);
    MissionWidget* missionWidget = new MissionWidget(rightWidget);
    missionLayout->addWidget(missionWidget);

    content->addWidget(rightWidget, 2);

    // 가운데 위젯들 레이아웃 추가
    layout->addLayout(content, 4);
    // end

    receiverThread = new QThread(this);
    WorkManager* workManager = new WorkManager;
    MissionController* missionController = new MissionController(this);

    QFrame* logPanel = new QFrame(central);
    logPanel->setObjectName("logPanel");
    logPanel->setStyleSheet("QFrame#logPanel { border: 1px solid #315578; }");
    QVBoxLayout* logLayout = new QVBoxLayout(logPanel);
    logLayout->setContentsMargins(8, 6, 8, 6);
    logLayout->setSpacing(4);
    logLayout->addWidget(new QLabel(tr("로그 창"), logPanel));
    logView = new QPlainTextEdit(logPanel);
    logView->setObjectName("logView");
    logView->setReadOnly(true);
    logView->setMaximumBlockCount(2000);
    logView->setLineWrapMode(QPlainTextEdit::NoWrap);
    logView->setFrameShape(QFrame::NoFrame);
    logView->setMinimumHeight(90);
    logLayout->addWidget(logView);
    layout->addWidget(logPanel, 1);

    workManager->moveToThread(receiverThread);

    // 미션관련 이벤트들
    connect(workManager, &WorkManager::configurationLoaded, missionController, &MissionController::start);
    connect(missionController, &MissionController::missionUpdated, missionWidget, &MissionWidget::showMission);
    connect(missionController, &MissionController::missionUpdated, workManager, &WorkManager::acceptMission);
    connect(missionController, &MissionController::promptsUpdated, workManager, &WorkManager::setPrompts);
    connect(workManager, &WorkManager::missionStatusChanged, missionWidget, &MissionWidget::showProcessingStatus);
    connect(workManager, &WorkManager::missionProgressChanged, missionWidget, &MissionWidget::showProgress);
    connect(workManager, &WorkManager::missionCompletionRequested, missionController, &MissionController::completeMission);
    connect(workManager, &WorkManager::manualSaveAvailable, manualSaveButton, &QPushButton::setEnabled);
    connect(manualSaveButton, &QPushButton::clicked, this, [this, manualSaveButton] {
        manualSaveButton->setEnabled(false);
        emit manualSaveRequested(QDateTime::currentMSecsSinceEpoch());
    });
    connect(this, &MainWindow::manualSaveRequested, workManager, &WorkManager::startManualSave);
    connect(missionController, &MissionController::missionCheckFailed, missionWidget, &MissionWidget::showCheckFailed);
    connect(missionController, &MissionController::heartbeatStatusChanged, missionWidget, &MissionWidget::showHeartbeatStatus);
    connect(missionController, &MissionController::logMessage, this, &MainWindow::appendLog);
    // end

    connect(receiverThread, &QThread::started, workManager, &WorkManager::start);
    connect(receiverThread, &QThread::finished, workManager, &QObject::deleteLater);
    connect(workManager, &WorkManager::logMessage, this, &MainWindow::appendLog);
    connect(workManager, &WorkManager::cameraNamesChanged, this, [this](const QStringList& names) {
        for (const QString& name : names)
            cameraSelector->addItem(name, name);
        cameraSelector->setEnabled(!names.isEmpty());
        if (names.isEmpty()) {
            const QString message = tr("설정에 등록된 카메라가 없습니다.");
            videoWidget->clear(message);
            appendLog(message);
        }
    });
    connect(cameraSelector, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const QString name = cameraSelector->currentData().toString();
        const QString message = name.isEmpty() ? tr("카메라를 선택하세요.") : tr("%1 · 영상 대기 중").arg(name);
        videoWidget->clear(message);
        appendLog(message);
        emit cameraSelected(name);
    });
    connect(this, &MainWindow::cameraSelected, workManager, &WorkManager::selectCamera);
    connect(workManager, &WorkManager::frameReady, this, [this](const QString& name, const QImage& image) {
        if (name == cameraSelector->currentData().toString())
            videoWidget->setFrame(image);
        emit frameConsumed();
    });
    connect(this, &MainWindow::frameConsumed, workManager, &WorkManager::acknowledgeFrame);
    appendLog(tr("[INFO] Event Capture 시작"));
    receiverThread->start();
}

MainWindow::~MainWindow()
{
    receiverThread->quit();
    receiverThread->wait();
}

void MainWindow::appendLog(const QString& message)
{
    QScrollBar* scrollBar = logView->verticalScrollBar();
    const bool follow = scrollBar->value() == scrollBar->maximum();
    logView->appendPlainText(QDateTime::currentDateTime().toString("[yyyy-MM-dd HH:mm:ss.zzz] ") + message);
    if (follow)
        scrollBar->setValue(scrollBar->maximum());
}

