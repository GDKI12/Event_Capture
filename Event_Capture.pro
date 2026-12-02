QT       += core gui network

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++14

# The following define makes your compiler emit warnings if you use
# any Qt feature that has been marked deprecated (the exact warnings
# depend on your compiler). Please consult the documentation of the
# deprecated API in order to know how to port your code away from it.
DEFINES += QT_DEPRECATED_WARNINGS

# You can also make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
# You can also select to disable deprecated APIs only up to a certain version of Qt.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

### opencv-4.5.1 - build from soruce
INCLUDEPATH += /usr/local/include/opencv4

### iceoryx - v2.90.0
INCLUDEPATH += /usr/local/include/iceoryx/v2.90.0

### OpenCV 4.x may be built as a single library or as separate modules.
LIBS += -L/usr/local/lib
exists(/usr/local/lib/libopencv_world.so)|exists(/usr/local/lib/libopencv_world.a) {
    LIBS += -lopencv_world
} else {
    LIBS += -lopencv_imgproc -lopencv_core
}
### iceoryx
LIBS += -L/usr/local/lib -liceoryx_hoofs -liceoryx_platform -liceoryx_posh -liceoryx_posh_config -liceoryx_posh_gateway -liceoryx_posh_roudi

SOURCES += \
#    archivewriter.cpp \
#    cliprecorder.cpp \
#    folderplayback.cpp \
    main.cpp \
#    mainwindow.cpp \
#    missioncontroller.cpp \
#    missionlogic.cpp \
#    missionprocessor.cpp \
#    missionwidget.cpp \
#    sensorarchive.cpp \
#    sensordata.cpp \
#    videowidget.cpp \
#    vlmcontroller.cpp \
 \#    workmanager.cpp
    sensor/camerasensor.cpp \
    sensor/lidarsensor.cpp \
    sensor/sensor.cpp \
    workmanager.cpp

HEADERS += \
#    archivewriter.h \
#    capturediagnostics.h \
#    cliprecorder.h \
#    Define.h \
#    folderplayback.h \
#    mainwindow.h \
#    missioncontroller.h \
#    missionlogic.h \
#    missionprocessor.h \
#    missionwidget.h \
#    sensorarchive.h \
#    sensordata.h \
#    videowidget.h \
#    vlmcontroller.h \
 \#    workmanager.h
    define.h \
    sensor/camerasensor.h \
    sensor/lidarsensor.h \
    sensor/sensor.h \
    workmanager.h

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
