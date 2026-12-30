// Atajo de KDE limitado a la vida de la captura. El socket se cierra al salir fuera.
#include <KGlobalAccel>
#include <QAction>
#include <QGuiApplication>
#include <QSocketNotifier>
#include <QTimer>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("freegeneration-fps");
    QAction key("Cambiar contador de FPS");
    key.setObjectName("cycle-fps");
    key.setAutoRepeat(false);
    const QKeySequence shortcut(Qt::SHIFT | Qt::Key_F3);
    auto* accel = KGlobalAccel::self();
    bool active = false, wantActive = false;
    int retries = 0;
    QTimer retry;
    retry.setInterval(80);
    auto tryRegister = [&] {
        if (!wantActive || active) { retry.stop(); return; }
        if (KGlobalAccel::isGlobalShortcutAvailable(shortcut, app.applicationName()))
            active = accel->setShortcut(&key, {shortcut}, KGlobalAccel::NoAutoloading);
        if (active || ++retries >= 10) retry.stop();
    };
    QObject::connect(&retry, &QTimer::timeout, tryRegister);
    QSocketNotifier socket(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&socket, &QSocketNotifier::activated, [&] {
        char state;
        if (read(STDIN_FILENO, &state, 1) != 1) { app.quit(); return; }
        wantActive = (state != 0);
        if (!wantActive) {
            retry.stop();
            retries = 0;
            if (active) { accel->removeAllShortcuts(&key); active = false; }
        } else if (!active) {
            retries = 0;
            tryRegister();
            if (!active && retries < 10 && !retry.isActive()) retry.start();
        }
    });
    QObject::connect(&key, &QAction::triggered, [&] {
        if (active) send(STDIN_FILENO, "F", 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    });
    int result = app.exec();
    retry.stop();
    if (active) accel->removeAllShortcuts(&key);
    return result;
}
