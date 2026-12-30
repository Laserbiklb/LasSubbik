// «Отделить голос от музыки» в настоящем окне: кнопка и меню, вопрос о модели, ход, вставка, повтор, дорожка целиком, сбои. Нейросеть — подставная.
#include "app.h"
#include "autosubs.h"
#include "files.h"
#include "mainwindow.h"
#include "montage.h"
#include "splitting.h"
#include "theme.h"
#include <set>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <windows.h>
#include <cmath>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }
static void shot(QWidget &w, const char *name) { QTest::qWait(60); if (!shots.isEmpty()) w.grab().save(shots + "/" + QString::fromUtf8(name) + ".png"); }
static bool make(const QString &dir, const QString &args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y " + args);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start();
    return p.waitForFinished(60000) && p.exitCode() == 0;
}

// Голос — четверть звука
struct FakeSplit {                                 // своё имя: в других частях есть своя Fake
    std::atomic<int> calls{0}, hold{0};
    std::atomic<bool> broken{false}, slow{false};
    MainWindow::VoiceTool tool() {
        return [this](std::int64_t length, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &say, std::stop_token stop, MainWindow::VoiceMade &made) {
            ++calls;
            std::vector<float> s(48000 * 2);
            for (std::int64_t at = 0; at < length;) {
                while (hold && at) { if (stop.stop_requested()) return false; Sleep(2); }
                if (broken) throw neuro::Trouble(neuro::Trouble::Memory, "мало памяти");
                const int n = int(std::min<std::int64_t>(48000, length - at));
                if (stop.stop_requested() || !read(at, s.data(), n)) return false;
                for (float &x : s) x /= 4;
                if (!write(s.data(), n)) return false;
                at += n;
                say(double(at) / double(length));
            }
            (slow ? made.cpu : made.gpu) = true;
            return true;
        };
    }
};

static void work(MainWindow &w, const QString &dir, const QString &models) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const QString &title) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith(title)) return QString::fromStdU32String(m.text).isEmpty() ? QStringLiteral("да") : QString::fromStdU32String(m.text); return QString(); };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };
    const auto halves = [&](bool voice) { std::vector<Clip> r; now().each<Clip>([&](const Clip &c) { const EditStep *s = splitOf(c.edits); if (s && s->voice == voice) r.push_back(c); }); std::sort(r.begin(), r.end(), [](const Clip &a, const Clip &b) { return a.start < b.start; }); return r; };
    const auto button = [&] { return w.findChild<QAbstractButton *>(QStringLiteral("split")); };
    const auto press = [&] { if (auto *b = button()) QTest::mouseClick(b, Qt::LeftButton); QTest::qWait(20); };
    const auto undo = [&] { w.commands().trigger("undo"); QTest::qWait(30); };
    TimelinePanel &t = *w.timeline();

    FakeSplit f;
    w.splitter = [&f] { return f.tool(); };
    w.importFiles({dir + "/ролик.mp4"});
    CHECK(until([&] { return !w.player().empty(); }));
    w.setTab(Tab::Sound);
    Id film, sound;
    now().each<Clip>([&](const Clip &c) { (now().get<Track>(c.track)->type == int(TrackType::Audio) ? sound : film) = c.id; });
    t.setPicked({film, sound});
    QTest::qWait(60);
    CHECK(button() && button()->isEnabled() && w.sound().hint() == "«Отделить голос от музыки» разложит звук на две дорожки: «Голос» и «Фон». Исходный файл не меняется");
    if (!button()) return;
    shot(w, "Голос-кнопка");
    // Моделей нет — вопрос с размером
    press();
    CHECK(until([&] { return w.library().asking() != nullptr; }));
    if (auto *a = w.library().asking()) {
        CHECK(a->title() == "Чтобы отделить голос, нужно скачать модель" && a->yes()->text() == "Скачать 81 МБ");
        QTest::qWait(60);
        if (!shots.isEmpty()) a->grab(a->body()).save(shots + "/Голос-скачать.png");
        a->no()->click();
    }
    QTest::qWait(60);
    CHECK(f.calls == 0 && w.tasks().list().size() == 0);
    {
        const QString d = models + "/bandit-v2";
        QDir().mkpath(d);
        QFile x(d + "/x");
        CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1);
        CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("bandit-v2"))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
        w.library().refresh();
    }
    // Ход; второй раз — «уже отделяется»
    f.hold = 1;
    press();
    CHECK(until([&] { return f.calls == 1 && w.tasks().list().size() == 1; }));
    const int id = w.tasks().list().size() ? w.tasks().list().ordered()[0]->id : 0;
    TaskWindow *tw = nullptr;
    CHECK(until([&] { return (tw = w.tasks().windowOf(id)) != nullptr; }));
    if (tw) { CHECK(tw->title() == "Отделить голос от музыки"); QTest::qWait(300); shot(*tw, "Голос-ход"); }
    CHECK(button() && !button()->isEnabled() && button()->text() != "Отделить голос от музыки");       // на кнопке — проценты, второй раз не нажать
    press();
    CHECK(f.calls == 1);
    f.hold = 0;
    CHECK(idle() && until([&] { return halves(true).size() == 1; }) && step() == "Отделить голос от музыки" && halves(false).size() == 1);
    CHECK(told("Голос отделён (видеокартой, ").startsWith("Фон стоит на месте звука"));
    if (halves(true).empty() || halves(false).empty()) return;
    {
        const Clip v = halves(true)[0], b = halves(false)[0];
        const auto track = now().get<Track>(v.track);
        CHECK(track->name == "Голос (оригинал)" && track->muted && b.id == sound && v.link == b.link && now().get<Clip>(film)->link == b.link);
        CHECK(fs::exists(realPath(v.edits[0].file)) && fs::exists(realPath(b.edits[0].file)));
    }
    QTest::qWait(200);
    shot(w, "Голос-готово");
    // Разделённое разом слышат автосубтитры
    CHECK(toHear(now()).clips.size() == 1 && toHear(now()).clips[0].media.path == halves(true)[0].edits[0].file);
    // Повтор — из меню видео: файлы новые, клипы те же
    const std::string was = halves(true)[0].edits[0].file;
    std::size_t row = 0;
    for (std::size_t i = 0; i < t.rows().rows.size(); ++i) if (t.rows().rows[i]->track->id == now().get<Clip>(film)->track) row = i;
    const Lane lane = t.lanes()[row];
    const auto menu = t.menuAt(QPointF(t.shown().x(3), 24 + lane.y + lane.h / 2));
    const MenuItem *item = nullptr;
    for (const MenuItem &m : menu) if (m.text == "Отделить голос от музыки") item = &m;
    CHECK(item && item->enabled);
    for (const MenuItem &m : menu) if (!item || !item->enabled) std::printf("  пункт %s %d %s\n", qPrintable(m.text), int(m.enabled), qPrintable(m.hint));
    if (item && item->run) item->run();
    CHECK(until([&] { return f.calls == 2; }) && idle() && until([&] { return halves(true)[0].edits[0].file != was; }) && halves(true).size() == 1 && halves(false).size() == 1);
    // Скопировали в другое место — номер свой
    t.setPicked(together(now(), {film}));
    w.commands().trigger("duplicate");
    QTest::qWait(50);
    CHECK(halves(true).size() == 2 && halves(true)[0].edits[0].pair != halves(true)[1].edits[0].pair && std::set<std::string>{halves(true)[0].edits[0].pair, halves(true)[1].edits[0].pair} == std::set<std::string>{halves(false)[0].edits[0].pair, halves(false)[1].edits[0].pair});      // копия — на то же время
    undo();
    undo();
    CHECK(halves(true).size() == 1 && halves(true)[0].edits[0].file == was);
    // Край фона вытянули дальше разделённого
    {
        Project p = now();
        cutPiece(p, film, 15 * kFlicks);
        std::vector<Id> tail;
        p.each<Clip>([&](const Clip &c) { if (c.start >= 15 * kFlicks) tail.push_back(c.id); });
        for (const Id &x : tail) p.erase<Clip>(x);
        std::vector<Clip> all;
        p.each<Clip>([&](const Clip &c) { all.push_back(c); });
        for (Clip &c : all) if (!c.edits.empty()) { c.edits[0].to = 20 * 48000; p.put(c); }
        w.workspace().edit(p, "Подрезка");
        forget();
        Project q = now();
        for (const Clip &c : all) shiftEdge(q, c.id, false, 3 * kFlicks);
        t.onEdit(q, "Подрезка", {});
        QTest::qWait(30);
        CHECK(told("На вытянутой части голос не убран.").isEmpty());
        for (const Clip &c : all) shiftEdge(q, c.id, false, 4 * kFlicks);
        t.onEdit(q, "Подрезка", {});
        QTest::qWait(30);
        CHECK(!told("На вытянутой части голос не убран.").isEmpty());
    }
    while (step() != "Отделить голос от музыки" && !step().isEmpty()) undo();
    undo();
    CHECK(halves(true).empty());

    // Пока считалось, клип подрезали: файлы — рядом с роликом
    t.setPicked({film, sound});
    QTest::qWait(40);
    f.hold = 1;
    int before = f.calls;
    press();
    CHECK(until([&] { return f.calls == before + 1; }));
    { Project p = now(); for (const Id &x : {film, sound}) shiftEdge(p, x, false, -kFlicks); w.workspace().edit(p, "Подрезка"); }
    f.hold = 0;
    CHECK(idle() && until([&] { return w.splitQuestion() != nullptr; }) && halves(true).empty());
    if (Question *q = w.splitQuestion()) {
        CHECK(q->text().startsWith("Пока шло разделение, клип изменили, поэтому на таймлайн ничего не поставлено.") && q->text().contains("ролик — голос.flac") && q->text().contains("ролик — фон.flac"));
        QTest::qWait(60);
        if (!shots.isEmpty()) q->grab(q->body()).save(shots + "/Голос-клип-изменился.png");
        q->buttons()[0]->click();
    }
    CHECK(QFile::exists(dir + "/ролик — голос.flac") && QFile::exists(dir + "/ролик — фон.flac"));
    QTest::qWait(40);
    undo();

    // Остановили — ничего не изменилось; не хватило памяти — сказано
    f.hold = 1;
    before = f.calls;
    const auto pos = w.workspace().session().doc.state().pos;
    press();
    CHECK(until([&] { return f.calls == before + 1 && w.tasks().list().size() == 1; }));
    w.tasks().stop(w.tasks().list().ordered()[0]->id);
    CHECK(idle() && halves(true).empty() && w.workspace().session().doc.state().pos == pos);
    f.hold = 0;
    f.broken = true;
    press();
    CHECK(idle() && until([&] { return !told("Не удалось отделить голос.").isEmpty(); }) && told("Не удалось отделить голос.").startsWith("Не хватило памяти") && halves(true).empty());
    f.broken = false;

    // Вся дорожка: все голоса — на одной новой, один шаг; составной и уже разделённые — мимо
    f.slow = true;
    {
        Project p = now();
        for (int i = 1; i < 3; ++i) { const Id both = Id::make(); for (const Id &one_ : {film, sound}) { Clip c = *p.get<Clip>(one_); c.id = Id::make(); c.link = both; c.start += i * c.length; p.put(c); } }
        w.workspace().edit(p, "Дублирование");
    }
    QTest::qWait(60);
    const Id lane_ = now().get<Clip>(sound)->track;
    CHECK(soundsOn(now(), lane_).size() >= 2);
    const int there = int(soundsOn(now(), lane_).size());
    w.sound().onPick({SoundPick::Track, {}, lane_});
    QTest::qWait(60);
    CHECK(button() && button()->isEnabled());
    before = f.calls;
    press();
    CHECK(until([&] { return f.calls == before + there; }) && idle() && until([&] { return int(halves(true).size()) == there; }));
    bool same = true;
    for (const Clip &c : halves(true)) same = same && c.track == halves(true)[0].track;
    CHECK(same && step() == "Отделить голос от музыки" && told("Голос отделён (процессором, ").startsWith("Клипов: " + QString::number(there)));
    undo();
    CHECK(halves(true).empty());
    // Запертая дорожка — кнопка серая
    { Project p = now(); Track x = *p.get<Track>(lane_); x.locked = true; p.put(x); w.workspace().edit(p, "Замок"); }
    QTest::qWait(60);
    CHECK(button() && !button()->isEnabled() && button()->toolTip().startsWith("Дорожка заперта"));
    // Файл пропал
    undo();
    t.setPicked({film, sound});
    QTest::qWait(40);
    { Project p = now(); Media m = *p.get<Media>(p.get<Clip>(sound)->media); m.path = (dir + "/нет.mp4").toStdString(); p.put(m); w.workspace().edit(p, "Файл"); }
    forget();
    press();
    CHECK(until([&] { return !told("Файл этого звука не найден на диске.").isEmpty(); }) && w.tasks().list().size() == 0);
}

// Настоящая модель, вручную: LAS_BANDIT — папка с ней, LAS_SPLIT — ролик. Итог — сколько энергии ушло в голос
static void real(MainWindow &w, const QString &model, const QString &film, const QString &models) {
    using namespace core;
    QDir().mkpath(models + "/bandit-v2");
    Json::Array files;
    for (const char *n : {"bandit_v2_speech.onnx", "README.md"}) {
        CHECK(QFile::copy(model + "/" + n, models + "/bandit-v2/" + n));
        files.push_back(Json::Object{{"name", n}, {"size", std::int64_t(QFileInfo(model + "/" + n).size())}});
    }
    CHECK(writeFile(fromUtf8((models + "/bandit-v2/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("bandit-v2"))].version()}, {"files", files}}).dump()) == Error::None);
    w.library().refresh();
    w.importFiles({film});
    CHECK(until([&] { return !w.player().empty(); }));
    w.setTab(Tab::Sound);
    w.timeline()->setPicked(everything(w.workspace().project()));
    QTest::qWait(60);
    QElapsedTimer t;
    t.start();
    w.splitSounds(w.sound().pick().clips, false);
    std::vector<Clip> done;
    CHECK(until([&] { done.clear(); w.workspace().project().each<Clip>([&](const Clip &c) { if (splitOf(c.edits)) done.push_back(c); }); return done.size() == 2 || !w.tasks().list().size(); }, 85000) && done.size() == 2);
    for (const auto &m : w.messages().center().history()) std::printf("  %s %s\n", QString::fromStdU32String(m.title).toUtf8().data(), QString::fromStdU32String(m.text).toUtf8().data());
    for (const Clip &c : done) {
        media::Sound s;
        const EditStep &e = c.edits[0];
        std::vector<float> x(std::size_t(e.to - e.from) * 2);
        CHECK(s.open(realPath(e.file)) == media::Fail::None && s.read(0, x.data(), int(e.to - e.from)));
        double sum = 0;
        for (float v : x) sum += double(v) * v;
        std::printf("  %s: %.1f дБ, %lld отсчётов\n", e.voice ? "голос" : "фон", 10 * std::log10(sum / double(x.size()) + 1e-12), static_cast<long long>(e.to - e.from));
        if (!shots.isEmpty()) QFile::copy(QString::fromStdWString(realPath(e.file).wstring()), shots + (e.voice ? "/голос.flac" : "/фон.flac"));
    }
    std::printf("  всего %.1f с\n", double(t.elapsed()) / 1000);
}

int splitPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    CHECK(make(temp.path(), "-f lavfi -i testsrc=s=640x360:r=25:d=40 -f lavfi -i \"aevalsrc='0.3*sin(2*PI*440*t)':d=40:s=48000\" -c:v libopenh264 -b:v 1M -pix_fmt yuv420p -c:a aac ролик.mp4"));
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(temp.path() + "/set");
        s.set("serviceFolder", temp.path() + "/кэш");
        s.set("modelsFolder", temp.path() + "/модели");
        s.set("windowsNotify", false);
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        if (const QString model = qEnvironmentVariable("LAS_BANDIT"); !model.isEmpty()) real(w, model, qEnvironmentVariable("LAS_SPLIT"), temp.path() + "/модели");
        else work(w, temp.path(), temp.path() + "/модели");
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Отделить голос в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
