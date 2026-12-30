#include "app.h"
#include "guard.h"
#include "homemove.h"
#include "mainwindow.h"
#include "reportwindow.h"
#include "about.h"
#include "identity.h"
#include "options.h"
#include "single.h"
#include "update.h"
#include "updates.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
#include <cstring>
#include <shobjidl.h>

// LasSubbik2.exe [--data папка] [--resume номер] [--project файл]
//   --data — папка настроек, для проверок; --resume и --project — вернуться к проекту после падения
//   --open файл — открыть проект; --clean — без восстановления; --started — позвал запускающий файл
// LasSubbik2.exe --trouble — окно после двух падений подряд
// LasSubbik2.exe --crash папка | --hang папка --block имя   — окно, которое открывает сторож
int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    App app(argc, argv);
    const QStringList a = app.arguments();
    const auto value = [&](const char *n) { const auto i = a.indexOf(QLatin1String(n)); return i > 0 && i + 1 < a.size() ? a[i + 1] : QString(); };
    const QString own = value("--data"), folder = own.isEmpty() ? Settings::defaultFolder() : own;
    QTranslator tr;
    const bool installed = !Updates::installed().isEmpty();
    // У ярлыков, запускающего файла и окон одно имя: иначе на панели задач были бы два значка
    if (installed) SetCurrentProcessExplicitAppUserModelID(LAS_AUMID);
    if (a.contains(QStringLiteral("--trouble"))) { prepareApp(app, tr); return runTroubleWindow(app, a); }
    if (a.contains(QStringLiteral("--crash")) || a.contains(QStringLiteral("--hang"))) { prepareApp(app, tr); return runCrashWindow(app, a); }
    if (a.contains(QStringLiteral("--move"))) { prepareApp(app, tr); return runHomeMove(app, a); }
    // Открыли сам файл программы, минуя запускающий: он проверит компьютер и поставит обновление
    if (const QString start = app.applicationDirPath() + QStringLiteral("/LasSubbik2Start.exe"); installed && !a.contains(QStringLiteral("--started")) && QFileInfo::exists(start)) {
        AllowSetForegroundWindow(ASFW_ANY);
        if (QProcess::startDetached(start, a.mid(1), QDir::homePath())) return 0;
    }
    const QString file = value("--open");
    SingleInstance one(instanceName(folder));
    if (!one.first() && one.callFirst(file)) return 0;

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
    // Временные файлы прошлого запуска, если он оборвался
    core::removeTree(core::fs::path(native(folder)) / core::fromUtf8(core::kHomeTemp));

    // Два падения подряд за первые 10 секунд — следующий запуск предложит выбор
    const core::fs::path dataPath(native(data));
    core::StartCount count = core::StartCount::load(dataPath);
    ++count.starts;
    count.save(dataPath);
    QTimer alive;
    alive.setSingleShot(true);
    alive.setInterval(10000);
    const auto fine = [&] { if (count.starts || count.restores) { count = {}; count.save(dataPath); } };
    QObject::connect(&alive, &QTimer::timeout, fine);
    alive.start();

    prepareApp(app, tr);
    Settings settings(folder);
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    motion::allow(true);
    Workspace::allowAutosave(true);
    MainWindow w(engine, settings, data);
    one.onCall = [&](const QString &f) { w.raiseFromOther(); w.openFromOther(f); };
    one.closing = [&] { return w.closing(); };
    w.workspace().onRisk = [&] { ++count.restores; count.save(dataPath); alive.start(); };
    w.open();
    one.listen(w.hwnd());
    app.watch(guard.block());
    if (guard.block()) putText(guard.block()->display, core::toUtf8(core::fs::path(engine.adapterName())));
    if (const QString id = value("--resume"); !id.isEmpty() || !value("--project").isEmpty()) w.workspace().resume(id, value("--project"));
    else if (!file.isEmpty()) w.openFromOther(file);
    w.text().goOnline(languageTool());
    w.allowGuides();
    w.offerOld();
    if (installed && own.isEmpty()) w.library().settle();
    w.updates().begin(optionOn(settings, "updateAuto"));
    const int r = app.exec();
    fine();
    core::note("exit");
    log.setTail(nullptr);                     // память сторожа отпускается раньше журнала
    return r;
}
