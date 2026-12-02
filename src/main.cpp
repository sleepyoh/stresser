#include "mainwindow.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Stresser");
    QApplication::setDesktopFileName("stresser");  // lets KDE/Wayland match the window to the launcher icon

    MainWindow w;
    w.show();
    return app.exec();
}
