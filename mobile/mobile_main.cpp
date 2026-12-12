#include "mobile_backend.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QCoreApplication>
#include <QDebug>
#include <exception>

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Taqsit");
    QCoreApplication::setApplicationName("Taqsit");

    try {
        taqsit::MobileBackend backend;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.loadFromModule("Taqsit.Mobile", "Main");
        if (engine.rootObjects().isEmpty()) {
            qCritical().noquote() << "Taqsit Android: QML root object failed to load.";
            return 2;
        }
        return app.exec();
    } catch (const std::exception& error) {
        qCritical().noquote() << "Taqsit Android startup failed:" << error.what();
        return 1;
    } catch (...) {
        qCritical() << "Taqsit Android startup failed with an unknown exception.";
        return 1;
    }
}
