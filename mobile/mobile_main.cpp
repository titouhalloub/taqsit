#include "mobile_backend.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QCoreApplication>

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Taqsit");
    QCoreApplication::setApplicationName("Taqsit");

    taqsit::MobileBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.loadFromModule("Taqsit.Mobile", "Main");
    if (engine.rootObjects().isEmpty())
        return -1;
    return app.exec();
}
