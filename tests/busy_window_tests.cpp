// Проект, где всего много: сколько окно занято на каждое обычное действие и чем. Окно невидимое. Только по просьбе: LAS_PART=--busy
#include "app.h"
#include "cueanim.h"
#include "cuestyle.h"
#include "files.h"
#include "mainwindow.h"
#include "mask.h"
#include "profile.h"
#include "theme.h"
#include <QElapsedTimer>
#include <QPainter>
#include <QProcess>
#include <QScrollBar>
#include <QSlider>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <cmath>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
template <class F> static bool until(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }

static Profile *profile = nullptr;
// Одно действие много раз, по шагу в 16 мс. limit — норма для середины, мс
static double steps(const char *what, int n, const std::function<void(int)> &step, double limit) {
    std::vector<double> took;
    profile->start();
    for (int i = 0; i < n; ++i) {
        profile->go();
        const double a = engine::nowMs();
        step(i);
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const double spent = engine::nowMs() - a;
        profile->pause();
        took.push_back(spent);
        if (spent < 16) Sleep(DWORD(16 - spent));
    }
    std::sort(took.begin(), took.end());
    const double mid = took[took.size() / 2];
    std::printf("  %-52s обычно %6.1f мс, 95 %% — до %6.1f, хуже всего %6.1f\n", what, mid, took[std::size_t(double(took.size()) * .95)], took.back());
    ++total;
    if (mid > limit) { ++failed; std::printf("[НЕТ] %s: обычно должно быть не дольше %.0f мс\n", what, limit); }
    if (mid > 3) profile->tell();
    return mid;
}

int busyPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    const QString dir = temp.path();
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i testsrc2=s=640x360:r=25 -f lavfi -i sine=440:r=48000 -t 120 -c:v libopenh264 -g 25 -b:v 1M -c:a aac видео.mp4 ");
    p.start();
    CHECK(p.waitForFinished(120000) && p.exitCode() == 0);
    { QImage i(400, 300, QImage::Format_ARGB32); i.fill(QColor(200, 60, 40)); CHECK(i.save(dir + "/картинка.png")); }
    Profile seen;
    profile = &seen;
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    Settings s(dir + "/set");
    s.set("serviceFolder", dir + "/кэш");
    MainWindow w(engine, s, dir + "/set-data");
    w.open();
    w.resize(1600, 900);
    w.importFiles({dir + "/видео.mp4", dir + "/картинка.png"});
    CHECK(until([&] { return !w.importing() && w.editing() && w.workspace().project().table(core::Kind::Clip).size() == 3; }));
    TimelinePanel &t = *w.timeline();
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto sec = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    core::Project q = now();
    core::Id film, art, v1, a1;
    q.each<core::Media>([&](const core::Media &m) { (m.type == 0 ? film : art) = m.id; });
    q.each<core::Track>([&](const core::Track &x) { if (x.main) (x.type == 0 ? v1 : a1) = x.id; });
    std::vector<core::Id> old, spare;
    q.each<core::Clip>([&](const core::Clip &c) { old.push_back(c.id); });
    q.each<core::Track>([&](const core::Track &x) { if (!x.main) spare.push_back(x.id); });
    for (const core::Id &id : old) q.erase<core::Clip>(id);
    for (const core::Id &id : spare) q.erase<core::Track>(id);
    const core::Id a2 = core::addTrack(q, core::TrackType::Audio, "Озвучка"), art1 = core::addTrack(q, core::TrackType::Image, "Картинки"), subs = core::addTrack(q, core::TrackType::Subs, "Субтитры", true),
                   more = core::addTrack(q, core::TrackType::Subs, "Субтитры 2"), masks = core::addTrack(q, core::TrackType::Mask, "Маски", true), ink = core::addTrack(q, core::TrackType::Drawing, "Рисунки", true);
    int n = 0;
    std::vector<core::Id> voices, pictures, cues, covers;
    const auto put = [&](const core::Id &on, const core::Id &of, double at, double length, double in, core::Id link = {}) { core::Clip c; c.id = {70, std::uint64_t(++n)}; c.track = on; c.media = of; c.start = sec(at); c.length = sec(length); c.in = sec(in); c.link = link; q.put(c); return c.id; };
    // 60 файлов: у каждого своё имя, картинка и ролик — те же
    std::vector<core::Id> arts;
    for (int i = 0; i < 60; ++i) { core::Media m = *q.get<core::Media>(art); m.id = {69, std::uint64_t(i + 1)}; q.put(m); arts.push_back(m.id); }
    for (int i = 0; i < 40; ++i) { core::Person x; x.id = {68, std::uint64_t(i + 1)}; x.name = "Персонаж " + std::to_string(i); if (i % 2) { core::CueStyle l; l.size = 60 + i; x.style = core::toJson(l); } q.put(x); }
    for (int i = 0; i < 1800; ++i) { const core::Id link{71, std::uint64_t(i + 1)}; put(v1, film, i * 2, 2, i % 50 * 2, link); put(a1, film, i * 2, 2, i % 50 * 2, link); }
    for (int i = 0; i < 1200; ++i) voices.push_back(put(a2, film, i * 3 + .5, 2, i % 50 * 2));
    for (int i = 0; i < 600; ++i) pictures.push_back(put(art1, arts[std::size_t(i) % arts.size()], i * 6, 4, 0));
    core::CueStyle look;
    look.glow = look.shadow = true;
    look.in = int(core::Enter::Drop);
    for (int i = 0; i < 4000; ++i) {
        core::Cue c;
        c.id = {72, std::uint64_t(i + 1)};
        c.track = i % 2 ? more : subs;
        c.start = sec(i / 2 * 1.8);
        c.end = c.start + sec(1.6);
        c.text = "Обычная реплика ролика, номер " + std::to_string(i);
        c.original = "An ordinary line number " + std::to_string(i);
        c.speaker = {68, std::uint64_t(i % 40 + 1)};
        if (i % 3 == 0) c.style = core::toJson(look);
        q.put(c);
        cues.push_back(c.id);
    }
    for (int i = 0; i < 600; ++i) {
        core::Mask m;
        m.id = {73, std::uint64_t(i + 1)}; m.track = masks; m.start = sec(i * 6); m.end = sec(i * 6 + 4);
        core::MaskLook l;
        l.form = core::MaskForm::Poly;
        for (int k = 0; k < 40; ++k) l.points.push_back({.5 + .1 * std::cos(k * .157), .5 + .1 * std::sin(k * .157)});
        core::setLook(m, l);
        q.put(m);
        covers.push_back(m.id);
    }
    for (int i = 0; i < 400; ++i) {
        core::Drawing d;
        d.id = {74, std::uint64_t(i + 1)}; d.track = ink; d.start = sec(i * 9); d.end = sec(i * 9 + 5); d.name = "Рисунок";
        core::Strokes all(8);
        for (int k = 0; k < 8; ++k) for (int j = 0; j < 80; ++j) all[std::size_t(k)].dots.push_back({.2 + j * .005, .2 + k * .05, 1});
        d.strokes = std::make_shared<const core::Strokes>(std::move(all));
        q.put(d);
    }
    for (int i = 0; i < 200; ++i) { core::Marker m; m.id = {75, std::uint64_t(i + 1)}; m.time = sec(i * 18); m.name = "Метка"; q.put(m); }
    std::printf("Кусков %zu, реплик %zu, масок %zu, рисунков %zu\n", q.table(core::Kind::Clip).size(), q.table(core::Kind::Cue).size(), q.table(core::Kind::Mask).size(), q.table(core::Kind::Drawing).size());
    steps("Поставить всё одной правкой", 1, [&](int) { w.workspace().edit(q, "Всё"); }, 600);
    t.setView({1790, 20});
    w.player().go(sec(1800), false);
    QTest::qWait(3000);
    until([&] { return w.player().strips()->stats().quiet; }, 60000);

    const char *const tabs[] = {"Субтитры", "Чистка", "Оформление", "Звук"};
    const std::vector<core::Id> *things[] = {&cues, &covers, &pictures, &voices};
    const auto title = [](const char *a, const char *b) { return QStringLiteral("«%1»: %2").arg(a, b).toUtf8(); };
    for (int k = 0; k < 4; ++k) { t.setPicked({}); w.setTab(Tab(k)); QTest::qWait(600); }
    steps("Вкладки по кругу, ничего не выделено", 24, [&](int i) { w.setTab(Tab(i % 4)); }, 50);
    for (int k = 0; k < 4; ++k) {
        w.setTab(Tab(k));
        const auto &all = *things[k];
        const std::size_t mid = all.size() / 2;
        t.setPicked({all[mid]});
        QTest::qWait(600);
        steps(title(tabs[k], "выделять по одному"), 40, [&](int i) { t.setPicked({all[mid + std::size_t(i)]}); }, 30);
        t.setPicked({all[mid]});
        QTest::qWait(300);
        // Тяга первого живого ползунка панели
        QSlider *slider = nullptr;
        for (Panel side : {Panel::Right, Panel::Left}) if (!slider) for (QSlider *x : w.panel(side)->findChildren<QSlider *>()) if (x->isVisible() && x->isEnabled() && x->maximum() > x->minimum()) { slider = x; break; }
        if (slider) {
            QPointer<QSlider> at = slider;
            at->setSliderDown(true);
            steps(title(tabs[k], ("ползунок «" + at->accessibleName().toUtf8() + "»").constData()), 40, [&](int i) { if (at) at->setSliderPosition(at->minimum() + (at->maximum() - at->minimum()) * (20 + i) / 100); }, 30);
            if (at) at->setSliderDown(false);
        } else std::printf("  «%s»: ползунка не видно\n", tabs[k]);
        QTest::qWait(300);
        steps(title(tabs[k], "правка одной реплики"), 30, [&](int i) { core::Project z = now(); core::Cue c = *z.get<core::Cue>(cues[1000]); c.text = "Текст " + std::to_string(i); z.put(c); w.workspace().edit(z, "Текст"); }, 30);
        steps(title(tabs[k], "сдвиг одного куска"), 30, [&](int i) { core::Project z = now(); core::Clip c = *z.get<core::Clip>(voices[600]); c.start += sec(i % 2 ? .1 : -.1); z.put(c); w.workspace().edit(z, "Сдвиг"); }, 30);
        steps(title(tabs[k], "отмена"), 30, [&](int) { w.commands().trigger("undo"); }, 30);
        steps(title(tabs[k], "курсор по ролику"), 60, [&](int i) { w.player().go(sec(1800 + i * 1.3), false); }, 16);
        t.setPicked({});
        QTest::qWait(200);
        w.player().go(sec(1800), false);
        w.player().toggle(false);
        QTest::qWait(700);
        steps(title(tabs[k], "воспроизведение"), 120, [](int) {}, 8);
        w.player().stop();
        QTest::qWait(300);
    }
    // Мышь на таймлайне: над кусками, «Обрезка», перенос, рамка
    {
        EngineView *v = t.view();
        w.setTab(Tab::Subs);
        t.setPicked({});
        t.setView({1790, 20});
        w.player().go(sec(1805), false);
        QTest::qWait(500);
        Qt::KeyboardModifiers held;
        const auto usual = std::exchange(t.heldKeys, [&] { return held; });
        const auto laneOf = [&](const core::Id &track) { for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->id == track) { const core::Lane l = t.lanes()[std::size_t(i)]; return 24 + l.y + l.h / 2; } return 24; };
        const auto move = [&](QPointF a, Qt::MouseButtons b) { QMouseEvent e(QEvent::MouseMove, a, v->mapToGlobal(a), Qt::NoButton, b, {}); QApplication::sendEvent(v, &e); };
        const double x0 = t.shown().x(1810.9);
        steps("Мышь над звуком на таймлайне", 80, [&](int i) { move({x0 + i * 2., double(laneOf(a2))}, Qt::NoButton); }, 8);
        t.setTool(TimelinePanel::Tool::Cut);
        steps("«Обрезка»: мышь над видео", 80, [&](int i) { move({x0 + i * 2., double(laneOf(v1))}, Qt::NoButton); }, 8);
        t.setTool(TimelinePanel::Tool::Cursor);
        const std::size_t was = w.workspace().session().doc.state().pos;
        for (const auto &[what, track] : {std::pair("Перенос куска озвучки", a2), std::pair("Перенос реплики", subs), std::pair("Перенос видео со звуком", v1)}) {
            const QPointF from(x0, laneOf(track));
            QTest::mousePress(v, Qt::LeftButton, {}, from.toPoint());
            steps(what, 60, [&](int i) { move(from + QPointF(5 + i, 0), Qt::LeftButton); }, 16);
            steps((std::string(what) + ": отпустить").c_str(), 1, [&](int) { QTest::mouseRelease(v, Qt::LeftButton, {}, (from + QPointF(64, 0)).toPoint()); }, 60);
            while (w.workspace().session().doc.state().pos > was) w.commands().trigger("undo");
            QTest::qWait(200);
        }
        t.fitAll();
        QTest::qWait(400);
        const QPointF corner(5, v->height() - 3);
        QTest::mousePress(v, Qt::LeftButton, {}, corner.toPoint());
        steps("Рамка по всему ролику", 60, [&](int i) { move(corner + QPointF(10 + i * 14, -i * 4), Qt::LeftButton); }, 16);
        steps("Рамка: отпустить", 1, [&](int) { QTest::mouseRelease(v, Qt::LeftButton, {}, (corner + QPointF(836, -236)).toPoint()); }, 100);
        t.heldKeys = usual;
        t.setPicked({});
        t.setView({1790, 20});
        QTest::qWait(300);
    }
    // Выделено всё: реплики и весь ролик
    w.setTab(Tab::Subs);
    const core::Picked lines(cues.begin(), cues.end());
    steps("Выделить все 4000 реплик", 4, [&](int i) { t.setPicked(i % 2 ? core::Picked{cues[0]} : lines); }, 120);
    t.setPicked(lines);
    QTest::qWait(400);
    steps("Выделить весь ролик", 4, [&](int i) { if (i % 2) t.setPicked({}); else t.pickAll(); }, 120);
    t.setPicked(lines);
    QTest::qWait(400);
    for (QSlider *x : w.panel(Panel::Right)->findChildren<QSlider *>()) if (x->isVisible() && x->isEnabled()) {
        QPointer<QSlider> at = x;
        at->setSliderDown(true);
        steps(title("Все реплики", ("ползунок «" + at->accessibleName().toUtf8() + "»").constData()), 12, [&](int i) { if (at) at->setSliderPosition(at->minimum() + (at->maximum() - at->minimum()) * (20 + i * 3) / 100); }, 120);
        if (at) at->setSliderDown(false);
        break;
    }
    t.setPicked({cues[2000]});
    QTest::qWait(300);
    auto *bar = w.cueList()->verticalScrollBar();
    steps("Список реплик: прокрутка", 100, [&](int i) { bar->setValue(i * 700); }, 12);
    w.player().go(now().get<core::Cue>(cues[2000])->start + sec(.5), false);
    w.editOnLane(cues[2000]);
    CHECK(until([&] { return w.typing() != nullptr; }, 3000));
    if (auto *field = reinterpret_cast<QWidget *>(w.typing())) {
        field->setFocus();
        steps("Набор текста в реплике", 40, [&](int i) { if (w.typing()) QTest::keyClick(reinterpret_cast<QWidget *>(w.typing()), i % 6 ? Qt::Key_A : Qt::Key_Space); }, 24);
    }
    w.setFocus();
    QTest::qWait(300);
    t.setPicked({});
    w.toggleHistory();
    QTest::qWait(300);
    steps("Правка при открытой истории", 30, [&](int i) { core::Project z = now(); core::Cue c = *z.get<core::Cue>(cues[1000]); c.text = "История " + std::to_string(i); z.put(c); w.workspace().edit(z, "Текст"); }, 30);
    w.toggleHistory();
    w.openPeople();
    QTest::qWait(300);
    steps("Правка при открытых персонажах", 20, [&](int i) { core::Project z = now(); core::Cue c = *z.get<core::Cue>(cues[1000]); c.text = "Люди " + std::to_string(i); z.put(c); w.workspace().edit(z, "Текст"); }, 40);
    if (w.peopleWindow()) w.peopleWindow()->close();
    QTest::qWait(200);
    steps("Размер окна", 40, [&](int i) { w.resize(1600 - i * 4, 900 - i * 2); }, 30);
    steps("Меню «Файл»: открыть и закрыть", 20, [&](int i) { if (i % 2) { if (w.openedMenu()) w.openedMenu()->close(); } else w.openMenu(0); }, 40);
    w.hide();
    CHECK(engine.error().empty());
    std::printf("Много всего: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
