#include "mainwindow.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName("CD Player");

    MainWindow window;
    window.show();
    return application.exec();
}
