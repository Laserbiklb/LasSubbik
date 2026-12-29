// «Улучшить голос» в настоящем окне: что нашлось, варианты, «Подробнее», несколько голосов, модель, «Было / Стало», задача, отмена.
#include "app.h"
#include "files.h"
#include "http.h"
#include "fitmark.h"
#include "library.h"
#include "mainwindow.h"
#include "montage.h"
#include "splitting.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QScreen>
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
static constexpr double kTau = 6.28318530717958647693;
static std::uint32_t seed = 1;
static double noise() { seed = seed * 1664525u + 1013904223u; return double(seed) / 2147483648. - 1; }

// Речь: слова с тоном и паузы по 0,6 с. С hiss в каждом слове есть «с»
static std::vector<float> speech(double seconds, double hz, double loud, double hiss = 0) {
    std::vector<float> s;
    double phase = 0, was = 0;
    for (int i = 0; i < int(seconds * 48000); ++i) {
        const double t = double(i) / 48000, f = hz * (1 + .08 * std::sin(kTau * .7 * t)), part = std::fmod(t, 2.);
        phase += f / 48000;
        double v = 0;
        if (part < 1.4) {
            const double k = std::fmod(part, .35), e = k < .24 ? std::pow(std::sin(kTau / 2 * k / .24), .6) * std::min({1., k / .012, (.24 - k) / .012}) : 0;
            if (k < .24) for (int h = 1; h * f < 7000; ++h) { const double x = h * f; v += std::sin(kTau * phase * h) * (1 / (1 + std::pow((x - 500) / 350, 2)) + .5 / (1 + std::pow((x - 1500) / 350, 2)) + .2 / (1 + std::pow((x - 2800) / 500, 2)) + .02); }
            v *= e * .22;
            if (k >= .24) { const double n = noise(); v += hiss * (n - was) * .5 * std::sin(kTau / 2 * (k - .24) / .11); was = n; }
        }
        s.push_back(float(v * loud)); s.push_back(s.back());
    }
    return s;
}

static void wav(const QString &path, const std::vector<float> &s) {
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    const auto n = quint32(s.size() * 2);
    const auto u32 = [&](quint32 v) { f.write(reinterpret_cast<const char *>(&v), 4); };
    const auto u16 = [&](quint16 v) { f.write(reinterpret_cast<const char *>(&v), 2); };
    f.write("RIFF"); u32(36 + n); f.write("WAVEfmt "); u32(16); u16(1); u16(2); u32(48000); u32(48000 * 4); u16(4); u16(16); f.write("data"); u32(n);
    QByteArray b(int(n), 0);
    auto *o = reinterpret_cast<qint16 *>(b.data());
    for (std::size_t i = 0; i < s.size(); ++i) o[i] = qint16(qBound(-32767.f, s[i] * 32767.f, 32767.f));
    f.write(b);
}

// Чистка: тише в паузах — здесь просто половина звука, чтобы её было видно
struct FakeClean {
    std::atomic<int> calls{0}, hold{0};
    std::atomic<bool> broken{false};
    MainWindow::VoiceTool tool() {
        return [this](std::int64_t length, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &say, std::stop_token stop, MainWindow::VoiceMade &made) {
            ++calls;
            std::vector<float> s(48000 * 2);
            for (std::int64_t at = 0; at < length;) {
                while (hold && at) { if (stop.stop_requested()) return false; Sleep(2); }
                if (broken) throw std::runtime_error("не вышло");
                const int n = int(std::min<std::int64_t>(48000, length - at));
                if (stop.stop_requested() || !read(at, s.data(), n)) return false;
                for (float &x : s) x /= 2;
                if (!write(s.data(), n)) return false;
                at += n;
                say(double(at) / double(length));
            }
            made.cpu = true;
            return true;
        };
    }
};

static void work(MainWindow &w, Settings &set, const QString &dir, const QString &models) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const QString &title) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith(title)) return true; return false; };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };
    const auto button = [&] { return w.findChild<QAbstractButton *>(QStringLiteral("better")); };
    const auto press = [&] { if (auto *b = button()) QTest::mouseClick(b, Qt::LeftButton); QTest::qWait(20); };
    const auto undo = [&] { w.commands().trigger("undo"); QTest::qWait(30); };
    const auto heard = [&](BetterWindow *b) { return b && until([&] { return std::none_of(b->voices().begin(), b->voices().end(), [](const auto &v) { return v.state == BetterWindow::Voice::Listening; }); }); };
    const auto grab = [&](QWidget *x, const char *name) { QTest::qWait(60); if (auto *d = dynamic_cast<Dialog *>(x); d && !shots.isEmpty()) d->grab(d->body()).save(shots + "/" + QString::fromUtf8(name) + ".png"); };
    TimelinePanel &t = *w.timeline();
    FakeClean f;
    Cleaner asked = Cleaner::Light;
    w.cleaner = [&](Cleaner c) { return [&asked, c, t = f.tool()](std::int64_t n, const sound::SplitRead &r, const sound::SplitWrite &o, const std::function<void(double)> &say, std::stop_token stop, MainWindow::VoiceMade &made) { asked = c; return t(n, r, o, say, stop, made); }; };
    set.set("fitLoud", true);
    CHECK(until([&] { return w.library().counted(); }));       // что скачано, программа узнаёт сама сразу после запуска
    w.library().nvidia = 0;                        // видеокарта — не та, что стоит в этом ПК
    w.importFiles({dir + "/шумный.wav", dir + "/чистый.wav"});
    CHECK(until([&] { return !w.player().empty(); }) && until([&] { return step() == "Громкость к −14"; }));
    w.setTab(Tab::Sound);
    Id noisy, clean;
    now().each<Clip>([&](const Clip &c) { (now().get<Media>(c.media)->path.find("шумный") != std::string::npos ? noisy : clean) = c.id; });
    { Project p = now(); for (const Id &id : {noisy, clean}) { Clip c = *p.get<Clip>(id); c.content = SoundKind::Voice; p.put(c); } w.workspace().edit(p, "Что в звуке"); }
    const auto clip = [&](const Id &id) { return *now().get<Clip>(id); };
    const Clip before = clip(noisy);
    CHECK(before.fitted > 0 || !before.sounds.empty());        // громкость подняла программа
    t.setPicked({noisy});
    QTest::qWait(60);
    CHECK(button() && button()->isEnabled());
    if (!button()) return;
    shot(w, "Улучшить-кнопка");

    // Модели нет: эхо серое, строка со «Скачать»; шум найден
    press();
    BetterWindow *b = w.betterWindow();
    CHECK(b != nullptr);
    if (!b) return;
    grab(b, "Улучшить-слушаю");
    CHECK(heard(b) && b->note().isEmpty() && b->fix("Шум") && b->fix("Шум")->isChecked() && !b->amount("Шум").isEmpty());
    CHECK(b->advice() == "советую «Диктор»" && b->modelButton()->isVisible() && b->applyButton()->isEnabled() && !b->dropButton()->isVisible());
    if (b->fix("Эхо комнаты")) CHECK(!b->fix("Эхо комнаты")->isEnabled() && b->amount("Эхо комнаты") == "нужна модель");
    grab(b, "Улучшить-без-модели");
    b->modelButton()->click();
    CHECK(until([&] { return w.library().asking() != nullptr; }));
    if (auto *a = w.library().asking()) { CHECK(a->title() == "Чтобы убрать шум и эхо, нужно скачать модель" && a->yes()->text() == "Скачать 15 МБ"); a->no()->click(); }
    QTest::qWait(60);
    const auto ready = [&](const char *id) {
        const QString d = models + "/" + id;
        QDir().mkpath(d);
        QFile x(d + "/x");
        CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1);
        CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find(id))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
        w.library().refresh();
    };
    ready("dpdfnet");
    CHECK(until([&] { return !b->modelButton()->isVisible(); }));
    grab(b, "Улучшить-голос");
    {   // «Готовлю чистый звук…» появляется под кнопками: «Применить» остаётся под мышью
        const QPoint was = b->applyButton()->mapToGlobal(QPoint());
        b->setPreparing(true);
        CHECK(b->applyButton()->mapToGlobal(QPoint()) == was);
        grab(b, "Улучшить-готовлю");
        b->setPreparing(false);
    }
    CHECK(b->cleanerBox()->items().last() == "Сильная: шум и музыка, долго");
    b->setFast(true);
    CHECK(b->cleanerBox()->items().last() == "Сильная: шум и музыка");
    b->setFast(false);
    b->moreButton()->click();
    CHECK(b->field("Чистка") && b->field("Чистка")->text() == "80 %" && b->cleanerBox()->isVisible());
    grab(b, "Улучшить-подробнее");
    // «Чем чистить»: у каждой своя модель
    b->cleanerBox()->onChange(1);
    QTest::qWait(40);
    CHECK(b->useOf(0).cleaner == Cleaner::Gentle && b->modelButton()->isVisible());
    if (b->fix("Эхо комнаты")) CHECK(!b->fix("Эхо комнаты")->isEnabled() && b->amount("Эхо комнаты") == "убирает «Лёгкая»");
    b->modelButton()->click();
    CHECK(until([&] { return w.library().asking() != nullptr; }));
    if (auto *a = w.library().asking()) { CHECK(a->yes()->text() == "Скачать 165 МБ" || a->yes()->text() == "Скачать 157 МБ"); a->no()->click(); }
    grab(b, "Улучшить-бережная");
    // Низкий экран: окно помещается целиком
    {
        const QSize was = w.size();
        w.showNormal();
        w.resize(1300, 640);
        QTest::qWait(80);
        b->moreButton()->click();
        b->moreButton()->click();
        QTest::qWait(40);
        CHECK(b->body().height() <= w.height());
        // Экран ниже самого окна программы — места снизу сравнивать не с чем
        if (w.screen()->availableGeometry().height() >= w.height()) CHECK(b->mapToGlobal(b->body().bottomLeft()).y() <= w.mapToGlobal(QPoint(0, w.height())).y());
        if (b->body().height() > w.height()) std::printf("  окно %d, программа %d\n", b->body().height(), w.height());
        grab(b, "Улучшить-низкий-экран");
        w.resize(was);
        QTest::qWait(80);
        b->moreButton()->click();
        b->moreButton()->click();
    }
    b->cleanerBox()->onChange(0);
    CHECK(!b->modelButton()->isVisible() && b->useOf(0).cleaner == Cleaner::Light);
    b->moreButton()->click();

    // Варианты и свой набор
    QTest::mouseClick(b->styleButton(0), Qt::LeftButton);
    CHECK(b->useOf(0).style == Style::Clean && !b->strength()->isVisible());
    QTest::mouseClick(b->styleButton(1), Qt::LeftButton);
    CHECK(b->useOf(0).style == Style::Announcer && b->strength()->isVisible());
    const auto pickItem = [&](const QString &text) { for (const MenuItem &m : b->stylesMenu()) if (m.text == text) { m.run(); return true; } return false; };
    CHECK(pickItem("Трейлер") && b->useOf(0).style == Style::Trailer && b->advice() == "выбран «Трейлер»");
    grab(b, "Улучшить-трейлер");
    if (auto *n = b->field("Сила")) { n->setText("90"); QTest::keyClick(n, Qt::Key_Return); }
    CHECK(b->useOf(0).strength == 90);
    {   // «Дыхание»: выбранное держится
        const int was = b->breathBox()->current();
        b->breathBox()->setCurrent(2);
        CHECK(b->breathBox()->current() == 2 && b->useOf(0).fix.how == Breath::Keep);
        b->breathBox()->setCurrent(was);
        CHECK(b->breathBox()->current() == was);
    }
    CHECK(pickItem("Сохранить как набор…") && b->nameDialog());
    if (b->nameDialog()) { b->nameDialog()->onName("Мой"); b->nameDialog()->close(); }
    CHECK(set.value("betterSets").toObject().contains("Мой") && b->useOf(0).own == "Мой" && betterWords(b->useOf(0)) == "Мой");
    {
        Menu *side = b->setMenu("Мой");
        CHECK(side->items().size() == 2 && side->items()[0].text == "Переименовать…" && side->items()[1].text == "Удалить");
        side->items()[1].run();
        delete side;
    }
    CHECK(set.value("betterSets").toObject().isEmpty() && b->useOf(0).own.empty() && b->useOf(0).style == Style::Trailer);
    QTest::mouseClick(b->styleButton(1), Qt::LeftButton);
    QTest::qWait(250);

    // Прослушивание: проект не меняется, чистится кусок от курсора
    const auto pos = w.workspace().session().doc.state().pos;
    CHECK(until([&] { return f.calls == 1; }));                // чистится заранее, до «слушать»
    QTest::qWait(400);
    b->playButton()->click();
    CHECK(until([&] { return w.player().playing(); }));
    // Без видеокарты и под нагрузкой первая чистка бывает дольше самой записи: доиграла раньше — слушаем ещё раз
    bool onward = false;
    for (int again = 0; again < 4 && !onward; ++again) {
        if (again) { b->playButton()->click(); until([&] { return w.player().playing(); }); }
        until([&] { return f.calls == 2 || !w.player().playing(); }, 60000);
        onward = f.calls == 2;
    }
    if (!onward) std::printf("[НЕТ] чисток %d, играет %d, место %.2f с, курсор %.2f с\n", int(f.calls), w.player().playing(), double(w.player().place()) / double(kFlicks), double(w.player().cursor()) / double(kFlicks));
    CHECK(onward);                                             // и дальше на ходу
    if (!w.player().playing()) b->playButton()->click();       // на медленной машине кусок успел доиграть
    CHECK(until([&] { return w.player().playing(); }));
    b->which()->onChange(0);
    CHECK(w.workspace().session().doc.state().pos == pos && w.player().playing());
    CHECK(w.hintBar()->shown() == "Слушаете — меняйте галочки и варианты, слышно сразу");
    b->playButton()->click();
    CHECK(until([&] { return !w.player().playing(); }) && !clip(noisy).better);

    // «Сильная» впервые, видеокарта NVIDIA, дополнения нет: один вопрос, «Без него» — чистка идёт дальше
    ready("voice-isolator");
    w.library().nvidia = 4ull << 30;
    CHECK(until([&] { return w.library().item(w.library().find("voice-isolator")).state == Library::State::Ready; }));
    b->which()->onChange(1);
    w.commands().trigger("home");
    int before2 = f.calls;
    b->cleanerBox()->onChange(2);
    CHECK(until([&] { return w.library().asking() != nullptr; }) && f.calls == before2);
    if (auto *a = w.library().asking()) {
        CHECK(a->title() == "Ускорить «Сильную» чистку?" && a->no()->text() == "Без него" && a->yes()->text() == "Скачать 1,4 ГБ");
        QTest::qWait(60);
        if (!shots.isEmpty()) a->grab(a->body()).save(shots + "/Улучшить-CUDA.png");
        a->no()->click();
    }
    CHECK(until([&] { return f.calls > before2; }) && asked == Cleaner::Strong && !w.library().asking());
    before2 = f.calls;
    b->cleanerBox()->onChange(0);
    CHECK(until([&] { return f.calls > before2; }));
    QTest::qWait(400);
    before2 = f.calls;
    b->cleanerBox()->onChange(2);
    CHECK(until([&] { return f.calls > before2; }) && !w.library().asking());       // второй раз не спрашивает
    w.library().nvidia = 0;
    b->cleanerBox()->onChange(0);
    QTest::qWait(400);

    // «Применить»: задача, один шаг, громкость от программы ушла; повтор не копит; отмена возвращает всё
    f.hold = 1;
    int calls = f.calls;
    b->applyButton()->click();
    CHECK(until([&] { return f.calls >= calls + 1 && w.tasks().list().size() == 1; }) && until([&] { return button()->text().startsWith("Чищу голос…"); }));
    shot(w, "Улучшить-чищу");
    f.hold = 0;
    CHECK(idle() && until([&] { return step() == "Улучшить голос"; }));
    Clip c = clip(noisy);
    CHECK(asked == Cleaner::Light && c.better && c.better->cleaned && c.edits.size() >= 1 && c.edits.back().type == SoundEdit::Clean && c.edits.back().better && fs::exists(realPath(c.edits.back().file)));
    CHECK(c.volume == 1 && std::none_of(c.sounds.begin(), c.sounds.end(), [](const SoundEffect &e) { return e.fitted; }) && w.workspace().session().doc.state().pos == pos + 1);
    {
        const auto m = sound::measure(now(), c.start, c.start + c.length, {}, {}, {w.player().edits(), {}});
        CHECK(m.lufs && std::abs(*m.lufs + 14) < 1.5 && m.truePeak < 1.01);
        if (m.lufs) std::printf("  после улучшения %.1f LUFS, пик %.2f\n", *m.lufs, m.truePeak);
    }
    QTest::qWait(250);
    CHECK(button()->text() == "Улучшить голос");
    shot(w, "Улучшить-готово");
    const std::size_t edits = c.edits.size();
    press();
    b = w.betterWindow();
    CHECK(heard(b) && b->dropButton()->isVisible() && b->useOf(0).style == Style::Announcer);
    if (!b) return;
    QTest::mouseClick(b->styleButton(2), Qt::LeftButton);
    QTest::qWait(250);
    b->applyButton()->click();
    CHECK(idle() && until([&] { return clip(noisy).better && clip(noisy).better->style == Style::Dub; }) && clip(noisy).edits.size() == edits && w.workspace().session().doc.state().pos == pos + 2);
    // Файл проекта всё помнит
    CHECK(*parseBetter(betterJson(*clip(noisy).better)) == *clip(noisy).better);
    press();
    b = w.betterWindow();
    CHECK(heard(b));
    if (b) b->dropButton()->click();
    QTest::qWait(40);
    CHECK(!clip(noisy).better && clip(noisy).edits.empty() && clip(noisy).volume == before.volume && clip(noisy).sounds.size() == before.sounds.size() && step() == "Убрать улучшение");
    undo();
    undo();
    undo();
    CHECK(!clip(noisy).better && clip(noisy).edits == before.edits && clip(noisy).sounds == before.sounds && clip(noisy).volume == before.volume);

    // Вся дорожка — два голоса: свой вариант у одного, «Как у всех»
    { Project p = now(); Clip k = *p.get<Clip>(clean); k.track = before.track; k.start = before.start + before.length + kFlicks; p.put(k); w.workspace().edit(p, "Перенос"); }
    w.sound().onPick({SoundPick::Track, {}, before.track});
    QTest::qWait(60);
    press();
    b = w.betterWindow();
    CHECK(heard(b) && b->voices().size() == 2 && b->current() == -1 && b->applyButton()->text() == "Применить ко всем");
    if (!b || b->voices().size() != 2) return;
    grab(b, "Улучшить-все");
    QTest::mouseClick(b->styleButton(2), Qt::LeftButton);
    CHECK(b->useOf(0).style == Style::Dub && b->useOf(1).style == Style::Dub);
    b->setManner(1, Manner::Whisper);
    CHECK(b->useOf(1).manner == Manner::Whisper && b->useOf(0).manner != Manner::Whisper);
    b->pick(1);
    QTest::mouseClick(b->styleButton(0), Qt::LeftButton);
    CHECK(b->useOf(0).style == Style::Dub && b->useOf(1).style == Style::Clean && b->likeAll()->isVisible());
    grab(b, "Улучшить-свой");
    b->likeAll()->click();
    CHECK(b->useOf(1).style == Style::Dub && !b->likeAll()->isVisible());
    b->pick(-1);
    QTest::qWait(250);
    b->applyButton()->click();
    CHECK(idle() && until([&] { return clip(noisy).better && clip(clean).better; }) && step() == "Улучшить голос");
    undo();

    // Сломалось — сказано, проект прежний. Клип изменили по дороге — его не трогаем
    t.setPicked({noisy});
    QTest::qWait(60);
    f.broken = true;
    press();
    b = w.betterWindow();
    CHECK(heard(b));
    QTest::qWait(250);
    b->applyButton()->click();
    CHECK(idle() && until([&] { return told("Не удалось улучшить голос."); }) && !clip(noisy).better);
    f.broken = false;
    f.hold = 1;
    press();
    b = w.betterWindow();
    CHECK(heard(b));
    QTest::qWait(250);
    calls = f.calls;
    b->applyButton()->click();
    CHECK(until([&] { return f.calls >= calls + 1; }));
    { Project p = now(); shiftEdge(p, noisy, false, -kFlicks); w.workspace().edit(p, "Подрезка"); }
    f.hold = 0;
    CHECK(idle() && until([&] { return told("Голос не улучшен: клип изменили"); }) && !clip(noisy).better);
    // Правка клипа закрывает окно; без голоса — так и сказано
    press();
    CHECK(w.betterWindow());
    { Project p = now(); shiftEdge(p, noisy, false, -kFlicks); w.workspace().edit(p, "Подрезка"); }
    CHECK(until([&] { return !w.betterWindow(); }));
    w.importFiles({dir + "/тон.wav"});
    Id tone;
    CHECK(until([&] { now().each<Clip>([&](const Clip &k) { if (now().get<Media>(k.media)->path.find("тон.wav") != std::string::npos) tone = k.id; }); return bool(tone); }));
    CHECK(until([&] { return w.tasks().list().size() == 0; }));
    QTest::qWait(600);
    { Project p = now(); Clip k = *p.get<Clip>(tone); k.content = SoundKind::Voice; p.put(k); w.workspace().edit(p, "Что в звуке"); }
    t.setPicked({});
    t.setPicked({tone});
    QTest::qWait(60);
    press();
    b = w.betterWindow();
    CHECK(heard(b) && b->note() == "Здесь не слышно голоса" && b->splitButton()->isVisible() && !b->playButton()->isVisible() && !b->applyButton()->isEnabled());
    grab(b, "Улучшить-нет-голоса");
    if (b) b->close();
    QTest::qWait(40);
}

// Настоящая модель, вручную: LAS_DPDF — папка с ней, LAS_VOICE — запись голоса, LAS_NET — 1 «Бережная», 2 «Сильная», LAS_CUDA_ZIP — папка с архивами дополнения
// Архивы дополнения CUDA, которые уже лежат на диске; чего нет — из интернета
struct DiskHttp : core::Http {
    QString dir;
    WinHttp net;
    Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) override {
        QFile f(dir + "/" + QString::fromStdString(url.substr(url.rfind('/') + 1)));
        if (!f.open(QIODevice::ReadOnly)) return net.get(url, from, to, head, sink, stop);
        Reply r;
        r.code = 206;
        r.total = std::uint64_t(f.size());
        if (!head(r)) return r;
        f.seek(qint64(from));
        for (std::uint64_t left = std::min<std::uint64_t>(to, r.total) - from; left && !stop.stop_requested();) { const QByteArray b = f.read(qint64(std::min<std::uint64_t>(left, 1 << 20))); if (b.isEmpty() || !sink(b.data(), std::size_t(b.size()))) break; left -= std::uint64_t(b.size()); }
        return r;
    }
};
static void real(MainWindow &w, const QString &model, const QString &voice, const QString &models) {
    using namespace core;
    const int net = qEnvironmentVariableIntValue("LAS_NET");
    const QString name = net == 1 ? "mossformer2" : net == 2 ? "voice-isolator" : "dpdfnet", to = models + "/" + name;
    QDir().mkpath(to);
    Json::Array files;
    for (const char *n : net == 1 ? std::vector<const char *>{"moss.onnx"} : net == 2 ? std::vector<const char *>{"isolator-2.onnx"} : std::vector<const char *>{"dpdfnet8_48khz_hr.onnx", "README.md"}) {
        CHECK(QFile::copy(model + "/" + n, to + "/" + n));
        files.push_back(Json::Object{{"name", n}, {"size", std::int64_t(QFileInfo(model + "/" + n).size())}});
    }
    CHECK(writeFile(fromUtf8((to + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find(name.toUtf8().constData()))].version()}, {"files", files}}).dump()) == Error::None);
    w.library().refresh();
    if (const QString zips = qEnvironmentVariable("LAS_CUDA_ZIP"); !zips.isEmpty()) {
        auto http = std::make_shared<DiskHttp>();
        http->dir = zips;
        w.library().http = http;
        QElapsedTimer x;
        x.start();
        const int cuda = w.library().find("cuda");
        CHECK(until([&] { return w.library().counted(); }) && w.library().download({cuda}) > 0);
        CHECK(until([&] { return w.library().item(cuda).state == Library::State::Ready; }, 200000));
        std::printf("  дополнение CUDA: проверено и распаковано за %.0f с\n", double(x.elapsed()) / 1000);
    } else w.library().nvidia = 0;
    w.importFiles({voice});
    CHECK(until([&] { return !w.player().empty(); }));
    w.setTab(Tab::Sound);
    Id id;
    { Project p = w.workspace().project(); p.each<Clip>([&](const Clip &c) { id = c.id; }); Clip c = *p.get<Clip>(id); c.content = SoundKind::Voice; p.put(c); w.workspace().edit(p, "Что в звуке"); }
    w.timeline()->setPicked({id});
    QTest::qWait(60);
    QElapsedTimer t;
    t.start();
    if (auto *b = w.findChild<QAbstractButton *>(QStringLiteral("better"))) b->click();
    BetterWindow *b = w.betterWindow();
    CHECK(b && until([&] { return b->voices()[0].state != BetterWindow::Voice::Listening; }, 60000));
    if (!b) return;
    std::printf("  прослушано за %.1f с\n", double(t.elapsed()) / 1000);
    shot(w, "Настоящий");
    if (net) b->cleanerBox()->onChange(net);
    QTest::qWait(200);
    if (!shots.isEmpty()) b->grab(b->body()).save(shots + "/Настоящее-окно.png");
    t.restart();
    b->playButton()->click();
    CHECK(until([&] { return w.player().playing(); }));
    QTest::qWait(300);
    b->playButton()->click();
    t.restart();
    b->applyButton()->click();
    CHECK(until([&] { return bool(w.workspace().project().get<Clip>(id)->better); }, 250000));
    const Clip c = *w.workspace().project().get<Clip>(id);
    const auto m = sound::measure(w.workspace().project(), c.start, c.start + c.length, {}, {}, {w.player().edits(), {}});
    std::printf("  применено за %.1f с, запись %.1f с, %.1f LUFS, пик %.2f, усиление %+.1f\n", double(t.elapsed()) / 1000, double(c.length) / double(kFlicks), m.lufs.value_or(-99), m.truePeak, c.better ? c.better->gain : 0);
    CHECK(c.better && c.better->cleaned == !c.edits.empty() && m.lufs && std::abs(*m.lufs + 14) < 1);
    if (!shots.isEmpty()) {
        std::vector<float> s;
        CHECK(sound::mixdown(w.workspace().project(), 0, c.length / sound::kSample, [&](const float *x, int n) { s.insert(s.end(), x, x + n * 2); }, {}, {}, {w.player().edits(), {}}).how == sound::Mixed::How::Done);
        wav(shots + "/стало.wav", s);
    }
}

int betterPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    {
        auto s = speech(30, 120, .25);
        for (float &x : s) x += float(noise() * .006);
        wav(temp.path() + "/шумный.wav", s);
        wav(temp.path() + "/чистый.wav", speech(10, 170, .8));
        std::vector<float> tone;
        for (int i = 0; i < 48000 * 5; ++i) { const float v = float(.3 * std::sin(kTau * 440 * i / 48000)); tone.push_back(v); tone.push_back(v); }
        wav(temp.path() + "/тон.wav", tone);
    }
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
        if (const QString model = qEnvironmentVariable("LAS_DPDF"); !model.isEmpty()) real(w, model, qEnvironmentVariable("LAS_VOICE"), temp.path() + "/модели");
        else work(w, s, temp.path(), temp.path() + "/модели");
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Улучшить голос в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
