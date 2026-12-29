// «Автосубтитры» в настоящем окне: проверки, вопрос о моделях, ход, вставка, остановка, сбои. Нейросети и поиск речи — подставные.
#include "app.h"
#include "dictation.h"
#include "mainwindow.h"
#include "keywindow.h"
#include "servicewire.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mutex>
#include <thread>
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

static void services(MainWindow &w, Settings &s);
static void naming(MainWindow &w, Settings &s, const QString &models);
static void translating(MainWindow &w, Settings &s);
static void work(MainWindow &w, Settings &s, const QString &dir, const QString &models) {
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
    {   // Остановили, пока ждали видеокарту
        std::atomic<bool> hold{true};
        TaskSpec z;
        z.lane = TaskLane::Gpu;
        z.kind = "speech";
        z.window = false;
        z.work = [&](TaskControl &c) { while (hold && !c.stopped()) Sleep(2); };
        w.tasks().start(std::move(z));
        f.name = "очередь";
        press();
        CHECK(until([&] { return w.tasks().list().size() == 2; }));
        const auto all = w.tasks().list().ordered();
        for (const auto *x : all) if (x->waiting) { w.tasks().stop(x->id); break; }
        CHECK(until([&] { return w.tasks().list().size() == 1; }) && !told("Автосубтитры остановлены").isEmpty() && cues() == 4);
        hold = false;
        CHECK(idle());
        forget();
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
    naming(w, s, models);
    services(w, s);
    translating(w, s);
    w.ears = [&f] { return f.ears(); };
    {   // Закрывают проект: готовое встаёт, потом обычный вопрос о сохранении
        f.name = "шестая";
        f.texts = 0;
        f.let = 1;
        press();
        CHECK(until([&] { const auto l = w.tasks().list().ordered(); return f.texts == 1 && l.size() == 1 && w.tasks().doing(l[0]->id).contains("отрывок 2"); }));
        w.close();
        Question *q = w.tasks().question();
        CHECK(q && q->title().startsWith("Идёт распознавание речи, готово "));
        if (q) q->buttons()[0]->click();
        CHECK(until([&] { return w.workspace().question() != nullptr; }) && cues() == 2);
        if (w.workspace().question()) w.workspace().question()->buttons()[1]->click();
        QTest::qWait(60);
    }
}

static const char *kGroqSaid = R"({"segments":[{"start":0,"end":9,"text":" Good morning. Bye."}],"words":[{"word":"Good","start":2,"end":2.4},{"word":"morning","start":2.4,"end":3},{"word":"Bye","start":30.5,"end":31}]})";
// Сервисы: ключ, выбор, ход, ошибки, обрыв связи с продолжением на компьютере
// «Кто говорит»: при распознавании на компьютере и в готовых субтитрах. Речь в ролике — на 2-й и 30-й секунде
static void naming(MainWindow &w, Settings &s, const QString &models) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const char *title) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == title) return true; return false; };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };
    const auto item = [&](const char *text) { for (const MenuItem &m : w.subsMenu()) if (m.text == text) return m; return MenuItem(); };
    const auto who = [&](bool late) { QStringList r; now().each<Cue>([&](const Cue &c) { if ((c.start > 20 * kFlicks) != late) return; const auto p = speakerOf(now(), c); const QString n = p ? QString::fromStdString(p->name) : QStringLiteral("никто"); if (!r.contains(n)) r << n; }); r.sort(); return r.join(QLatin1Char(',')); };
    static Fake f;                                 // живёт и после этой части: следующая до своей подставной зовёт её же
    f.name = "пятая";
    w.ears = [] { return f.ears(); };
    std::atomic<int> calls{0}, let{1000}, known{0};
    std::atomic<bool> broken{false}, silent{false};
    w.voices = [&] {
        return neuro::VoiceNet([&](const neuro::VoiceSound &v, const std::vector<neuro::VoiceSpans> &ask, std::stop_token stop, const std::function<void(double)> &p) {
            p(.4);
            while (calls >= let) { if (stop.stop_requested()) throw neuro::Stopped(); Sleep(2); }
            ++calls;
            known = int(ask.size());
            if (broken) throw neuro::Trouble(neuro::Trouble::Failed, "сломалась");
            neuro::VoiceAnswer r;
            r.known.assign(ask.size(), {});
            if (silent) return r;
            const std::int64_t half = 16000 * 20;
            r.voices.parts = {{16000, half, 0}, {half, v.samples, 1}};
            r.voices.prints = {{1, 0, 0}, {0, 1, 0}};
            return r;
        });
    };
    Project bare = now();
    std::vector<Id> all;
    bare.each<Cue>([&](const Cue &c) { all.push_back(c.id); });
    CHECK(!all.empty() && persons(now()).empty());

    // Модели нет — вопрос; пункт меню живой
    CHECK(item("Определить в готовых субтитрах").enabled && item("Определять при распознавании").enabled);
    item("Определить в готовых субтитрах").run();
    CHECK(until([&] { return w.library().asking() != nullptr; }));
    if (auto *a = w.library().asking()) {
        CHECK(a->title() == "Чтобы определить, кто говорит, нужно скачать модель" && a->yes()->text() == "Скачать 33 МБ");
        if (a->yes()->text() != "Скачать 33 МБ") std::printf("  %s\n", qPrintable(a->yes()->text()));
        QTest::qWait(60);
        if (!shots.isEmpty()) a->grab(a->body()).save(shots + "/Кто-говорит-скачать.png");
        a->no()->click();
    }
    QTest::qWait(60);
    const QString d = models + "/community-1";
    QDir().mkpath(d);
    { QFile x(d + "/x"); CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1); }
    CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("community-1"))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
    w.library().refresh();

    // Готовые субтитры: ход, второй раз — «уже определяются», остановка ничего не меняет
    let = 0;
    item("Определить в готовых субтитрах").run();
    CHECK(until([&] { return w.tasks().list().size() == 1; }));
    const int id = w.tasks().list().size() ? w.tasks().list().ordered()[0]->id : 0;
    CHECK(until([&] { return w.tasks().part(id) > .3; }));
    TaskWindow *t = nullptr;
    CHECK(until([&] { return (t = w.tasks().windowOf(id)) != nullptr; }));
    if (t) { CHECK(t->title() == "Кто говорит"); QTest::qWait(300); shot(*t, "Кто-говорит-ход"); }
    item("Определить в готовых субтитрах").run();
    CHECK(until([&] { return told("Говорящие уже определяются — дождитесь конца или отмените задачу."); }));
    w.tasks().askStop(id);
    if (Question *q = w.tasks().question()) { CHECK(q->title() == "Остановить определение говорящих?"); q->buttons()[0]->click(); }
    CHECK(idle() && persons(now()).empty());
    let = 1000;
    item("Определить в готовых субтитрах").run();
    CHECK(until([&] { return persons(now()).size() == 2; }) && idle() && step() == "Кто говорит");
    CHECK(who(false) == "Персонаж 1" && who(true) == "Персонаж 2" && told(qPrintable(QStringLiteral("Персонажей: 2, реплик: %1.").arg(all.size()))));
    shot(w, "Кто-говорит-готово");
    // Второй раз — те же люди, шага нет
    const int was = calls;
    forget();
    item("Определить в готовых субтитрах").run();
    CHECK(until([&] { return told(qPrintable(QStringLiteral("Персонажей: 2, реплик: %1.").arg(all.size()))); }));      // ничего не изменилось, но итог сказан
    CHECK(idle() && persons(now()).size() == 2 && calls == was);           // тот же звук уже слушали
    w.commands().trigger("undo");
    CHECK(until([&] { return persons(now()).empty(); }));

    {   // Все реплики заперты — пункт серый
        Project p = now();
        p.each<Track>([&](const Track &x) { if (x.type == int(TrackType::Subs)) { Track y = x; y.locked = true; p.put(y); } });
        w.workspace().edit(p, "Замок");
        CHECK(!item("Определить в готовых субтитрах").enabled);
        w.commands().trigger("undo");
        QTest::qWait(30);
    }
    {   // Сломалась; речи нет. Отрезок другой, чтобы не взялось готовое
        const auto range = [&](int to) { Project p = now(); setRangeStart(p, kFlicks); setRangeEnd(p, to * kFlicks); w.workspace().edit(p, "Отрезок"); };
        range(38);
        broken = true;
        item("Определить в готовых субтитрах").run();
        CHECK(until([&] { return told("Не удалось определить, кто говорит."); }) && idle() && persons(now()).empty());
        broken = false;
        silent = true;
        forget();
        range(37);
        item("Определить в готовых субтитрах").run();
        CHECK(until([&] { return told("В отрезке I–O речи нет."); }) && idle() && persons(now()).empty());
        silent = false;
        Project p = now();
        clearRange(p);
        w.workspace().edit(p, "Без отрезка");
    }
    // При распознавании: всё одним шагом. Не вышло — реплики без персонажей
    auto *button = dynamic_cast<Button *>(w.findChild<QWidget *>(QStringLiteral("auto")));
    item("Определять при распознавании").run();
    CHECK(s.value("asrWho").toBool() && item("Определять при распознавании").checked);
    { Project p = now(); for (const Id &x : all) p.erase<Cue>(x); w.workspace().edit(p, "Пусто"); }
    CHECK(!item("Определить в готовых субтитрах").enabled);
    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(until([&] { return persons(now()).size() == 2; }) && idle() && step().startsWith("Автосубтитры: "));
    CHECK(who(false) == "Персонаж 1" && who(true) == "Персонаж 2");
    now().each<Person>([&](const Person &x) { CHECK(printsOf(x).size() == 1); });
    w.commands().trigger("undo");
    CHECK(until([&] { return persons(now()).empty(); }));
    { Project p = now(); setRangeStart(p, kFlicks); setRangeEnd(p, 36 * kFlicks); w.workspace().edit(p, "Отрезок"); }
    broken = true;
    forget();
    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(until([&] { return told("Субтитры готовы, но определить говорящих не получилось."); }) && idle() && now().table(Kind::Cue).size() && persons(now()).empty());
    s.set("asrWho", false);
    w.workspace().edit(bare, "Как было");
    QTest::qWait(30);
    forget();
}

static void services(MainWindow &w, Settings &s) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto cues = [&] { return int(now().table(Kind::Cue).size()); };
    const auto told = [&](const char *title) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith(title)) return QString::fromStdU32String(m.text).isEmpty() ? QStringLiteral("да") : QString::fromStdU32String(m.text); return QString(); };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };
    auto *button = dynamic_cast<Button *>(w.findChild<QWidget *>(QStringLiteral("auto")));
    const auto press = [&] { QTest::mouseClick(button, Qt::LeftButton); QTest::qWait(20); };
    const auto pick = [&](const char *text) { for (const MenuItem &m : w.subsMenu()) if (m.text == text && m.run) return m.run(); CHECK(!"нет пункта"); };
    const auto marked = [&] { for (const MenuItem &m : w.subsMenu()) if (m.checked) return m.text; return QString(); };
    std::mutex lock;
    std::vector<hear::Answer> answers;
    std::vector<hear::Ask> asks;
    std::atomic<int> count{0};
    std::atomic<bool> wait{false};
    w.serviceSecond = 1;
    w.wire = [&](const hear::Ask &a, std::stop_token stop) -> hear::Answer {
        while (wait && !stop.stop_requested()) Sleep(2);
        std::lock_guard g(lock);
        asks.push_back({a.url, a.key});
        const auto i = std::size_t(count++);
        return answers[std::min(i, answers.size() - 1)];
    };
    const auto serve = [&](std::vector<hear::Answer> a) { std::lock_guard g(lock); answers = std::move(a); asks.clear(); count = 0; };
    {   // Всё убрать: счёт реплик с нуля
        Project p = now();
        std::vector<Id> all;
        p.each<Cue>([&](const Cue &c) { all.push_back(c.id); });
        for (const Id &id : all) p.erase<Cue>(id);
        w.workspace().edit(p, "Чисто");
    }
    // Без ключа — окно; «Отмена» ничего не меняет
    pick("Groq");
    QPointer<KeyWindow> k = w.keyWindow();
    CHECK(k && k->isVisible() && k->title() == "Ключ Groq" && !k->okButton()->isEnabled() && marked() == "На этом компьютере");
    if (!k) return;
    QTest::qWait(60);
    if (!shots.isEmpty()) k->grab(k->body()).save(shots + "/Ключ-Groq.png");
    QString opened;
    w.openUrl = [&](const QString &u) { opened = u; };
    for (Button *b : k->links()) QTest::mouseClick(b, Qt::LeftButton);
    CHECK(opened == "https://console.groq.com/keys");
    QTest::mouseClick(k->cancelButton(), Qt::LeftButton);
    CHECK(until([&] { return !k; }) && w.asrWhere() == "here");
    pick("Groq");
    k = w.keyWindow();
    CHECK(k);
    if (!k) return;
    QTest::keyClicks(k->field(), " gsk_test_1 ");
    CHECK(k->okButton()->isEnabled() && k->field()->echoMode() == QLineEdit::Normal);
    QTest::keyClick(k->field(), Qt::Key_Return);
    CHECK(until([&] { return !k; }) && s.secret("groq") == "gsk_test_1" && marked() == "Groq" && button->toolTip().contains("Groq"));
    CHECK(until([&] { return !told("Автосубтитры будут распознаваться онлайн через Groq.").isEmpty(); }));
    // Распознать; модели сервису не нужны
    serve({{200, kGroqSaid}});
    wait = true;
    press();
    CHECK(until([&] { return w.tasks().list().size() == 1; }));
    const int id = w.tasks().list().size() ? w.tasks().list().ordered()[0]->id : 0;
    CHECK(until([&] { return w.tasks().doing(id) == "Отправляю в Groq"; }));
    wait = false;
    CHECK(idle() && until([&] { return cues() == 2; }) && told("Автосубтитры готовы: 2 реплики").startsWith("Распознано на сервере Groq за "));
    CHECK(asks.size() == 1 && asks[0].key == "Bearer gsk_test_1");
    w.commands().trigger("undo");
    // Ключ не подошёл; лимит — другой отрезок, чтобы не взять готовое
    const auto range = [&](double a, double b) { Project p = now(); clearRange(p); setRangeStart(p, std::int64_t(a * double(kFlicks))); setRangeEnd(p, std::int64_t(b * double(kFlicks))); w.workspace().edit(p, "Отрезок"); };
    range(1, 35);
    serve({{401, "{}"}});
    press();
    CHECK(until([&] { return !told("Groq не принял ключ.").isEmpty(); }) && idle() && cues() == 0);
    serve({{429, "", "", 1800}});
    press();
    CHECK(until([&] { return !told("Бесплатный лимит Groq исчерпан, продолжить можно примерно через 30 мин.").isEmpty(); }) && idle());
    // Нет связи: вопрос, дальше — на этом компьютере
    Fake f;
    f.name = "после обрыва";
    w.ears = [&f] { return f.ears(); };
    serve({{0}});
    press();
    CHECK(until([&] { return w.subsQuestion() != nullptr; }) && idle());
    if (Question *q = w.subsQuestion()) {
        CHECK(q->title() == "Нет связи с Groq — похоже, интернета нет" && q->text() == "Распознать на этом компьютере?" && q->buttons().size() == 2);
        QTest::qWait(60);
        if (!shots.isEmpty()) q->grab(q->body()).save(shots + "/Нет-связи.png");
        for (Button *b : q->buttons()) if (b->text() == "Распознать на компьютере") { b->click(); break; }
    }
    CHECK(until([&] { return cues() == 4; }) && idle() && f.texts == 2 && w.asrWhere() == "groq");     // выбор не меняется
    w.commands().trigger("undo");
    // AssemblyAI с уточнением времени слов: слова — от сервиса, время — от подставной нейросети
    CHECK(s.setSecret("assemblyai", "ключ"));
    pick("AssemblyAI");
    s.set("asrWords", true);
    CHECK(marked() == "AssemblyAI" && !w.keyWindow());
    forget();
    serve({{200, R"({"upload_url":"https://x/1"})"}, {200, R"({"id":"1"})"}, {200, R"({"status":"completed","words":[{"text":"One","start":1500,"end":1800},{"text":"two.","start":1900,"end":2200}]})"}});
    press();
    CHECK(until([&] { return cues() == 1; }) && idle());
    const QString said = told("Автосубтитры готовы: 1 реплика");
    CHECK(said.startsWith("Распознано на сервере AssemblyAI, время слов — на "));
    if (!said.startsWith("Распознано на сервере AssemblyAI, время")) std::printf("  %s\n", qPrintable(said));
    w.commands().trigger("undo");
    // Галочка «Определять, кто говорит»: сервис отметил двоих — два персонажа, всё одним шагом
    s.set("asrWords", false);
    pick("Определять при распознавании");
    CHECK(s.value("asrWho").toBool());
    forget();
    { Project p = now(); clearRange(p); setRangeStart(p, 5 * kFlicks); setRangeEnd(p, 15 * kFlicks); w.workspace().edit(p, "Другой отрезок"); }       // у прежнего текст уже есть, без меток
    serve({{200, R"({"upload_url":"https://x/1"})"}, {200, R"({"id":"1"})"}, {200, R"({"status":"completed","words":[{"text":"One","start":1500,"end":1800,"speaker":"A"},{"text":"two","start":1900,"end":2200,"speaker":"B"}]})"}});
    press();
    CHECK(until([&] { return cues() == 2; }) && idle() && persons(now()).size() == 2);
    now().each<Cue>([&](const Cue &c) { CHECK(speakerOf(now(), c) && speakerOf(now(), c)->name == (c.text == "One" ? "Персонаж 1" : "Персонаж 2")); });
    w.commands().trigger("undo");
    CHECK(persons(now()).empty());
    s.set("asrWho", false);
    {
        Project p = now();
        clearRange(p);
        w.workspace().edit(p, "Без отрезка");
    }
    s.set("asrWhere", "here");
    s.set("asrWords", false);
}

// «Перевести»: выбор способа, чат по частям, отмена, DeepL
static void translating(MainWindow &w, Settings &s) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto told = [&](const char *title) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith(title)) return true; return false; };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };
    auto *button = dynamic_cast<Button *>(w.findChild<QWidget *>(QStringLiteral("translate")));
    CHECK(button);
    if (!button) return;
    std::vector<Id> ids;
    const auto fill = [&](int count) {
        Project p = now();
        std::vector<Id> old;
        p.each<Cue>([&](const Cue &c) { old.push_back(c.id); });
        for (const Id &id : old) p.erase<Cue>(id);
        Id lane;
        p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Subs) && !t.locked && !lane) lane = t.id; });
        ids.clear();
        for (int i = 0; i < count; ++i) {
            Cue c;
            c.id = Id::make();
            c.track = lane;
            c.start = i * kFlicks / 5;
            c.end = c.start + kFlicks / 5;
            c.text = "Line " + std::to_string(i + 1);
            if (!i) { RichText r; WordLook k; k.bold = true; r.add("Line", k); c.words = toJson(r.words); }
            ids.push_back(c.id);
            p.put(c);
        }
        w.workspace().edit(p, "Реплики");
    };
    const auto text = [&](int i) { const auto c = now().get<Cue>(ids[std::size_t(i)]); return c ? c->text : std::string(); };
    fill(0);
    CHECK(until([&] { return !button->isEnabled(); }));
    fill(102);
    CHECK(until([&] { return button->isEnabled(); }));
    QTest::mouseClick(button, Qt::LeftButton);
    QPointer<TranslateWindow> t = w.translateWindow();
    CHECK(t && t->title() == "Перевести 102 реплики на русский" && t->way() == TranslateWindow::ChatGpt && !t->field()->isVisible() && t->card(TranslateWindow::Here)->isEnabled());
    if (!t) return;
    QTest::qWait(60);
    if (!shots.isEmpty()) t->grab(t->body()).save(shots + "/Перевести.png");
    CHECK(s.setSecret("deepl", ""));
    QTest::mouseClick(t->card(TranslateWindow::DeepL), Qt::LeftButton);
    CHECK(t->field()->isVisible() && !t->okButton()->isEnabled());
    if (!shots.isEmpty()) t->grab(t->body()).save(shots + "/Перевести-DeepL.png");
    QTest::mouseClick(t->cancelButton(), Qt::LeftButton);
    CHECK(until([&] { return !t; }) && s.value("translateWay").isUndefined());
    {   // Выделены реплики — переводятся только они, даже одна; сняли выделение — все
        w.timeline()->setPicked({ids[4], ids[7], ids[50]});
        QTest::mouseClick(button, Qt::LeftButton);
        QPointer<TranslateWindow> v = w.translateWindow();
        CHECK(v && v->title() == "Перевести 3 реплики на русский");
        if (v) QTest::mouseClick(v->okButton(), Qt::LeftButton);
        CHECK(until([&] { return w.translateChatWindow() != nullptr; }));
        if (QPointer<ChatWindow> k = w.translateChatWindow()) { CHECK(k->parts() == 1 && k->head() == "Часть 1 из 1, выделенных реплик: 3"); k->close(); }
        CHECK(until([&] { return !w.translateChatWindow(); }));
        w.timeline()->setPicked({ids[4]});
        QTest::mouseClick(button, Qt::LeftButton);
        v = w.translateWindow();
        CHECK(v && v->title() == "Перевести 1 реплику на русский");
        if (v) QTest::mouseClick(v->cancelButton(), Qt::LeftButton);
        CHECK(until([&] { return !v; }));
        w.timeline()->setPicked({});
        s.remove("translateWay");
    }
    // Чат: 102 реплики — две части
    QTest::mouseClick(button, Qt::LeftButton);
    t = w.translateWindow();
    CHECK(t);
    if (!t) return;
    QTest::mouseClick(t->okButton(), Qt::LeftButton);
    CHECK(until([&] { return w.translateChatWindow() != nullptr; }));
    QPointer<ChatWindow> c = w.translateChatWindow();
    if (!c) return;
    QString copied, site, answer;
    c->putText = [&](const QString &x) { copied = x; };
    c->takeText = [&] { return answer; };
    w.openUrl = [&](const QString &u) { site = u; };
    CHECK(c->title() == "Перевод через ChatGPT" && c->parts() == 2 && c->head() == "Часть 1 из 2, реплики 1–100" && !c->button(4)->isEnabled() && !c->button(5)->isEnabled() && c->button(6)->isEnabled());
    QTest::mouseClick(c->button(0), Qt::LeftButton);
    QTest::mouseClick(c->button(1), Qt::LeftButton);
    CHECK(copied.startsWith("Переведи субтитры") && copied.contains("<span id=…>") && copied.contains("Это часть 1 из 2") && copied.contains("\n[1] <b>Line</b> 1\n[2] Line 2\n") && !copied.contains("[101]") && site == "https://chatgpt.com/" && c->button(0)->text() == "Скопировать ещё раз");
    answer = "что-то не то";
    QTest::mouseClick(c->button(2), Qt::LeftButton);
    CHECK(c->status().startsWith("Не вижу строк") && !c->button(4)->isEnabled() && c->unapplied());
    answer = "```\n[1] <b>Строка</b> 1\n[2] Строка 2\n```";
    QTest::mouseClick(c->button(2), Qt::LeftButton);
    CHECK(c->status().startsWith("Распознано 2 из 100. Нет реплик: 3, 4, 5") && c->status().contains("17…") && c->button(4)->isEnabled());
    QTest::qWait(60);
    if (!shots.isEmpty()) c->grab(c->body()).save(shots + "/Чат.png");
    // Закрывают проект — ответ не вставлен
    w.commands().trigger("new");
    CHECK(until([&] { return w.subsQuestion() != nullptr; }));
    if (w.subsQuestion()) { CHECK(w.subsQuestion()->title() == "Ответ ChatGPT не применён. Закрыть окно?"); w.subsQuestion()->close(); }
    QTest::qWait(30);
    CHECK(c && w.workspace().hasProject());
    if (!c) return;
    QTest::mouseClick(c->button(4), Qt::LeftButton);
    CHECK(text(0) == "Строка 1" && text(1) == "Строка 2" && text(2) == "Line 3" && now().get<Cue>(ids[0])->original == "Line 1" && !now().get<Cue>(ids[0])->words.isNull() && c && c->part() == 1 && c->translated(0) && !c->unapplied());
    if (!c) return;
    w.commands().trigger("undo");
    CHECK(text(0) == "Line 1" && !c->translated(0));
    w.commands().trigger("redo");
    CHECK(text(0) == "Строка 1" && c->translated(0));
    QTest::mouseClick(button, Qt::LeftButton);         // открыт чат — он и выходит вперёд
    CHECK(w.translateChatWindow() == c && !w.translateWindow());
    answer = "[101] Сто один\n[102] Сто два";
    QTest::mouseClick(c->button(2), Qt::LeftButton);
    CHECK(c->status() == "Распознаны все 2 реплики");
    QTest::mouseClick(c->button(4), Qt::LeftButton);
    CHECK(until([&] { return !c; }) && text(101) == "Сто два");        // всё переведено — окно закрылось
    // DeepL: пачки по 40, одну реплику правят во время перевода
    fill(50);
    std::atomic<int> count{0};
    std::atomic<bool> wait{true};
    std::atomic<int> code{200};
    w.wire = [&](const hear::Ask &a, std::stop_token stop) -> hear::Answer {
        const int n = count++;
        while (wait && !stop.stop_requested()) Sleep(2);
        if (code != 200 && n) return {code};
        Json j;
        Json::parse(a.body, j);
        std::string all;
        for (const Json &x : j["text"].array()) all += (all.empty() ? "" : ",") + Json(Json::Object{{"text", "RU " + x.toString()}}).dump();
        return {200, "{\"translations\":[" + all + "]}"};
    };
    const auto deepl = [&](const char *key) {
        QTest::mouseClick(button, Qt::LeftButton);
        QPointer<TranslateWindow> v = w.translateWindow();
        if (!v) return false;
        QTest::mouseClick(v->card(TranslateWindow::DeepL), Qt::LeftButton);
        if (key) QTest::keyClicks(v->field(), key);
        QTest::mouseClick(v->okButton(), Qt::LeftButton);
        return until([&] { return w.tasks().list().size() == 1; });
    };
    CHECK(deepl(" k:fx ") && s.secret("deepl") == "k:fx" && s.value("translateWay").toString() == "deepl");
    CHECK(until([&] { return count == 1; }));
    { Project p = now(); Cue q = *p.get<Cue>(ids[3]); q.text = "Changed"; p.put(q); w.workspace().edit(p, "Правка"); }
    wait = false;
    CHECK(idle() && until([&] { return told("Переведено реплик: 49, пропущено 1"); }) && count == 2);
    CHECK(text(0) == "RU Line 1" && text(3) == "Changed" && text(49) == "RU Line 50" && !now().get<Cue>(ids[0])->words.isNull());
    w.commands().trigger("undo");
    CHECK(text(0) == "Line 1" && text(49) == "Line 50");
    // Лимит на второй пачке: первая остаётся
    count = 0;
    code = 456;
    wait = true;                                       // иначе задача кончится раньше, чем её увидят
    const bool began = deepl(nullptr);
    wait = false;
    CHECK(began && idle() && until([&] { return told("Бесплатные 500 000 знаков DeepL"); }) && text(39) == "RU Line 40" && text(40) == "Line 41");
    w.commands().trigger("undo");
    // Перевод пришёл в открытую реплику: текст не меняли — остаётся перевод
    code = 200;
    count = 0;
    wait = true;
    fill(6);
    CHECK(deepl(nullptr));
    w.cueList()->edit(ids[0]);
    wait = false;
    CHECK(idle() && until([&] { return text(0) == "RU Line 1"; }) && !w.cueList()->editor());
    w.cueList()->finish(true);
    CHECK(text(0) == "RU Line 1");
    w.commands().trigger("undo");
    {   // Связь пропала: «Перевести без интернета?»
        w.wire = [](const hear::Ask &, std::stop_token) -> hear::Answer { return {0}; };
        QTest::mouseClick(button, Qt::LeftButton);
        QPointer<TranslateWindow> v = w.translateWindow();
        CHECK(v);
        if (v) { QTest::mouseClick(v->card(TranslateWindow::DeepL), Qt::LeftButton); QTest::mouseClick(v->okButton(), Qt::LeftButton); }
        Question *q = nullptr;
        CHECK(until([&] { for (QWidget *x : QApplication::topLevelWidgets()) if (auto *z = dynamic_cast<Question *>(x); z && z->isVisible() && z->title().startsWith("Нет связи с DeepL")) q = z; return q != nullptr; }, 30000));
        if (q) q->buttons()[0]->click();
        QTest::qWait(60);
    }
    // Без интернета: модели нет — вопрос с размером
    s.set("offlineModel", "hy-mt3-1.8b");
    fill(6);
    const auto here = [&] {
        QTest::mouseClick(button, Qt::LeftButton);
        QPointer<TranslateWindow> v = w.translateWindow();
        if (!v) return false;
        QTest::mouseClick(v->card(TranslateWindow::Here), Qt::LeftButton);
        QTest::mouseClick(v->okButton(), Qt::LeftButton);
        return until([&] { return !v; });
    };
    CHECK(here() && until([&] { return w.library().asking() != nullptr; }));
    if (auto *a = w.library().asking()) { CHECK(a->title() == "Для перевода нужно скачать нейросеть" && a->yes()->text() == "Скачать 1,35 ГБ"); a->no()->click(); }
    QTest::qWait(60);
    CHECK(w.tasks().list().size() == 0 && text(0) == "Line 1");
    {   // Модель «есть», переводит подставная
        const QString d = w.library().folder(Library::Models) + "/hy-mt3-1.8b";
        QDir().mkpath(d);
        QFile x(d + "/x");
        CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1);
        x.close();
        CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("hy-mt3-1.8b"))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
        w.library().refresh();
        CHECK(until([&] { return w.library().item(w.library().find("hy-mt3-1.8b")).state == Library::State::Ready; }));
        bool broken = false;
        w.tongue = [&broken] { neuro::Tongue v; v.say = [&broken](neuro::Room &, const std::string &q, int) { if (broken) throw std::runtime_error("нет"); return "Перевод: RU " + q.substr(q.rfind('\n') + 1); }; return v; };
        const_cast<MessageCenter &>(w.messages().center()).clear();
        CHECK(here() && until([&] { return told("Переведено реплик: 6"); }) && idle() && text(1) == "RU Line 2" && now().get<Cue>(ids[1])->original == "Line 2" && s.value("translateWay").toString() == "here");
        w.commands().trigger("undo");
        CHECK(text(5) == "Line 6");
        broken = true;
        CHECK(here() && until([&] { return told("Нейросеть не запустилась."); }) && idle() && text(0) == "Line 1");
        w.tongue = {};
    }
    s.set("translateWay", "chatgpt");
    fill(0);
}

// Настоящий запрос по сети: сервер на этом же компьютере
static void network() {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(listener, reinterpret_cast<sockaddr *>(&a), sizeof a);
    int n = sizeof a;
    getsockname(listener, reinterpret_cast<sockaddr *>(&a), &n);
    listen(listener, 5);
    std::vector<QByteArray> got;
    std::mutex lock;
    const std::vector<QByteArray> say{"HTTP/1.1 429 X\r\nRetry-After: 7.5\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok", "HTTP/1.1 302 X\r\nLocation: http://127.0.0.1:9/чужой\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", ""};
    std::thread t([&] {
        for (const QByteArray &r : say) {
            const SOCKET c = accept(listener, nullptr, nullptr);
            if (c == INVALID_SOCKET) return;
            QByteArray q;
            std::vector<char> b(1 << 16);
            for (qsizetype need = -1; need < 0 || q.size() < need;) {
                const int k = recv(c, b.data(), int(b.size()), 0);
                if (k <= 0) break;
                q.append(b.data(), k);
                if (const auto end = q.indexOf("\r\n\r\n"); need < 0 && end >= 0) { const auto i = q.toLower().indexOf("content-length:"); need = end + 4 + (i < 0 ? 0 : q.mid(i + 15, q.indexOf('\r', i) - i - 15).trimmed().toLongLong()); }
            }
            { std::lock_guard g(lock); got.push_back(q); }
            if (r.isEmpty()) { while (recv(c, b.data(), int(b.size()), 0) > 0) {} } else ::send(c, r.constData(), int(r.size()), 0);     // последний молчит, пока не бросят
            closesocket(c);
        }
    });
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port)) + "/v1?x=1";
    const hear::Wire wire = serviceWire();
    hear::Answer r = wire({url, "Bearer 1", "audio/wav", std::string(300000, 'a'), true, 5000}, {});
    CHECK(r.code == 429 && r.retryAfter == 7.5 && r.body == "ok");
    r = wire({url, "2", {}, {}, false, 5000}, {});
    CHECK(r.code == 302);                          // ключ на чужой адрес не уходит
    std::stop_source stop;
    std::thread later([&] { Sleep(300); stop.request_stop(); });
    QElapsedTimer e;
    e.start();
    r = wire({url, "3", {}, "x", true, 20000}, stop.get_token());
    CHECK(!r.code && e.elapsed() < 3000);
    later.join();
    t.join();
    closesocket(listener);
    CHECK(got.size() == 3 && got[0].startsWith("POST /v1?x=1") && got[0].contains("Authorization: Bearer 1") && got[0].contains("Content-Type: audio/wav") && got[0].size() > 300000 && got[1].startsWith("GET "));
    r = wire({url, "4", {}, {}, false, 3000}, {});
    CHECK(!r.code && r.why.empty());               // никто не слушает — нет связи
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
    CHECK(make(temp.path(), "-f lavfi -i testsrc=s=640x360:r=25:d=40 -f lavfi -i \"aevalsrc='0.3*sin(2*PI*440*t)*(between(t,2,6)+between(t,30,34))':d=40:s=48000\" -c:v libopenh264 -b:v 1M -pix_fmt yuv420p -c:a aac речь.mp4"));
    network();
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
        work(w, s, temp.path(), temp.path() + "/модели");
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Автосубтитры в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
