#include <QApplication>
#include "workmanager.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    WorkManager workManager;
    return a.exec();
}
