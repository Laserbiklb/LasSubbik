// «Автосубтитры» в настоящем окне: проверки, вопрос о моделях, ход, вставка, остановка, сбои. Нейросети и поиск речи — подставные.
#include "app.h"
#include "dictation.h"
#include "mainwindow.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <windows.h>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }
static void shot(QWidget &w, const char *name) { QTest::qWait(60); if (!shots.isEmpty()) w.grab().save(shots + "/" + QString::fromUtf8(name) + ".png"); }

// Помощник поиска речи: громко — значит говорят
int loudPart(int argc, char **argv) {
    if (argc < 4) return 1;
    const auto handle = [](const char *s) { return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::strtoull(s, nullptr, 16))); };
    const auto pour = [](HANDLE h, void *data, std::size_t size, bool write) {
        for (char *p = static_cast<char *>(data); size;) {
            DWORD n = 0;
            if (!(write ? WriteFile(h, p, DWORD(size), &n, nullptr) : ReadFile(h, p, DWORD(size), &n, nullptr)) || !n) return false;
            p += n;
            size -= n;
        }
        return true;
    };
    const HANDLE in = handle(argv[2]), out = handle(argv[3]);
    for (std::int32_t n; pour(in, &n, sizeof n, false);) {
        std::vector<float> x(std::size_t(n) * 512), r(static_cast<std::size_t>(n));
        if (!pour(in, x.data(), x.size() * sizeof(float), false)) break;
        for (std::size_t i = 0; i < r.size(); ++i) { double s = 0; for (std::size_t k = 0; k < 512; ++k) s += double(x[i * 512 + k]) * x[i * 512 + k]; r[i] = s / 512 > .001 ? 1.f : 0.f; }
        if (!pour(out, r.data(), r.size() * sizeof(float), true)) break;
    }
    return 0;
}

static bool make(const QString &dir, const QString &args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y " + args);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start();
    return p.waitForFinished(60000) && p.exitCode() == 0;
}

struct Fake {
    std::atomic<int> texts{0}, let{1000};          // let — сколько отрывков можно распознать, дальше ждать
    std::atomic<bool> broken{false};
    std::string name = "подставная";
    neuro::Ears ears() {
        neuro::Ears e;
        e.name = name;
        e.text = [this](neuro::Room &r, const std::vector<float> &, const neuro::Ears::Progress &p) {
            p(.3);
            while (texts >= let) { r.check(); Sleep(2); }
            if (broken) throw std::runtime_error("сломалась");
            ++texts;
            return std::string("Hello, world. How are you?");
        };
        e.times = [](neuro::Room &, const std::vector<float> &, const std::vector<std::string> &w) { std::vector<hear::Times> t; for (std::size_t i = 0; i < w.size(); ++i) t.push_back({300. + 500. * double(i), 700. + 500. * double(i)}); return t; };
        e.together = [](const neuro::Room &) { return true; };
        return e;
    }
};

static void work(MainWindow &w, const QString &dir, const QString &models) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto cues = [&] { return int(now().table(Kind::Cue).size()); };
    const auto lanes = [&] { QStringList r; now().each<Track>([&](const Track &t) { if (t.type == int(TrackType::Subs)) r << QString::fromStdString(t.name); }); r.sort(); return r; };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const char *title) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == title) return QString::fromStdU32String(m.text).isEmpty() ? QStringLiteral("да") : QString::fromStdU32String(m.text); return QString(); };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    auto *button = dynamic_cast<Button *>(w.findChild<QWidget *>(QStringLiteral("auto")));
    CHECK(button);
    if (!button) return;
    const auto press = [&] { QTest::mouseClick(button, Qt::LeftButton); QTest::qWait(20); };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };

    Fake f;
    w.ears = [&f] { return f.ears(); };
    w.importFiles({dir + "/речь.mp4"});
    CHECK(until([&] { return !w.player().empty(); }));
    w.setTab(Tab::Subs);
    CHECK(button->isEnabled() && !button->toolTip().isEmpty());
    bool marked = false;
    for (const MenuItem &m : w.subsMenu()) if (m.text == "На этом компьютере") marked = m.checked && m.enabled;
    CHECK(marked);

    {   // Распознавать нечего
        Project p = now();
        std::vector<Id> sounds;
        p.each<Clip>([&](const Clip &c) { if (p.get<Track>(c.track)->type == int(TrackType::Audio)) sounds.push_back(c.id); });
        CHECK(sounds.size() == 1);
        for (const Id &id : sounds) p.erase<Clip>(id);
        w.workspace().edit(p, "Без звука");
        press();
        CHECK(!told("На звуковых дорожках нет звука из видео.").isEmpty() && !w.library().asking());
        w.commands().trigger("undo");
        QTest::qWait(30);
    }
    // Моделей нет — вопрос с размером
    press();
    CHECK(until([&] { return w.library().asking() != nullptr; }));
    if (auto *a = w.library().asking()) {
        CHECK(a->title() == "Для автосубтитров нужно скачать модели" && a->yes()->text() == "Скачать 4,37 ГБ");
        QTest::qWait(60);
        if (!shots.isEmpty()) a->grab(a->body()).save(shots + "/Автосубтитры-скачать.png");
        a->no()->click();
    }
    QTest::qWait(60);
    CHECK(w.tasks().list().size() == 0 && !w.library().asking());
    for (const char *id : {"qwen3-asr", "aligner-ultra"}) {
        const QString d = models + "/" + id;
        QDir().mkpath(d);
        QFile x(d + "/x");
        CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1);
        CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find(id))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
    }
    w.library().refresh();

    // Ход: окно с отрывком, второй раз — «уже распознаются»
    f.let = 1;
    press();
    CHECK(until([&] { return f.texts == 1 && w.tasks().list().size() == 1; }));
    const int id = w.tasks().list().size() ? w.tasks().list().ordered()[0]->id : 0;
    TaskWindow *t = nullptr;
    CHECK(until([&] { return (t = w.tasks().windowOf(id)) != nullptr; }));
    CHECK(until([&] { return w.tasks().doing(id) == "Распознаю речь, отрывок 2 из 2"; }) && w.tasks().part(id) > .4 && w.tasks().part(id) < .9);
    if (t) { CHECK(t->title() == "Автосубтитры"); QTest::qWait(300); shot(*t, "Автосубтитры-ход"); }
    press();
    CHECK(!told("Автосубтитры уже распознаются — дождитесь конца или отмените задачу.").isEmpty() && w.tasks().list().size() == 1);
    f.let = 1000;
    CHECK(idle() && until([&] { return cues() == 4; }) && step() == "Автосубтитры: 4 реплики" && lanes().size() == 1);
    CHECK(told("Автосубтитры готовы: 4 реплики").startsWith("Распознано на "));
    {
        std::vector<Cue> v;
        now().each<Cue>([&](const Cue &c) { v.push_back(c); });
        std::sort(v.begin(), v.end(), [](const Cue &a, const Cue &b) { return a.start < b.start; });
        CHECK(v.size() == 4 && v[0].text == "Hello, world." && v[1].text == "How are you?" && std::abs(double(v[0].start) / kFlicks - 2.05) < .1 && std::abs(double(v[2].start) / kFlicks - 30.05) < .1);
    }
    shot(w, "Автосубтитры-готово");
    // Тот же звук — сразу, готовые реплики не тронуты
    forget();
    press();
    CHECK(until([&] { return cues() == 8; }) && idle() && f.texts == 2 && lanes().contains("Автосубтитры"));
    CHECK(told("Автосубтитры готовы: 4 реплики") == "Этот звук уже был распознан раньше.");
    w.commands().trigger("undo");
    CHECK(until([&] { return cues() == 4 && lanes().size() == 1; }));

    {   // Остановка: законченный отрывок остаётся
        f.name = "вторая";
        f.texts = 0;
        f.let = 1;
        press();
        CHECK(until([&] { return f.texts == 1 && w.tasks().list().size() == 1; }));
        const int k = w.tasks().list().size() ? w.tasks().list().ordered()[0]->id : 0;
        CHECK(until([&] { return w.tasks().doing(k).contains("отрывок 2"); }));
        w.tasks().askStop(k);
        Question *q = w.tasks().question();
        CHECK(q && q->title() == "Остановить распознавание?");
        if (q) q->buttons()[0]->click();
        CHECK(idle() && until([&] { return cues() == 6; }) && step() == "Автосубтитры: 2 реплики");
        const QString said = told("Автосубтитры остановлены");
        CHECK(said.contains("из 0:40 звука, создано реплик: 2."));
        if (!said.contains("из 0:40")) std::printf("  %s\n", qPrintable(said));
        w.commands().trigger("undo");
        CHECK(until([&] { return cues() == 4; }));
    }
    {   // Пока распознавалось, видео сдвинули
        f.name = "третья";
        f.texts = 0;
        f.let = 1;
        press();
        CHECK(until([&] { return f.texts == 1; }));
        Project p = now();
        std::vector<Clip> all;
        p.each<Clip>([&](const Clip &c) { all.push_back(c); });
        for (Clip &c : all) { c.start += kFlicks; p.put(c); }
        w.workspace().edit(p, "Сдвиг");
        f.let = 1000;
        CHECK(idle() && !told("Пока распознавалась речь, звук в проекте изменился — субтитры не вставлены.").isEmpty() && cues() == 4 && step() == "Сдвиг");
        w.commands().trigger("undo");
        QTest::qWait(30);
    }
    {   // Нейросеть сломалась
        f.name = "четвёртая";
        f.broken = true;
        press();
        CHECK(until([&] { return !told("Не удалось распознать речь.").isEmpty(); }) && idle() && cues() == 4);
        f.broken = false;
    }
    {   // Отрезок I–O: реплики не выходят за него; в тишине речи нет
        f.name = "пятая";
        Project p = now();
        setRangeStart(p, 29 * kFlicks);
        setRangeEnd(p, 33 * kFlicks);
        w.workspace().edit(p, "Отрезок");
        press();
        CHECK(until([&] { return cues() == 6; }) && idle());
        p = now();
        clearRange(p);
        setRangeStart(p, 10 * kFlicks);
        setRangeEnd(p, 20 * kFlicks);
        w.workspace().edit(p, "Тихий отрезок");
        press();
        CHECK(until([&] { return !told("В отрезке I–O речи нет.").isEmpty(); }) && idle() && cues() == 6);
        p = now();
        clearRange(p);
        w.workspace().edit(p, "Без отрезка");
    }
    {   // Закрывают проект: готовое встаёт, потом обычный вопрос о сохранении
        f.name = "шестая";
        f.texts = 0;
        f.let = 1;
        press();
        CHECK(until([&] { return f.texts == 1; }));
        QTest::qWait(50);
        w.close();
        Question *q = w.tasks().question();
        CHECK(q && q->title().startsWith("Идёт распознавание речи, готово "));
        if (q) q->buttons()[0]->click();
        CHECK(until([&] { return w.workspace().question() != nullptr; }) && cues() == 8);
        if (w.workspace().question()) w.workspace().question()->buttons()[1]->click();
        QTest::qWait(60);
    }
}

int autosubsPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    // Гудки на 2–6 и 30–34 секундах вместо голоса
    CHECK(make(temp.path(), "-f lavfi -i testsrc=s=640x360:r=25:d=40 -f lavfi -i \"aevalsrc='0.3*sin(2*PI*440*t)*(between(t,2,6)+between(t,30,34))':d=40:s=48000\" -c:v libx264 -preset ultrafast -pix_fmt yuv420p -c:a aac речь.mp4"));
    sound::SpeechStore::setHelper(QCoreApplication::applicationFilePath().toStdWString());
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
        work(w, temp.path(), temp.path() + "/модели");
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Автосубтитры в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
