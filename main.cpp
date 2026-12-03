#include <QApplication>
#include "mainwindow.h"

int main(int argc, char *argv[]) {
    qputenv("QT_XCB_FORCE_SOFTWARE_OPENGL", "1");
    qputenv("QT_OPENGL", "software");

    QApplication app(argc, argv);
    MainWindow window;
    window.resize(1024, 700);
    window.show();
    return app.exec();
}
