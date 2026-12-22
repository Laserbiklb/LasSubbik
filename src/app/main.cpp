#include "app.h"
#include "guard.h"
#include "mainwindow.h"
#include "reportwindow.h"
#include "single.h"
#include <QDir>
#include <cstring>

// LasSubbik2.exe [--data папка] [--resume номер] [--project файл]
//   --data — папка настроек, для проверок; --resume и --project — вернуться к проекту после падения
// LasSubbik2.exe --crash папка | --hang папка --block имя   — окно, которое открывает сторож
int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    App app(argc, argv);
    const QStringList a = app.arguments();
    const auto value = [&](const char *n) { const auto i = a.indexOf(QLatin1String(n)); return i > 0 && i + 1 < a.size() ? a[i + 1] : QString(); };
    const QString own = value("--data"), folder = own.isEmpty() ? Settings::defaultFolder() : own;
    QTranslator tr;
    if (a.contains(QStringLiteral("--crash")) || a.contains(QStringLiteral("--hang"))) { prepareApp(app, tr); return runCrashWindow(app, a); }
    SingleInstance one(instanceName(folder));
    if (!one.first() && one.callFirst()) return 0;

    const QString data = own.isEmpty() ? Workspace::defaultData() : folder + QStringLiteral("/Data");
    const auto native = [](const QString &s) { return QDir::toNativeSeparators(s).toStdWString(); };
    core::Log::hide(qEnvironmentVariable("USERNAME").toStdString());
    core::Log::hide(qEnvironmentVariable("COMPUTERNAME").toStdString());
    core::Log log(core::fs::path(native(data)) / "log");
    core::setLog(&log);
    Guard::Options g;
    g.exe = native(app.applicationDirPath() + QStringLiteral("/LasSubbik2Guard.exe"));
    g.program = native(app.applicationFilePath());
    if (!own.isEmpty()) g.arguments = L"--data \"" + native(own) + L"\"";
    g.data = native(data);
    g.settings = native(folder + QStringLiteral("/settings.json"));
    g.app = LAS_VERSION;
    Guard guard(g);
    if (guard.block()) log.setTail(&guard.block()->tail);
    core::note("start", {{"version", LAS_VERSION}});

    prepareApp(app, tr);
    Settings settings(folder);
    engine::Engine engine;
    const QByteArray font = theme::fontFile();
    std::vector<std::byte> bytes(size_t(font.size()));
    std::memcpy(bytes.data(), font.constData(), bytes.size());
    engine.setFont(std::move(bytes));
    MainWindow w(engine, settings, data);
    one.onCall = [&] { w.raiseFromOther(); };
    w.open();
    one.listen(w.hwnd());
    app.watch(guard.block());
    if (guard.block()) putText(guard.block()->display, core::toUtf8(core::fs::path(engine.adapterName())));
    if (const QString id = value("--resume"); !id.isEmpty() || !value("--project").isEmpty()) w.workspace().resume(id, value("--project"));
    const int r = app.exec();
    core::note("exit");
    log.setTail(nullptr);                     // память сторожа отпускается раньше журнала
    return r;
}
