// Atajo de KDE limitado a la vida de la captura. El socket se cierra al salir fuera.
#include <KGlobalAccel>
#include <QAction>
#include <QApplication>
#include <QSocketNotifier>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("freegeneration-fps");
    QAction key("Cambiar contador de FPS");
    key.setObjectName("cycle-fps");
    key.setAutoRepeat(false);
    const QKeySequence f3(Qt::Key_F3);
    auto* accel = KGlobalAccel::self();
    bool active = false;
    QSocketNotifier socket(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&socket, &QSocketNotifier::activated, [&] {
        char state;
        if (read(STDIN_FILENO, &state, 1) != 1) { app.quit(); return; }
        if (!state && active) { accel->removeAllShortcuts(&key); active = false; }
        if (state && !active && KGlobalAccel::isGlobalShortcutAvailable(f3, app.applicationName()))
            active = accel->setShortcut(&key, {f3}, KGlobalAccel::NoAutoloading);
    });
    QObject::connect(&key, &QAction::triggered, [&] {
        if (active) send(STDIN_FILENO, "F", 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    });
    int result = app.exec();
    if (active) accel->removeAllShortcuts(&key);
    return result;
}
