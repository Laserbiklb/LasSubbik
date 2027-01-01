// Проверка кнопок, полей и окон без показа на экране.
//   app_tests [папка] — ещё и сохранить снимки листов
#include "join.h"
#include "keywindows.h"
#include "coverwindow.h"
#include "decortab.h"
#include "animpopup.h"
#include "cuelist.h"
#include "cueeditor.h"
#include "spellwindow.h"
#include "toasts.h"
#include "updates.h"
#include "json.h"
#include "sha256.h"
#include "sign.h"
#include "settingspages.h"
#include <QTextCursor>
#include <atomic>
#include <thread>
#include "picturelook.h"
#include "penbar.h"
#include "controls.h"
#include "popup.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
#include <QElapsedTimer>
#include "sheets.h"
#include "timeline.h"
#include "procue.h"
#include "propicture.h"
#include "soundtab.h"
#include "tracks.h"
#include "fontwindow.h"
#include "fontnet.h"
#include "tasks.h"
#include <atomic>
#include <thread>
#include "fxwindow.h"
#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>
#include <QXmlStreamReader>
#include <cstdio>
#include <windows.h>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

// Каждая надпись из кода есть в файле перевода, лишних и пустых нет
static void strings() {
    QSet<QString> used, known, seen;          // seen — имена надписей, записанные отдельно от tx: в таблицах и выборе из нескольких
    QDirIterator it(QStringLiteral(LAS_SOURCE "/src/app"), {"*.cpp", "*.h"}, QDir::Files, QDirIterator::Subdirectories);
    static const QRegularExpression id(QStringLiteral("(?:tx\\(|T\\()\"([a-z0-9.]+)\"")), any(QStringLiteral("\"([a-z0-9]+(?:\\.[a-z0-9]+)+)\"")), pick(QStringLiteral("[?:]\\s*\"([a-z0-9.]+)\"")), cyr(QStringLiteral("\"[^\"]*[А-Яа-яЁё][^\"]*\""));
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QString s = QString::fromUtf8(f.readAll());
        for (const auto &m : id.globalMatch(s)) used << m.captured(1);
        for (const auto &m : any.globalMatch(s)) seen << m.captured(1);
        // tx(условие ? "одна" : "другая") — все должны быть в переводе
        for (qsizetype at = 0; (at = s.indexOf("tx(", at)) >= 0;) {
            qsizetype end = at += 3;
            for (int deep = 1; end < s.size() && deep; ++end) deep += s[end] == '(' ? 1 : s[end] == ')' ? -1 : 0;
            for (const auto &m : pick.globalMatch(s.mid(at, end - at))) used << m.captured(1);
        }
        if (f.fileName().contains("sheets")) continue;
        // Русских надписей прямо в коде быть не должно, кроме строк журнала
        for (QString line : s.split('\n')) {
            line.remove(QRegularExpression(QStringLiteral("//.*$")));
            if (cyr.match(line).hasMatch() && !line.contains("qWarning") && !line.contains("/Шрифты") && !line.contains("\"Шрифты/") && !line.contains("c.targets.contains")) { ++failed; std::printf("[НЕТ] надпись в коде: %s: %s\n", qPrintable(f.fileName()), qPrintable(line.trimmed())); }
        }
    }
    // Причину, почему обновление не встало, называет общая часть
    if (QFile f(QStringLiteral(LAS_SOURCE "/src/core/update.cpp")); f.open(QIODevice::ReadOnly))
        for (const auto &m : any.globalMatch(QString::fromUtf8(f.readAll()))) seen << m.captured(1);
    QFile ts(QStringLiteral(LAS_SOURCE "/res/i18n/lassubbik_ru.ts"));
    CHECK(ts.open(QIODevice::ReadOnly));
    QXmlStreamReader x(&ts);
    QString cur;
    while (!x.atEnd()) {
        x.readNext();
        if (!x.isStartElement()) continue;
        if (x.name() == u"message") { cur = x.attributes().value("id").toString(); CHECK(!known.contains(cur)); known << cur; }
        if (x.name() == u"translation") CHECK(!x.readElementText().isEmpty());
    }
    CHECK(!x.hasError());
    for (const QString &s : used - known) { ++failed; std::printf("[НЕТ] нет в переводе: %s\n", qPrintable(s)); }
    for (const QString &s : known - used - seen) { ++failed; std::printf("[НЕТ] лишняя надпись: %s\n", qPrintable(s)); }
    ++total;
    for (const QString &s : known) CHECK(qtTrId(s.toLatin1()) != s);
}

// У серых букв нет цветной каймы
// Тень целиком, без растягивания середины: с ней сверяется быстрая
static QImage fullShadow(const QSize &size, qreal dpr, qreal radius, int margin, int down, int alpha, qreal soft) {
    const QSize px = size * dpr;
    QImage img(px, QImage::Format_Alpha8);
    img.fill(0);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(dpr, dpr);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        theme::round(p, QRectF(QPointF(), size).adjusted(margin, margin + down, -margin, -margin + down), radius, QColor(0, 0, 0, alpha));
    }
    const int r = int(soft * dpr);
    std::vector<uchar> line(size_t(qMax(px.width(), px.height())));
    auto blur = [&](uchar *d, int step, int n) {
        for (int pass = 0; pass < 3; ++pass) {
            int sum = 0;
            for (int i = 0; i < n; ++i) line[size_t(i)] = d[i * step];
            for (int i = -r; i < n; ++i) {
                if (i + r < n) sum += line[size_t(i + r)];
                if (i - r - 1 >= 0) sum -= line[size_t(i - r - 1)];
                if (i >= 0) d[i * step] = uchar(sum / (2 * r + 1));
            }
        }
    };
    for (int y = 0; y < px.height(); ++y) blur(img.scanLine(y), 1, px.width());
    for (int x = 0; x < px.width(); ++x) blur(img.bits() + x, int(img.bytesPerLine()), px.height());
    QImage out(px, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < px.height(); ++y) {
        const uchar *a = img.constScanLine(y);
        auto *o = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < px.width(); ++x) o[x] = qRgba(0, 0, 0, a[x]);
    }
    return out;
}

static void shadows() {
    double slow = 0, fast = 0;
    int worst = 0;
    for (const qreal dpr : {1., 1.25, 1.5, 1.75, 2.})
        for (const QSize s : {QSize(1101, 803), QSize(620, 157), QSize(243, 901), QSize(196, 210)})
            for (const bool dialog : {true, false}) {
                const int margin = dialog ? 80 : 24, down = dialog ? 24 : 6, alpha = dialog ? 166 : 140;
                const qreal soft = dialog ? 24 : 6;
                QElapsedTimer t;
                t.start();
                const QImage a = fullShadow(s, dpr, 10, margin, down, alpha, soft);
                slow += t.nsecsElapsed() / 1e6;
                t.start();
                const QPixmap pm = softShadow(s, dpr, 10, margin, down, alpha, soft);
                fast += t.nsecsElapsed() / 1e6;
                const QImage b = pm.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
                CHECK(b.size() == a.size());
                for (int y = 0; y < qMin(a.height(), b.height()); ++y)
                    for (int x = 0; x < a.width(); ++x) worst = qMax(worst, qAbs(qAlpha(a.pixel(x, y)) - qAlpha(b.pixel(x, y))));
            }
    std::printf("Тень: было %.0f мс, стало %.0f мс, отличие не больше %d из 255\n", slow, fast, worst);
    CHECK(worst <= 1);
    CHECK(fast < slow);
}

static void grayText() {
    Label one("Чистка кадра"), many("Нажмите «Автосубтитры»: программа распознает речь", 13, 400);
    many.setWrap(1.45);
    TextField field("Поле");
    field.setText("Поле ввода");
    for (QWidget *w : {static_cast<QWidget *>(&one), static_cast<QWidget *>(&many), static_cast<QWidget *>(&field)}) {
        w->resize(180, 60);
        const QImage i = w->grab().toImage();
        int colored = 0, bright = 0;
        for (int y = 0; y < i.height(); ++y)
            for (int x = 0; x < i.width(); ++x) {
                const QRgb c = i.pixel(x, y);
                const auto [lo, hi] = std::minmax({qRed(c), qGreen(c), qBlue(c)});
                colored += hi - lo > 25;
                bright += lo > 150;
            }
        CHECK(colored == 0 && bright > 30);
    }
}

static void controls() {
    // Кнопка: щелчок, клавиатура, серая не нажимается
    Button b(Button::Normal, "Кнопка");
    b.resize(b.sizeHint());
    int n = 0;
    QObject::connect(&b, &Button::clicked, [&] { ++n; });
    QTest::mouseClick(&b, Qt::LeftButton);
    QTest::keyClick(&b, Qt::Key_Return);
    QTest::keyClick(&b, Qt::Key_Space);
    CHECK(n == 3);
    b.setNotReady();
    QTest::mouseClick(&b, Qt::LeftButton);
    CHECK(n == 3 && b.toolTip() == "Ещё не готово");
    CHECK(b.sizeHint().height() == 28);

    Switch s("Фон");
    s.resize(s.sizeHint());
    QTest::mouseClick(&s, Qt::LeftButton);
    CHECK(s.isChecked());

    // Ползунок: щелчок по дорожке ставит сразу туда
    Slider sl("Размер", 0, 100);
    sl.resize(100, 28);
    QTest::mousePress(&sl, Qt::LeftButton, {}, {30, 14});
    QTest::mouseMove(&sl, {70, 14});
    QTest::mouseRelease(&sl, Qt::LeftButton, {}, {70, 14});
    CHECK(sl.value() == 70);
    QTest::mouseClick(&sl, Qt::LeftButton, {}, {0, 14});
    CHECK(sl.value() == 0);
    QTest::keyClick(&sl, Qt::Key_Right);
    CHECK(sl.value() == 1);

    // Поле с числом
    NumberField f("Размер", 56, 1, 200, 1);
    double got = -1;
    f.onChange = [&](double v) { got = v; };
    auto type = [&](const QString &t) { f.setText(t); QTest::keyClick(&f, Qt::Key_Return); };
    type("60,5");
    CHECK(got == 60.5 && f.text() == "60,5");
    type("60.24");
    CHECK(got == 60.2 && f.text() == "60,2");
    type("999");
    CHECK(got == 200 && f.text() == "200");
    type("абв");
    CHECK(got == 200 && f.text() == "200");
    f.setText("5");
    QTest::keyClick(&f, Qt::Key_Escape);
    CHECK(f.text() == "200" && f.value() == 200);
    QTest::keyClick(&f, Qt::Key_Down, Qt::ShiftModifier);
    CHECK(got == 190);
    f.setMixed();
    CHECK(f.text() == "—");
    type("190");
    CHECK(f.text() == "190");

    Segmented g("Место", {"Верх", "Центр", "Низ"}, 2);
    g.resize(188, 28);
    g.setItemEnabled(1, false);
    QTest::mouseClick(&g, Qt::LeftButton, {}, {20, 14});
    CHECK(g.current() == 0);
    QTest::mouseClick(&g, Qt::LeftButton, {}, {94, 14});
    CHECK(g.current() == 0);
    QTest::keyClick(&g, Qt::Key_Right);
    CHECK(g.current() == 2);

    ComboBox c("Шрифт", {"а", "б", "в"});
    QTest::keyClick(&c, Qt::Key_Down);
    QTest::keyClick(&c, Qt::Key_End);
    QTest::keyClick(&c, Qt::Key_Down);
    CHECK(c.current() == 2 && c.currentText() == "в");

    // Перенос строк занимает ровно столько, сколько в макете
    Label l("Нажмите «Автосубтитры»: программа распознает речь и расставит текст по времени.", 13, 400, theme::kGray);
    l.setWrap(1.45);
    CHECK(l.heightForWidth(248) == 57);
}

// Вкладка «Звук» без окна: снимки для сверки с листами Sound*
// Второй щелчок по списку закрывает окошко анимаций и заново его не открывает
static void pressTwice() {
    QWidget w;
    w.resize(780, 300);
    auto *box = new ComboBox("Анимация", {"Нет"}, 0, &w);
    box->setGeometry(600, 100, 160, 28);
    QPointer<AnimPopup> pop;
    int opened = 0;
    box->onOpen = [&] { ++opened; pop = new AnimPopup(&w, core::CueStyle()); pop->setAttribute(Qt::WA_DeleteOnClose); pop->openAt(box); };
    w.show();
    CHECK(QTest::qWaitForWindowExposed(&w));
    const auto press = [&] { QTest::mouseClick(w.windowHandle(), Qt::LeftButton, {}, box->geometry().center()); QTest::qWait(80); };
    press();
    CHECK(opened == 1 && pop && pop->isVisible());
    press();
    CHECK(opened == 1 && (!pop || !pop->isVisible()));
    QTest::qWait(600);
    press();
    CHECK(opened == 2 && pop && pop->isVisible());
    if (pop) pop->close();
    // Надпись посередине: окошко рядом с ней, но на свой список не заходит
    const QRect area = w.screen()->availableGeometry(), list(box->mapToGlobal(QPoint()), box->size());
    for (const int x : {60, 200, 400}) for (const int wide : {100, 300, 700}) {
        AnimPopup a(&w, core::CueStyle());
        a.avoid = {area.left() + x, area.top() + area.height() / 2 - 20, wide, 40};
        a.openAt(box);
        const QRect at(a.mapToGlobal(a.body().topLeft()), a.body().size());
        if (at.intersects(list) || !area.contains(at)) std::printf("окошко %d,%d %dx%d, список %d,%d, экран %d,%d %dx%d\n", at.x(), at.y(), at.width(), at.height(), list.x(), list.y(), area.x(), area.y(), area.width(), area.height());
        CHECK(!at.intersects(list) && area.contains(at));
        a.close();
    }
}

// Видео на запертой дорожке: числа видны, но не меняются; отперли — меняются
static void shutVideo() {
    using namespace core;
    QTemporaryDir dir;
    Settings s(dir.path());
    SidePanel right(false);
    right.setAttribute(Qt::WA_DontShowOnScreen);
    right.resize(300, 431);
    right.setTab(Tab::Decor);
    right.show();
    ProTab a(right, s, nullptr);
    Project p;
    Media m; m.id = {4, 1}; m.type = int(MediaType::Video); m.path = "C:/к/видео.mp4"; m.duration = 4 * kFlicks; p.put(m);
    Track t; t.id = {2, 1}; t.type = int(TrackType::Video); p.put(t);
    Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = 4 * kFlicks; p.put(c);
    const auto shown = [&](bool shut) {
        Track x = t; x.locked = shut; p.put(x);
        a.show(p, {c.id}, kFlicks);
        QTest::qWait(60);
        const auto *f = a.control<NumberField>("Размер");
        CHECK(f != nullptr);
        CHECK(f && f->isEnabled() == !shut);
    };
    for (const bool shut : {false, true, false, true}) shown(shut);
}

// Английский под переводом: виден, правится, вписывается там, где его не было
static void underText(const QDir &d) {
    QWidget w;
    w.setAttribute(Qt::WA_DontShowOnScreen);
    w.resize(300, 200);
    core::Cue c;
    c.id = {1, 1}; c.end = core::kFlicks; c.text = "Привет"; c.original = "Hello\nthere";
    const core::Grid g{core::Project()};
    CueEditor with(c, g, false, true, &w);
    c.original.clear();
    CueEditor bare(c, g, false, true, &w), film(c, g, false, true, &w, true);
    w.show();
    for (CueEditor *e : {&with, &bare}) { e->resize(300, e->wantedHeight()); e->show(); }
    CHECK(with.under() && with.under()->text() == "Hello there" && !with.under()->isHidden() && !with.newOriginal());
    CHECK(bare.under()->isHidden() && bare.under()->placeholderText() == "Английского текста нет — впишите" && !film.under() && with.wantedHeight() == bare.wantedHeight() + 32);
    CHECK(with.grab().save(d.filePath("реплика_английский.png")));
    int resized = 0, done = -1;
    bare.onResize = [&] { ++resized; };
    bare.onDone = [&](int step) { done = step; };
    bare.showOriginal();
    CHECK(resized == 1 && !bare.under()->isHidden() && bare.wantedHeight() == with.wantedHeight());
    bare.beginOriginal();                                      // только английский: перевод — строкой
    CHECK(resized == 2 && bare.only() && bare.field()->isHidden() && bare.start()->isHidden() && bare.wantedHeight() < with.wantedHeight());
    bare.resize(300, bare.wantedHeight());
    CHECK(bare.grab().save(d.filePath("реплика_только_английский.png")));
    QTest::keyClicks(bare.under(), "Hi! ");
    CHECK(bare.newOriginal() && *bare.newOriginal() == "Hi!" && bare.text().text == "Привет");
    QTest::keyClick(bare.under(), Qt::Key_Return);
    CHECK(done == 0);
    c.original = "другое";
    bare.setTimes(c);                                          // печатают — со стороны не меняется
    with.setTimes(c);
    CHECK(bare.under()->text() == "Hi! " && with.under()->text() == "другое");
}

static void soundPanels(const QDir &d) {
    using namespace core;
    QTemporaryDir dir;
    Settings s(dir.path());
    SidePanel left(true), right(false);
    for (SidePanel *p : {&left, &right}) { p->setAttribute(Qt::WA_DontShowOnScreen); p->resize(300, 431); p->setTab(Tab::Sound); p->show(); }
    SoundTab a(left, right, s, nullptr);
    a.speechIn = [](const Media &m, int) { return std::optional(m.path == "Озвучка 2" ? .8 : 0.); };
    Project p;
    const auto media = [&](int n, MediaType type, const char *path, double length) { Media m; m.id = {1, std::uint64_t(n)}; m.type = int(type); m.path = path; m.duration = std::int64_t(length * kFlicks); p.put(m); return m.id; };
    const auto lane = [&](int n, const char *name, double db) { Track t; t.id = {2, std::uint64_t(n)}; t.type = int(TrackType::Audio); t.name = name; t.order = n; t.volume = gainOf(db); p.put(t); return t.id; };
    const auto piece = [&](int n, const Id &on, const Id &of) { Clip c; c.id = {3, std::uint64_t(n)}; c.track = on; c.media = of; c.length = 5 * kFlicks; p.put(c); return c.id; };
    const Id voice = lane(1, "Голос", -2), music = lane(2, "Музыка", -9), own = lane(3, "Озвучка", -3);
    const Id film = piece(1, voice, media(1, MediaType::Video, "интервью.mp4", 60)), song = piece(2, music, media(2, MediaType::Audio, "фон.mp3", 60)), said = piece(3, own, media(3, MediaType::Audio, "Озвучка 2", 20));
    { Clip c = *p.get<Clip>(said); c.fadeIn = kFlicks * 4 / 10; p.put(c); }
    using P = SoundPick;
    // Открыта другая вкладка: панель не строится, а выбранное помнится; вернулись — всё на месте
    {
        bool open = false;
        a.seen = [&] { return open; };
        a.show(p, {P::Track, {}, voice});
        a.refresh(); a.plugsChanged(); a.setSplitting(.5); a.setSplitting(-1);
        CHECK(a.title().isEmpty() && a.strips().isEmpty() && a.pick().track == voice);
        open = true;
        a.wake();
        CHECK(a.title() == "Голос" && a.strips().size() == 3);
        a.seen = nullptr;
        a.show(Project(), {});
    }
    const auto shot = [&](const char *name, const P &pick, int high = 431) {
        a.onEdit = [&](Project q, const QString &, const QString &) { p = q; a.show(p, a.pick()); };
        a.show(p, pick);
        sound::Heard h;
        h.tracks = {{voice, float(gainOf(-20)), float(gainOf(-23))}, {music, float(gainOf(-32)), float(gainOf(-36))}, {own, float(gainOf(-1)), float(gainOf(-14))}};
        h.left = float(gainOf(-11)); h.right = float(gainOf(-15)); h.whole = -14.2; h.peak = gainOf(-.9);
        a.heard(h, 1, true);
        QImage img(600, high, QImage::Format_ARGB32);
        for (SidePanel *x : {&left, &right}) x->resize(300, high);
        QCoreApplication::processEvents();
        QPainter q(&img);
        left.grab(); right.grab();
        QCoreApplication::processEvents();
        q.drawPixmap(0, 0, left.grab());
        q.drawPixmap(300, 0, right.grab());
        q.end();
        CHECK(img.save(d.filePath(QString(name) + ".png")));
    };
    const P clip{P::Clips, {said}, {}}, track{P::Track, {}, music};
    shot("SoundVoice", clip);
    shot("SoundMix", {P::Clips, {film}, {}});
    shot("SoundMany", {P::Clips, {said, song}, {}});
    a.onEdit = [&](Project q, const QString &, const QString &) { p = q; a.show(p, a.pick()); };
    a.show(p, track);
    QCoreApplication::processEvents();
    { auto *w = a.control<Switch>("Тише, когда говорят"); CHECK(w && w->isEnabled()); if (w) w->click(); }
    CHECK(bool(p.get<Track>(music)->duck.under));
    shot("SoundMusic", track);
    shot("SoundOut", {P::Output, {}, {}});
    shot("SoundPro", clip);
    for (const char *k : {"clipFx", "fades", "channels", "duck"}) a.openSection(k, true);
    { SoundChain c; addSound(c, SoundFx::Equalizer); addSound(c, SoundFx::Compressor); addSound(c, SoundFx::Balance); p = withChain(p, said, c); Clip k = *p.get<Clip>(said); k.channels = Channels::Left; p.put(k); }
    shot("SoundAll-кусок", clip, 700);
    shot("SoundAll-дорожка", track, 700);
    { Track t = *p.get<Track>(own); t.locked = true; t.solo = true; p.put(t); t = *p.get<Track>(voice); t.muted = true; p.put(t); }
    for (const char *k : {"clipFx", "fades", "channels", "duck"}) a.openSection(k, false);
    shot("SoundAll-заперта", clip);
    for (int i = 4; i < 12; ++i) lane(i, "Ещё дорожка", 0);
    shot("Sound-много-дорожек", clip);
    for (SidePanel *x : {&left, &right}) x->setFixedWidth(240);
    shot("Sound-узко", clip);
    for (SidePanel *x : {&left, &right}) x->setFixedWidth(300);
    p = {};
    shot("SoundNone", {});
}

// Панель реплики: снимки для сверки с листами TabPro, AllText и WinGrad
// Окно «Шрифты»: разделы, поиск, выделение, категории, примерка, применение. Окошки не показываются
static void fontsWindow(const QDir &d) {
    struct Hide : QObject {
        bool eventFilter(QObject *o, QEvent *e) override {
            if (auto *w = e->type() == QEvent::Polish ? qobject_cast<QWidget *>(o) : nullptr; w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    qApp->installEventFilter(&hide);
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("models/Fonts");
    Settings s(dir.path());
    s.set("fontsRecent", QJsonArray{"Georgia"});              // прежняя настройка
    FontShop shop(s);
    const auto until = [](const std::function<bool()> &ok, int ms = 15000) { QElapsedTimer t; t.start(); while (!ok() && t.elapsed() < ms) QTest::qWait(10); return ok(); };
    CHECK(!shop.ready() && shop.here("Что угодно"));
    int reads = 0;
    shop.onRead = [&] { ++reads; };
    shop.setFolder(dir.path() + "/models");
    CHECK(until([&] { return shop.ready() && reads == 1; }));
    CHECK(shop.fonts().size() > 20 && shop.names().contains("Arial") && shop.recent() == QStringList{"Georgia"} && !shop.find("Arial")->added);
    shop.here("Segoe UI Semibold"); shop.here("Нет такого шрифта");
    CHECK(until([&] { return !shop.here("Нет такого шрифта"); }) && shop.here("Segoe UI Semibold") && shop.here("arial"));

    QWidget owner;
    owner.setAttribute(Qt::WA_DontShowOnScreen);
    owner.resize(1366, 768);
    owner.show();
    QStringList live, applied;
    int pictures = 0;
    FontWindow::Links l;
    l.now = "Arial";
    l.sample = "Сначала проверим звук";
    l.bold = true;
    l.live = [&](const QString &f) { live << f; };
    l.apply = [&](const QString &f) { applied << f; };
    l.picture = [&](const QString &, const QString &, const QSize &px, std::function<void(const QImage &)> done) { ++pictures; QImage i(px, QImage::Format_RGB32); i.fill(QColor(0x2b, 0x3a, 0x42)); done(i); };
    shop.change([](core::FontShelf &x) { x.setFavorite({"Arial", "Verdana", "Georgia", "Impact"}, true); x.put(x.add("Титры"), {"Arial", "Verdana"}, true); x.put(x.add("Обложки"), {"Impact"}, true); x.recent.clear(); });
    auto *w = new FontWindow(&owner, shop, l);
    QPointer<FontWindow> alive = w;
    w->ask();
    w->resize(940 + 2 * Dialog::kMargin, 580 + 2 * Dialog::kMargin);
    const auto drawn = [&] { return until([&] { w->grab(); return w->drawn(); }); };
    const auto shot = [&](const QString &name) { CHECK(drawn()); w->grab(); CHECK(w->grab(w->body()).save(d.filePath(name + ".png"))); };
    CHECK(w->body().size() == QSize(940, 580) && w->current() == "Arial" && w->picked() == QStringList{"Arial"} && w->focusWidget() == w->find() && pictures == 1);
    CHECK(w->shown().mid(0, 5) == QStringList{"#Избранные 4", "Arial", "Georgia", "Impact", "Verdana"} && w->shown()[5].startsWith("#Все шрифты "));
    CHECK(w->rowRect(1).topLeft() - w->body().topLeft() == QPoint(200, 86 + 28) && w->rowRect(1).size() == QSize(474, 42));
    CHECK(w->sectionRect(core::kCatalogFonts).topLeft() - w->body().topLeft() == QPoint(12, 86 + 92) && w->sectionRect(core::kOwnFonts).top() - w->body().top() == 86 + 60 + 32 + 120 + 32);
    CHECK(w->cardLines().value(1) == "Есть русские буквы" && w->cardLines().value(0).contains(" начертани") && w->chips().size() == 1);
    shot("WinFonts");
    // Примерка: выбрали — на видео, вернулись к своему — прежний; шагов не пишет
    const auto press = [&](const QPoint &p, Qt::KeyboardModifiers k = {}, Qt::MouseButton b = Qt::LeftButton) { QTest::mousePress(w, b, k, p); QTest::mouseRelease(w, b, k, p); };
    const auto at = [&](const QString &f) { return QRect(w->rowRect(w->rowOf(f))).center(); };
    CHECK(live.isEmpty());
    press(at("Impact"));
    CHECK(live == QStringList{"Impact"} && w->current() == "Impact" && pictures == 2);
    // Настоящую мышь не трогаем: событие — прямо окну
    const auto over = [&](const QPoint &p) { QMouseEvent m(QEvent::MouseMove, p, w->mapToGlobal(p), Qt::NoButton, Qt::NoButton, {}); QApplication::sendEvent(w, &m); };
    over(at("Verdana"));
    CHECK(until([&] { return live.last() == "Verdana"; }, 2000));
    over(w->sectionRect(0).center());
    CHECK(until([&] { return live.last() == "Impact"; }, 2000));
    w->video()->click();
    CHECK(live.last().isEmpty() && !shop.shelf().video);
    w->video()->click();
    CHECK(live.last() == "Impact");
    press(at("Arial"));
    CHECK(live.last().isEmpty());
    // Клавиши: стрелки перескакивают подзаголовок, выделение одно
    for (int i = 0; i < 4; ++i) QTest::keyClick(w->find(), Qt::Key_Down);
    CHECK(w->current() == w->shown()[6] && w->picked().size() == 1);
    for (int i = 0; i < 6; ++i) QTest::keyClick(w->find(), Qt::Key_Up);
    CHECK(w->current() == "Arial");
    QTest::keyClick(w->find(), Qt::Key_PageDown);
    CHECK(w->rowOf(w->current()) == 10);
    // Поиск и «Русские буквы»
    QTest::keyClicks(w->find(), "times new");
    CHECK(w->shown() == QStringList{"#Все шрифты 1", "Times New Roman"} && w->current().isEmpty() && !w->applyButton()->isEnabled() && live.last().isEmpty());
    QTest::keyClick(w->find(), Qt::Key_Return);
    CHECK(alive && applied.isEmpty());
    w->find()->setText("webdings");
    CHECK(w->shown().size() == 2);
    w->russian()->click();
    CHECK(w->shown().isEmpty() && w->emptyText() == "Под поиск и фильтры ничего не подошло." && shop.shelf().russian);
    w->russian()->click();
    w->find()->clear();
    // Выделение нескольких, избранное, категории
    press(at("Arial"));
    press(at("Impact"), Qt::ShiftModifier);
    CHECK(w->picked() == QStringList{"Arial", "Georgia", "Impact"} && w->current() == "Impact" && w->cardLines().last() == "Выбрано: 3");
    press(at("Georgia"), Qt::ControlModifier);
    CHECK(w->picked() == QStringList{"Arial", "Impact"} && w->current() == "Impact");
    press(at("Impact"), Qt::ControlModifier);
    CHECK(w->picked() == QStringList{"Arial"} && w->current() == "Arial");
    press(at("Impact"), Qt::ControlModifier);
    const auto drag = [&](const QPoint &a, const QPoint &b) { QTest::mousePress(w, Qt::LeftButton, {}, a); QMouseEvent m(QEvent::MouseMove, b, w->mapToGlobal(b), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(w, &m); w->grab(); QTest::mouseRelease(w, Qt::LeftButton, {}, b); };
    drag(at("Arial"), w->sectionRect(core::kOwnFonts + 1).center());
    CHECK(shop.shelf().own[1].fonts == std::vector<std::string>{"Impact", "Arial"} && w->picked().size() == 2);
    drag(at("Verdana"), w->sectionRect(core::kCatalogFonts).center());                      // туда нельзя
    CHECK(shop.shelf().own[1].fonts.size() == 2 && w->section() == core::kAllFonts);
    press(w->starRect(w->rowOf("Verdana")).center());
    CHECK(!shop.shelf().favorite("Verdana") && w->shown()[0] == "#Избранные 3");
    w->setSection(core::kFavoriteFonts);
    CHECK(w->shown() == QStringList{"#Избранное 3", "Arial", "Georgia", "Impact"});
    w->setSection(core::kOwnFonts + 1);
    CHECK(w->shown() == QStringList{"#Обложки 2", "Impact", "Arial"});
    QList<MenuItem> m = w->rowMenu("Impact");
    CHECK(m.size() == 3 && m[0].text == "Убрать из избранного" && m[1].sub().size() == 4 && m[1].sub()[1].checked && m[2].text == "Убрать из этой категории");
    w->setCurrent("Impact");
    w->rowMenu("Impact")[2].run();
    CHECK(w->shown() == QStringList{"#Обложки 1", "Arial"} && w->current().isEmpty());
    shot("WinFonts-категория");
    // Новая категория, переименование, удаление
    w->setCurrent("Arial");
    w->categories("Arial").last().run();
    CHECK(w->naming() && w->naming()->title() == "Новая категория");
    w->naming()->field()->setText("титры ");
    w->naming()->okButton()->click();
    CHECK(w->question() && w->question()->text() == "Категория «титры» уже есть." && shop.shelf().own.size() == 2);
    w->question()->close();
    w->categories("Arial").last().run();
    w->naming()->field()->setText("Мемы");
    w->naming()->okButton()->click();
    CHECK(shop.shelf().own.size() == 3 && shop.shelf().own[2].fonts == std::vector<std::string>{"Arial"} && w->section() == core::kOwnFonts + 1);
    w->sectionMenu(core::kOwnFonts + 2)[0].run();
    w->naming()->field()->setText("Приколы");
    w->naming()->okButton()->click();
    w->sectionMenu(core::kOwnFonts + 2)[1].sub()[5].run();
    CHECK(shop.shelf().own[2].name == "Приколы" && shop.shelf().own[2].color == core::kFontColors[5]);
    w->sectionMenu(core::kOwnFonts)[3].run();
    CHECK(w->question() && w->question()->text().contains("Титры"));
    w->question()->buttons().last()->click();
    QTest::qWait(20);
    CHECK(shop.shelf().own.size() == 2 && w->section() == core::kOwnFonts && w->shown()[0] == "#Обложки 1");
    // Шрифт появился в папке, пока окно открыто: список пересобрался, новый — первым; удалили — пропал
    w->setSection(core::kAllFonts);
    const bool had = shop.find("Inter");
    CHECK(QFile::copy(QStringLiteral(LAS_SOURCE) + "/res/fonts/Inter-Regular.ttf", dir.path() + "/models/Fonts/Inter-Regular.ttf"));
    CHECK(until([&] { const auto *f = shop.find("Inter"); return f && (had || f->added); }));
    if (!had) CHECK(w->shown()[w->shown().indexOf(QRegularExpression("#Все.*")) + 1] == "Inter" && w->current() == "Arial");
    CHECK(QFile::remove(dir.path() + "/models/Fonts/Inter-Regular.ttf"));
    CHECK(until([&] { return bool(shop.find("Inter")) == had; }));
    // «Применить»: окно закрывается само, прежний вид не мелькает
    w->setCurrent("Georgia");
    live.clear();
    QTest::keyClick(w->find(), Qt::Key_Return);
    CHECK(applied == QStringList{"Georgia"} && live.isEmpty());
    QTest::qWait(20);
    CHECK(!alive);
    // Закрыли — примерка убрана; всё запомнено
    w = new FontWindow(&owner, shop, l);
    w->ask();
    w->setCurrent("Impact");
    CHECK(live == QStringList{"Impact"});
    w->close();
    CHECK(live.last().isEmpty() && applied.size() == 1);
    FontShop same(s);
    CHECK(same.shelf() == shop.shelf());
    // Не прочитан список — окно всё равно открывается, а пустым раздел не называет
    l.live = {};
    w = new FontWindow(&owner, same, l);
    w->ask();
    CHECK(w->rows().isEmpty() && w->emptyText().isEmpty() && w->video()->isHidden());
    w->close();
    CHECK(fontSize(1) == "1 КБ" && fontSize(219136) == "214 КБ" && fontSize(1048576) == "1,0 МБ" && fontSize(2411725) == "2,3 МБ");
    qApp->removeEventFilter(&hide);
}

// Каталог и свои файлы
static void fontsLoad(const QDir &d) {
    struct Hide : QObject {
        bool eventFilter(QObject *o, QEvent *e) override {
            if (auto *w = e->type() == QEvent::Polish ? qobject_cast<QWidget *>(o) : nullptr; w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    qApp->installEventFilter(&hide);
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("models/Fonts");
    QDir(dir.path()).mkpath("свои");
    const QString folder = dir.path() + "/models/Fonts/";
    const auto until = [](const std::function<bool()> &ok, int ms = 15000) { QElapsedTimer t; t.start(); while (!ok() && t.elapsed() < ms) QTest::qWait(10); return ok(); };
    const auto named = fontNamed;
    CHECK(!named("Qwera").isEmpty());
    const auto put = [&](const QString &file, const QByteArray &b) { QFile f(file); if (f.open(QIODevice::WriteOnly)) f.write(b); return file; };
    const auto net = std::make_shared<FontNet>();
    QStringList rows;
    const auto offer = [&](const char *name, int group, bool works, bool honest) { rows << fontOffer(*net, name, group, works, honest); };
    offer("Qwera", 0, true, true); offer("Qwerb", 0, true, true); offer("Qwerc", 0, false, true); offer("Qwerd", 0, true, false); offer("Qwere", 0, true, true); offer("Qwerf", 1, true, true);
    Settings s(dir.path());
    QWidget owner;
    owner.setAttribute(Qt::WA_DontShowOnScreen);
    owner.resize(1366, 768);
    owner.show();
    Tasks tasks(&owner, s);
    FontShop shop(s);
    CHECK(shop.fonts().empty());
    {   // Настоящий каталог: у каждого файла — размер, сумма и адрес закреплённой версии; образцов столько же
        Settings own(dir.path() + "/каталог");
        FontShop real(own);
        real.net.tasks = &tasks;
        real.net.http = [net] { return net; };
        QDir(dir.path()).mkpath("каталог/m/Fonts");
        real.setFolder(dir.path() + "/каталог/m");
        CHECK(until([&] { return real.ready(); }));
        QFile f(":/catalog/fonts.json");
        CHECK(f.open(QIODevice::ReadOnly));
        const auto all = QJsonDocument::fromJson(f.readAll()).object()["fonts"].toArray();
        int good = 0;
        for (const auto &x : all) good += real.loadable(x.toObject()["name"].toString()) && x.toObject()["faces"].toInt() > 0;
        CHECK(all.size() == 66 && good == 66 && QImage(":/catalog/fonts.png").size() == QSize(2 * FontShop::kSampleSize.width(), 66 * 2 * FontShop::kSampleSize.height()));
        CHECK(!real.find("Pixelify Sans")->russian || real.find("Pixelify Sans")->here);
    }
    shop.readCatalog(fontCatalog(rows));
    QStringList told, lost, later;
    shop.net.tasks = &tasks;
    shop.net.http = [net] { return net; };
    shop.net.options.waits = {5};
    shop.net.tell = [&](const QString &x) { told << x; };
    QObject::connect(&shop, &FontShop::failed, [&](const QStringList &l) { lost << l; });
    shop.setFolder(dir.path() + "/models");
    CHECK(until([&] { return shop.ready(); }) && shop.find("Qwera") && !shop.find("Qwera")->here && shop.loadable("Qwera") && !shop.names().contains("Qwera"));
    CHECK(!shop.loadable("Arial") && !shop.loadable("Нет такого"));
    CHECK(shop.sample("Arial").isNull() && until([&] { return !shop.sample("Qwera").isNull(); }) && shop.sample("Qwera").size() == FontShop::kSampleSize * 2);

    FontWindow::Links l;
    l.now = "Arial";
    l.live = [](const QString &) {};
    l.later = [&](const QString &f) { later << f; };
    l.waits = [&](const QString &f) { return later.contains(f); };
    auto *w = new FontWindow(&owner, shop, l);
    QPointer<FontWindow> alive = w;
    w->ask();
    w->resize(940 + 2 * Dialog::kMargin, 580 + 2 * Dialog::kMargin);
    CHECK(!w->shown().contains("Qwera"));                       // нескачанные — только в своих разделах
    w->setSection(core::kCatalogFonts);
    CHECK(w->shown().size() == 6 && w->shown()[1] == "Qwera" && w->loadAll()->isVisibleTo(w));
    w->setCurrent("Qwera");
    CHECK(until([&] { w->grab(); return w->drawn(); }) && w->applyButton()->text() == "Скачать и применить" && w->cardLines() == QStringList{"1 начертание", "Есть русские буквы"});
    CHECK(w->grab(w->body()).save(d.filePath("WinFontsGet.png")));
    // Ссылка в строке — только скачать; кнопка тем временем предлагает применить
    net->slow = 5;
    const QPoint at = w->loadRect(w->rowOf("Qwera")).center();
    QTest::mousePress(w, Qt::LeftButton, {}, at);
    QTest::mouseRelease(w, Qt::LeftButton, {}, at);
    CHECK(shop.loading("Qwera") && later.isEmpty() && w->applyButton()->text() == "Качается… — применить" && w->loadRect(w->rowOf("Qwera")).isEmpty() && !tasks.blocks(Leaving::Quit));
    CHECK(until([&] { w->grab(); return w->drawn(); }) && w->grab(w->body()).save(d.filePath("WinFontsGet-качается.png")));
    w->applyButton()->click();
    CHECK(later == QStringList{"Qwera"} && w->applyButton()->text() == "Качается… (применится)" && !w->applyButton()->isEnabled() && alive);
    CHECK(until([&] { return shop.find("Qwera")->here; }) && !shop.loading("Qwera") && told.isEmpty() && QFile::exists(folder + "Qwera[wght].ttf") && shop.find("Qwera")->added);
    CHECK(until([&] { return !QDir(folder + ".load").exists(); }) && w->applyButton()->text() == "Применить");
    // «Остановить» — снова «Скачать», начатое осталось
    shop.load({"Qwere"});
    QTest::qWait(60);
    tasks.stopAll();
    CHECK(until([&] { return !shop.loading("Qwere"); }) && lost == QStringList{"Qwere"} && told.isEmpty() && shop.loadable("Qwere") && !shop.find("Qwere")->here);
    lost.clear();
    net->slow = 0;
    // «Скачать все»: два не вышли — одна плашка, остальные на месте
    w->loadAll()->click();
    CHECK(shop.loading("Qwerb") && shop.loading("Qwere") && !shop.loading("Qwerf"));
    CHECK(until([&] { return !shop.loading("Qwerb") && !shop.loading("Qwerd"); }) && shop.find("Qwerb")->here && shop.find("Qwere")->here && !shop.find("Qwerc")->here && !shop.find("Qwerd")->here);
    CHECK(told == QStringList{"Не удалось скачать 2 шрифта. Проверьте интернет и попробуйте ещё раз."} && lost == QStringList{"Qwerc", "Qwerd"} && !QFile::exists(folder + "Qwerd[wght].ttf"));
    told.clear();
    shop.load({"Qwerc"});
    CHECK(until([&] { return !told.isEmpty(); }) && told[0] == "Не удалось скачать шрифт «Qwerc». Проверьте интернет и попробуйте ещё раз.");
    // Имя файла занято другим шрифтом — « (2)»
    put(folder + "Qwerf[wght].ttf", named("Zzzzz"));
    shop.load({"Qwerf"});
    CHECK(until([&] { return shop.find("Qwerf")->here && shop.find("Zzzzz"); }) && QFile::exists(folder + "Qwerf[wght] (2).ttf"));

    // Свои файлы: новый, нечитаемый, такой же, занятое имя
    QStringList pick;
    shop.pickFiles = [&](QWidget *) { return pick; };
    const auto over = [&] { return until([&] { return shop.canAdd(); }); };
    const auto files = [&] { return QDir(folder).entryList(QDir::Files); };
    const auto before = files().size();
    pick = {put(dir.path() + "/свои/Мой.ttf", named("Moyaa")), put(dir.path() + "/свои/Плохой.ttf", "не шрифт")};
    w->addOwn()->click();
    CHECK(!shop.canAdd() && over() && until([&] { return w->current() == "Moyaa"; }) && w->section() == core::kAllFonts && shop.find("Moyaa")->added);
    CHECK(shop.question() && shop.question()->text() == "Не получилось прочитать как шрифт: Плохой.ttf." && files().size() == before + 1);
    if (shop.question()) shop.question()->close();
    pick = {dir.path() + "/свои/Мой.ttf"};
    shop.addFiles(w);
    CHECK(until([&] { return bool(shop.question()) && shop.question()->text().contains("Moyaa"); }));
    if (shop.question()) { CHECK(shop.question()->text() == "Шрифт «Moyaa» уже есть в папке шрифтов LasSubbik 2." && !shop.question()->check()); shop.question()->buttons()[1]->click(); }
    CHECK(over() && files().size() == before + 1 && files().filter(".old").isEmpty() && files().contains("Мой.ttf"));
    QDir(dir.path()).mkpath("свои/2");
    pick = {put(dir.path() + "/свои/2/Мой.ttf", named("Drugo"))};
    shop.addFiles(w);
    CHECK(until([&] { return bool(shop.question()) && shop.question()->text().startsWith("Файл «Мой.ttf»"); }));
    if (shop.question()) { CHECK(shop.question()->buttons().size() == 3); shop.question()->buttons()[2]->click(); }
    CHECK(over() && files().contains("Мой (2).ttf") && until([&] { return shop.find("Drugo") && shop.find("Moyaa"); }));
    // Несколько: «Для всех таких файлов» — вопрос один; пропустили — ничего не изменилось
    pick = {dir.path() + "/свои/Мой.ttf", dir.path() + "/свои/2/Мой.ttf"};
    const auto now = files();
    shop.addFiles(w);
    CHECK(until([&] { return bool(shop.question()) && shop.question()->check(); }));
    if (shop.question() && shop.question()->check()) { shop.question()->check()->setChecked(true); shop.question()->buttons()[0]->click(); }
    CHECK(over() && files() == now);
    if (alive) w->close();
    qApp->removeEventFilter(&hide);
}

static void cuePanel(const QDir &d) {
    using namespace core;
    struct Hide : QObject {                        // окошки — тоже без показа
        bool eventFilter(QObject *o, QEvent *e) override {
            if (auto *w = e->type() == QEvent::Polish ? qobject_cast<QWidget *>(o) : nullptr; w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    qApp->installEventFilter(&hide);
    QTemporaryDir dir;
    Settings s(dir.path());
    SidePanel right(false);
    right.setAttribute(Qt::WA_DontShowOnScreen);
    right.resize(300, 431);
    right.setTab(Tab::Subs);
    right.show();
    board::clear(right.page(Tab::Subs)->layout());
    Project p;
    Track t; t.id = {2, 1}; t.type = int(TrackType::Subs); p.put(t);
    Cue c; c.id = {3, 1}; c.track = t.id; c.end = 3 * kFlicks; c.text = "Сначала проверим звук"; p.put(c);
    ProCue a(right.page(Tab::Subs), s, nullptr);
    QString title;
    std::int64_t time = kFlicks;
    const auto again = [&] { a.show(p, {c.id}, c.id); };
    const auto settle = [] { for (int i = 0; i < 4; ++i) QCoreApplication::processEvents(); };
    const auto look = [&] { return styleAt(p, *p.get<Cue>(c.id), time); };
    a.where = [&] { return KeyPlace{time, false}; };
    a.onEdit = [&](Project q, const QString &x, const QString &) { p = std::move(q); title = x; again(); };
    const auto shot = [&](const QString &name, int high) {
        right.resize(300, high);
        settle();
        right.grab();
        settle();
        CHECK(right.grab().save(d.filePath(name + ".png")));
    };
    again();
    shot("ProCue", 431);
    // Наверху — главное, разделы свёрнуты, ромбов нет: ничего не движется
    CHECK(a.control<ComboBox>("Стиль")->shown() == "Автосубтитры" && a.control<NumberField>("Обводка") && a.control<NumberField>("Размер") && a.control<Switch>("Тень") && !a.control<Switch>("Обводка 2") && !a.control<Switch>("Сияние") && !a.control<KeyButton>("Точка: Размер"));
    const char *const all[] = {"letters", "place", "form", "fx:stroke0", "fx:stroke1", "fx:stroke2", "fx:shadow", "fx:glow", "fx:box", "fx:innerGlow", "fx:innerShadow", "fx:bevel", "fx:volume", "fx:wear"};
    // Все выключатели: включён — строки под ним; число уходит в вид
    const auto flip = [&](const char *name, const char *step, auto on) {
        if (!a.control<Switch>(name)) {                        // нет в списке — из «+ Добавить»
            bool found = false;
            for (const MenuItem &m : a.fxMenu()) if (m.text == QString(name).remove(u'2').trimmed()) { found = true; m.run(); break; }
            settle();
            CHECK(found && on(look()) && title == step);
        }
        auto *w = a.control<Switch>(name);
        CHECK(w != nullptr);
        if (!w) return;
        const bool was = on(look());
        w->click();
        settle();
        CHECK(on(look()) != was && title == step);
        CHECK(a.control<Switch>(name));                        // выключенное остаётся в списке
        if (was && a.control<Switch>(name)) { a.control<Switch>(name)->click(); settle(); }
        CHECK(on(look()) && a.control<Switch>(name)->isChecked());
    };
    flip("Обводка 2", "Оформление: обводка", [](const CueStyle &x) { return x.second.on; });
    flip("Фон", "Оформление: фон", [](const CueStyle &x) { return x.box; });
    flip("Сияние", "Оформление: сияние", [](const CueStyle &x) { return x.glow; });
    flip("Свечение внутри", "Свечение внутри", [](const CueStyle &x) { return x.innerGlow; });
    flip("Внутренняя тень", "Внутренняя тень", [](const CueStyle &x) { return x.innerShadow; });
    flip("Выпуклость", "Выпуклость", [](const CueStyle &x) { return x.bevel; });
    flip("Объём", "Объём", [](const CueStyle &x) { return x.volume; });
    // По одному разделу: числа, списки, ромбы
    const auto only = [&](const char *k) { for (const char *x : all) a.openSection(x, !std::strcmp(x, k)); settle(); };
    const auto type = [&](const char *name, double v) { auto *f = a.control<NumberField>(name); CHECK(f && f->isEnabled()); if (f) f->setValue(v); settle(); };
    { Project q = p; restyle(q, Level::All, {}, [](CueStyle &x) { x.outline.on = x.shadow = true; }); p = q; again(); settle(); }
    only("letters");
    type("Высота букв", 150); type("Интервал букв", 7); type("Интервал строк", 120);
    CHECK(look().high == 150 && look().letters == 7 && look().lines == 120);
    if (auto *b = a.control<Switch>("Текст столбиком")) { b->click(); settle(); CHECK(look().column); a.control<Switch>("Текст столбиком")->click(); settle(); CHECK(!look().column && !a.control<Switch>("Текст столбиком")->isChecked()); a.control<Switch>("Текст столбиком")->click(); settle(); CHECK(look().column && a.control<Switch>("Текст столбиком")->isChecked()); const Project kept = p; a.control<Switch>("Текст столбиком")->click(); settle(); CHECK(!look().column); p = kept; again(); settle(); CHECK(a.control<Switch>("Текст столбиком")->isChecked()); a.control<Switch>("Текст столбиком")->click(); settle(); CHECK(!look().column); } else CHECK(!"столбиком");
    shot("AllText-шрифт", 431);
    // Обводок сколько нужно: порядок меняется, ключи едут со своей, лишняя убирается
    only("fx:stroke1");
    a.addFx("stroke"); settle();
    CHECK(look().rings.size() == 1 && look().rings[0].on && a.control<NumberField>("Обводка 3"));
    type("Обводка 3", 9);
    CHECK(look().rings[0].width == 9 && cueValue(look(), "outline3.width").n == std::vector<double>{9});
    CHECK(styleFrom(toJson(look())) == look());
    { Project q = p; toggleKey(q, c.id, "outline3.width", 0); toggleKey(q, c.id, "outline.width", 0); p = q; again(); settle(); }
    a.orderStrokes({2, 0, 1}); settle();
    CHECK(title == "Порядок обводок" && look().outline.width == 9 && look().second.width == 4 && p.get<Cue>(c.id)->keys.find("outline.width")->keys[0].value.n[0] == 9 && p.get<Cue>(c.id)->keys.find("second.width")->keys[0].value.n[0] == 4 && !p.get<Cue>(c.id)->keys.find("outline3.width"));
    shot("AllText-обводка", 480);
    a.removeFx("stroke0"); settle();
    CHECK(title == "Оформление: убрано" && look().rings.empty() && look().outline.width == 4 && p.get<Cue>(c.id)->keys.find("outline.width")->keys[0].value.n[0] == 4 && !p.get<Cue>(c.id)->keys.find("second.width"));
    { Cue k = *p.get<Cue>(c.id); k.keys = {}; p.put(k); again(); settle(); }
    a.removeFx("glow"); settle();
    CHECK(!look().glow && !a.control<Switch>("Сияние"));
    a.addFx("glow"); settle();
    only("fx:box"); shot("AllText-фон", 431);
    only("place");
    type("Отступ снизу", 200); type("По горизонтали", -40); type("Поворот", 12);
    CHECK(look().offset == 200 && look().side == -40 && look().turn == 12);
    shot("AllText-место", 480);
    only("form");
    // Изгиб: форма, сила, по вертикали; сетка им заменяется
    CHECK(!a.control<NumberField>("Сила") && a.control<ComboBox>("Изгиб")->items().size() == 11);
    a.control<ComboBox>("Изгиб")->setCurrent(4); settle();
    CHECK(look().bend == 4 && look().bendPower == 50 && title == "Изгиб" && a.control<ComboBox>("Изгиб")->currentText() == "Волна");
    type("Сила", -35);
    CHECK(look().bendPower == -35);
    if (auto *b = a.control<CheckBox>("По вертикали")) { b->click(); settle(); CHECK(look().bendUpright && a.control<CheckBox>("По вертикали")->isChecked()); a.control<CheckBox>("По вертикали")->click(); settle(); CHECK(!look().bendUpright); } else CHECK(!"по вертикали");
    shot("AllText-изгиб", 480);
    a.control<ComboBox>("Изгиб")->setCurrent(0); settle();
    CHECK(!look().bend && !a.control<NumberField>("Сила"));
    only("place");
    if (auto *b = a.control<ComboBox>("Смешать с видео")) { b->setCurrent(2); settle(); CHECK(look().blend == 2 && title == "Смешать с видео"); a.control<ComboBox>("Смешать с видео")->setCurrent(0); settle(); }
    only("fx:wear");
    CHECK(!a.control<Button>("Другой узор"));
    a.addFx("wear"); settle();
    CHECK(a.control<Button>("Другой узор"));
    a.openSection("fx:bevel", true); settle();
    type("Потёртость", 35); type("Угол света", 90); type("Мягкость", 9);
    CHECK(look().wear == 35 && look().light == 270 && look().bevelSoft == 9 && a.control<Button>("Другой узор")->isEnabled());
    const int seed = look().wearSeed;
    a.control<Button>("Другой узор")->click(); settle();
    CHECK(look().wearSeed != seed && look().wear == 35);
    shot("AllText-эффекты", 700);
    // Ромб: ключ реплики, а не общего вида; правка дальше идёт в него
    const auto gem = [&](const char *name) { return a.control<KeyButton>(QStringLiteral("Точка: ") + name); };
    CHECK(!gem("Угол света"));
    { Project q = p; CHECK(toggleKey(q, c.id, "opacity", time)); p = q; again(); settle(); }       // точка есть — у чисел появились ромбы
    CHECK(!a.control<QAbstractButton>("Движение по точкам"));
    CHECK(gem("Угол света") && gem("Угол света")->mark() == KeyMark::None && gem("Размер"));
    gem("Угол света")->click(); settle();
    CHECK(gem("Угол света")->mark() == KeyMark::Here && p.get<Cue>(c.id)->keys.find("light"));
    type("Угол света", 180);
    CHECK(look().light == 180 && generalStyle(p).light == 270);
    time = 2 * kFlicks; a.timeMoved(); settle();
    CHECK(gem("Угол света")->mark() == KeyMark::Elsewhere);
    gem("Выпуклость")->click(); settle();
    CHECK(p.get<Cue>(c.id)->keys.find("bevelLight") && p.get<Cue>(c.id)->keys.find("bevelDark") && gem("Выпуклость")->mark() == KeyMark::Here);
    // «Движение по точкам»: что уже движется
    {
        std::set<QString> names;
        std::size_t count = 0;
        CueStyle style;
        eachLeaf(style, [&](const CueLeaf &l) { ++count; const QString n = keyName(c, l.name); CHECK(!n.isEmpty() && n != QString::fromStdString(l.name)); names.insert(n); });
        CHECK(names.size() == count);                          // у каждой настройки имя, и все разные
        Project q = p;
        const std::size_t had = movingRows(q, c.id).size();
        for (const char *n : {"outline.width", "place"}) for (const int at : {0, 1}) toggleKey(q, c.id, n, at * kFlicks);
        const auto rows = movingRows(q, c.id);
        CHECK(rows.size() == had + 2 && pointCount(q, {c.id}) >= 2 && movingRows(q, {}).empty());
        CHECK(std::any_of(rows.begin(), rows.end(), [](const auto &r) { return r.first == "place" && r.second == "Место"; }));
    }
    // Градиент: открытие ничего не меняет, правка включает
    only("fx:stroke0");
    const Project before = p;
    a.control<Button>("Градиент обводки")->click(); settle();
    GradientPopup *g = a.gradients();
    CHECK(g && same(before, p) && !look().outline.gradient.on && g->gradient().dots.size() == 2 && g->gradient().dots[1].color == "#ff3b8a" && !g->on()->isChecked());
    if (g) {
        const auto mouse = [&](QEvent::Type k, QPoint at) { QMouseEvent e(k, QPointF(at), QPointF(g->mapToGlobal(at)), k == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, k == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(g, &e); };
        const auto grad = [&] { return look().outline.gradient; };
        const QRect z = g->strip();
        const auto on = [&](double x, int down = 5) { return QPoint(z.left() + qRound(x * z.width()), z.top() + down); };
        mouse(QEvent::MouseButtonPress, on(.5)); mouse(QEvent::MouseButtonRelease, on(.5));
        CHECK(grad().on && grad().dots.size() == 3 && std::abs(grad().dots[1].at - .5) < .01 && title == "Градиент" && g->picked() == 1 && g->on()->isChecked());
        mouse(QEvent::MouseButtonPress, g->dot(1).center()); mouse(QEvent::MouseMove, on(.3, 32)); mouse(QEvent::MouseMove, on(.25, 32));
        CHECK(std::abs(grad().dots[1].at - .5) < .01);         // пока тянут, шага нет
        mouse(QEvent::MouseButtonRelease, on(.25, 32));
        CHECK(std::abs(grad().dots[1].at - .25) < .01);
        g->place()->setValue(45);
        g->angle()->setValue(0);
        g->scale()->setValue(150);
        CHECK(std::abs(grad().dots[1].at - .45) < 1e-9 && grad().angle == 0 && grad().scale == 150);
        settle(); g->grab(); settle();
        CHECK(g->grab().save(d.filePath("WinGrad.png")));
        g->kind()->setCurrent(Gradient::Radial);
        CHECK(grad().kind == Gradient::Radial && !g->angle()->isEnabled());
        g->reversed()->click();
        CHECK(grad().reversed);
        mouse(QEvent::MouseButtonPress, g->dot(1).center()); mouse(QEvent::MouseMove, on(.45, 90)); mouse(QEvent::MouseButtonRelease, on(.45, 90));
        CHECK(grad().dots.size() == 2);
        mouse(QEvent::MouseButtonPress, g->dot(1).center()); mouse(QEvent::MouseMove, on(1, 90)); mouse(QEvent::MouseButtonRelease, on(1, 90));
        CHECK(grad().dots.size() == 2);                        // меньше двух не бывает
        for (int i = 1; i < 12; ++i) { mouse(QEvent::MouseButtonPress, on(i / 13.)); mouse(QEvent::MouseButtonRelease, on(i / 13.)); }
        CHECK(grad().dots.size() == 10);
        QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QApplication::sendEvent(g, &del);
        CHECK(grad().dots.size() == 9);
        g->on()->click();
        CHECK(!grad().on && grad().dots.size() == 9);
        g->close();
        settle();
    }
    // Вместе с картинкой: обводка, изгиб и градиент обводки — у обеих, шрифт и видимость — только у надписи; общий вид картинку не задевает
    {
        const Project kept = p;
        Track lane; lane.id = {2, 9}; lane.type = int(TrackType::Image); p.put(lane);
        Clip pic; pic.id = {5, 9}; pic.track = lane.id; pic.length = 3 * kFlicks; p.put(pic);
        const auto both = [&] { a.show(p, {c.id, pic.id}, c.id); settle(); };
        const auto of = [&] { return lookOf(*p.get<Clip>(pic.id)); };
        a.onEdit = [&](Project q, const QString &, const QString &) { p = std::move(q); both(); };
        both();
        a.setLevel(Level::Cue); settle();
        type("Обводка 1", 13);
        CHECK(of().outline.width == 13 && look().outline.width == 13);
        only("place");
        type("Непрозрачность", 40);
        only("form");
        a.control<ComboBox>("Изгиб")->setCurrent(3); settle();
        CHECK(look().opacity == 40 && look().bend == 3 && of().opacity == 100 && of().bend == 3);
        a.setLevel(Level::All); settle();
        type("Обводка 1", 21);
        CHECK(of().outline.width == 13 && generalStyle(p).outline.width == 21);
        a.onEdit = [&](Project q, const QString &x, const QString &) { p = std::move(q); title = x; again(); };
        p = kept;
        again(); settle();
    }
    // Выделены буквы: та же панель, но меняются только они; чего буквам не бывает — серое
    {
        const Project kept = p;
        CueField f(nullptr);
        f.setRich(richOf(*p.get<Cue>(c.id)));
        a.field = [&] { return &f; };
        a.typed = [&] { return c.id; };
        a.placed = [] { return true; };
        a.onEdit = [&](Project q, const QString &x, const QString &) { p = std::move(q); title = x; f.follow(richOf(*p.get<Cue>(c.id))); again(); };
        const auto mine = [&](std::size_t at) { return letterStyle(styleAt(p, *p.get<Cue>(c.id), time), richOf(*p.get<Cue>(c.id)).at(at)); };
        const double was = generalStyle(p).outline.width;
        QTextCursor part = f.textCursor();
        part.setPosition(0);
        part.setPosition(7, QTextCursor::KeepAnchor);
        f.setTextCursor(part);
        a.lettersChanged(); settle();
        CHECK(a.lettersOn() && !a.control<Segmented>("Место")->isEnabled() && !a.control<ComboBox>("Анимация")->isEnabled() && a.control<NumberField>("Размер")->isEnabled());
        type("Обводка 1", 12);
        CHECK(mine(0).outline.width == 12 && generalStyle(p).outline.width == was && std::abs(mine(14).outline.width - 12) > .5 && f.textCursor().selectedText() == "Сначала");
        a.addFx("stroke"); settle();
        CHECK(strokesWide(mine(0)) > strokesWide(mine(14)) && richOf(*p.get<Cue>(c.id)).at(14).style.empty());
        type("Размер", mine(14).size * 2);
        CHECK(richOf(*p.get<Cue>(c.id)).at(0).size == 200);
        if (auto *b = a.control<Switch>("Фон")) CHECK(!b->isEnabled());
        shot("ProCue-буквы", 700);
        part.clearSelection();
        f.setTextCursor(part);
        a.lettersChanged(); settle();
        CHECK(!a.lettersOn() && a.control<Segmented>("Место")->isEnabled());
        a.field = {}; a.typed = {}; a.placed = {};
        a.lettersChanged();
        a.onEdit = [&](Project q, const QString &x, const QString &) { p = std::move(q); title = x; again(); };
        p = kept;
        again(); settle();
    }
    {   // Чей вид — в списке стилей: «Автосубтитры», «Свой стиль»; ничего не выбрано — всё серое
        const Project kept = p;
        Cue two = *p.get<Cue>(c.id); two.id = {3, 2}; two.start = 4 * kFlicks; two.end = 5 * kFlicks; two.style = {}; two.keys = {}; p.put(two);
        { Cue one = *p.get<Cue>(c.id); one.style = {}; one.keys = {}; p.put(one); }
        again(); settle();
        const auto styles = [&] { return a.control<ComboBox>("Стиль"); };
        const auto size = [&](const Id &id) { return styleOf(p, *p.get<Cue>(id)).size; };
        CHECK(styles()->items() == QStringList({"Автосубтитры", "Свой стиль"}) && styles()->shown() == "Автосубтитры" && a.level() == Level::All);
        const auto head = [&](const char *n) { QString s; for (QWidget *x : right.page(Tab::Subs)->findChildren<QWidget *>(QString::fromLatin1(n))) if (auto *l = dynamic_cast<Label *>(x); l && l->isVisibleTo(right.page(Tab::Subs))) s = l->text(); return s; };
        CHECK(head("cueTitle") == QString::fromStdString(p.get<Cue>(c.id)->text).simplified() && head("cueOf") == "все автосубтитры");
        type("Размер", 70);
        CHECK(size(c.id) == 70 && size(two.id) == 70 && p.get<Cue>(c.id)->style.isNull());
        a.pickStyle(1); settle();
        CHECK(a.level() == Level::Cue && styles()->shown() == "Свой стиль" && !p.get<Cue>(c.id)->style.isNull() && head("cueOf") == "только эта");
        type("Размер", 33);
        CHECK(size(c.id) == 33 && size(two.id) == 70 && a.menu().last().text == "Сделать таким вид автосубтитров");
        a.menu().last().run(); settle();
        CHECK(size(two.id) == 33 && p.get<Cue>(c.id)->style.isNull() && a.level() == Level::All);
        a.pickStyle(1); settle();
        type("Размер", 44);
        a.pickStyle(0); settle();
        CHECK(p.get<Cue>(c.id)->style.isNull() && size(c.id) == 33);
        a.show(p, {c.id, two.id}, c.id); settle();
        CHECK(head("cueTitle") == "Выбрано: 2" && head("cueOf") == "все автосубтитры");
        a.show(p, {}, {}); settle();
        CHECK(head("cueTitle") == "Надпись" && head("cueOf") == "не выбрана");
        CHECK(!styles()->isEnabled() && !a.control<NumberField>("Размер")->isEnabled() && !a.control<Button>("Добавить")->isEnabled());
        shot("ProCue-не-выбрано", 431);
        p = kept;
        again(); settle();
    }
    // Запертая: разделы открываются, вид не меняется
    { Track x = *p.get<Track>(t.id); x.locked = true; p.put(x); Cue k = *p.get<Cue>(c.id); k.style = toJson(generalStyle(p)); p.put(k); }
    again(); settle();
    a.setLevel(Level::Cue); settle();
    CHECK(a.level() == Level::Cue && a.control<NumberField>("Обводка 1") && !a.control<NumberField>("Обводка 1")->isEnabled());
    shot("ProCue-заперта", 431);
}

static void picturePanel(const QDir &d) {
    using namespace core;
    struct Hide : QObject {
        bool eventFilter(QObject *o, QEvent *e) override {
            if (auto *w = e->type() == QEvent::Polish ? qobject_cast<QWidget *>(o) : nullptr; w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    qApp->installEventFilter(&hide);
    QTemporaryDir dir;
    Settings s(dir.path());
    SidePanel right(false);
    right.setAttribute(Qt::WA_DontShowOnScreen);
    right.resize(300, 431);
    right.setTab(Tab::Subs);
    right.show();
    board::clear(right.page(Tab::Subs)->layout());
    Project p;
    Track t; t.id = {2, 1}; t.type = int(TrackType::Image); p.put(t);
    Media m; m.id = {4, 1}; m.type = int(MediaType::Image); m.path = "C:/к/стрелка.png"; p.put(m);
    Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = 3 * kFlicks; c.size = .4; p.put(c);
    ProPicture a(right.page(Tab::Subs), s, nullptr);
    QString title, said;
    std::int64_t time = kFlicks;
    core::Id swapped;
    const auto again = [&] { a.showPictures(p, {c.id}); };
    const auto settle = [] { for (int i = 0; i < 4; ++i) QCoreApplication::processEvents(); };
    const auto look = [&] { return lookAt(*p.get<Clip>(c.id), time); };
    const auto placed = [&] { return placementAt(*p.get<Clip>(c.id), time); };
    a.where = [&] { return KeyPlace{time, false}; };
    a.shapeOf = [](const Id &) { return 1.; };
    a.say = [&](const QString &, const QString &x) { said = x; };
    a.onReplace = [&](const Id &id) { swapped = id; };
    a.onEdit = [&](Project q, const QString &x, const QString &) { p = std::move(q); title = x; again(); };
    const auto shot = [&](const QString &name, int high) {
        right.resize(300, high);
        settle();
        right.grab();
        settle();
        CHECK(right.grab().save(d.filePath(name + ".png")));
    };
    const char *const all[] = {"place", "form", "motion", "fx:stroke0", "fx:shadow", "fx:glow", "fx:box", "fx:bevel", "fx:volume", "fx:wear"};
    const auto only = [&](const char *k) { for (const char *x : all) a.openSection(x, !std::strcmp(x, k)); settle(); };
    const auto type = [&](const char *name, double v) { auto *f = a.control<NumberField>(name); CHECK(f && f->isEnabled()); if (f) f->setValue(v); settle(); };
    const auto flip = [&](const char *key, const char *name, const char *step) { CHECK(!a.control<Switch>(name)); a.addFx(key); settle(); CHECK(title == step && a.control<Switch>(name) && a.control<Switch>(name)->isChecked()); };
    const auto gem = [&](const char *name) { return a.control<KeyButton>(QStringLiteral("Точка: ") + name); };
    again();
    settle();
    if (auto *b = a.control<Button>("Заменить")) b->click(); else CHECK(!"заменить");
    CHECK(swapped == c.id && a.control<NumberField>("Размер") && a.control<Button>("Убрать фон"));       // «Размер и место» открыто сразу
    // Место: числа и ромбы самого клипа
    only("place");
    CHECK(a.control<NumberField>("Размер") && std::abs(a.control<NumberField>("Размер")->value() - 432) < .1);
    type("Размер", 540); type("Поворот", 15); type("По горизонтали", -260); type("По вертикали", -90); type("Непрозрачность", 80);
    CHECK(std::abs(placed().size - .5) < 1e-9 && placed().turn == 15 && placed().x == -260 && placed().y == -90 && std::abs(placed().opacity - .8) < 1e-9);
    CHECK(!gem("По горизонтали"));
    { Project q = p; CHECK(toggleKey(q, c.id, "opacity", time)); p = q; }
    again(); settle();
    gem("По горизонтали")->click(); settle();
    CHECK(gem("По горизонтали")->mark() == KeyMark::Here && gem("По вертикали")->mark() == KeyMark::Here && p.get<Clip>(c.id)->keys.find("place"));
    only("form");
    CHECK(!a.control<Button>("Перспектива") && !a.control<Button>("Изогнуть") && !a.control<Button>("Сделать ровной"));      // форма — в меню по правой кнопке
    a.control<ComboBox>("Изгиб")->setCurrent(1); settle();
    CHECK(look().bend == 1 && look().bendPower == 50 && a.control<NumberField>("Сила"));
    type("Сила", 30);
    CHECK(look().bendPower == 30);
    shot("ProPic-место", 431);
    // Всё включается и показывает свои строки
    only("fx:shadow");
    flip("stroke", "Обводка", "Оформление: обводка"); flip("stroke", "Обводка 2", "Оформление: обводка"); flip("shadow", "Тень", "Оформление: тень");
    CHECK(look().outline.on && look().second.on && look().shadow);
    shot("ProPic-обводка", 480);
    only("fx:box");
    flip("box", "Фон", "Оформление: фон"); flip("glow", "Сияние", "Оформление: сияние");
    type("Поля", 33);
    CHECK(look().box && look().glow && look().boxPad == 33);
    shot("ProPic-фон", 431);
    only("place");
    a.control<ComboBox>("Смешать с видео")->setCurrent(1); settle();
    only("fx:volume");
    flip("innerGlow", "Свечение внутри", "Свечение внутри"); flip("innerShadow", "Внутренняя тень", "Внутренняя тень"); flip("bevel", "Выпуклость", "Выпуклость"); flip("volume", "Объём", "Объём"); flip("wear", "Потёртость", "Потёртость");
    type("Потёртость", 35);
    CHECK(look().innerGlow && look().innerShadow && look().bevel && look().volume && look().blend == 1 && look().wear == 35);
    shot("ProPic-эффекты", 700);
    // Потёртость выключена и включена — число прежнее; отказ не путает глазик
    if (auto *eye = a.control<Switch>("Потёртость")) {
        eye->click(); settle();
        CHECK(look().wear == 0 && a.control<Switch>("Потёртость") && !a.control<Switch>("Потёртость")->isChecked());
        a.control<Switch>("Потёртость")->click(); settle();
        CHECK(look().wear == 35 && a.control<Switch>("Потёртость")->isChecked());
        a.refuse = [] { return true; };
        a.control<Switch>("Потёртость")->click(); settle();
        CHECK(look().wear == 35 && a.control<Switch>("Потёртость")->isChecked());
        a.refuse = nullptr;
        a.control<Switch>("Потёртость")->click(); settle();
        CHECK(look().wear == 0);
        a.control<Switch>("Потёртость")->click(); settle();
        type("Потёртость", 70);
        a.control<Switch>("Потёртость")->click(); settle();
        a.control<Switch>("Потёртость")->click(); settle();
        CHECK(look().wear == 70);
        type("Потёртость", 35);
    } else CHECK(!"потёртость");
    // Ромб оформления: ключ у клипа, правка идёт в него; курсор мимо — слово об этом
    CHECK(gem("Потёртость") && gem("Потёртость")->mark() == KeyMark::None);
    gem("Потёртость")->click(); settle();
    CHECK(gem("Потёртость")->mark() == KeyMark::Here && p.get<Clip>(c.id)->keys.find("look.wear"));
    type("Потёртость", 60);
    CHECK(look().wear == 60 && lookOf(*p.get<Clip>(c.id)).wear == 35);
    CHECK(keyName(*p.get<Clip>(c.id), "look.wear") == "Потёртость" && keyName(*p.get<Clip>(c.id), "place") == "Место");
    time = 2 * kFlicks; a.timeMoved(); settle();
    CHECK(gem("Потёртость")->mark() == KeyMark::Elsewhere);
    time = 9 * kFlicks; a.timeMoved(); settle();
    gem("Угол света")->click(); settle();
    CHECK(said == "Поставьте курсор времени на выбранную картинку.");
    time = kFlicks; a.timeMoved(); settle();
    CHECK(a.control<ComboBox>("Анимация") && a.control<ComboBox>("Анимация")->shown() == "Нет");      // строкой, без раздела; длительность — в её окошке
    { Project q = p; restyleLook(q, {c.id}, {time}, [](CueStyle &x) { x.in = int(Enter::Up); }); p = q; again(); settle(); }
    CHECK(a.control<ComboBox>("Анимация")->shown() != "Нет");
    shot("ProPic-анимация", 431);
    CHECK(a.binding() && !a.binding()->mask()->isEnabled());  // строка на виду; масок нет — серая
    {
        const Project kept = p;
        Track lead; lead.id = {1, 77}; lead.type = int(TrackType::Mask); p.put(lead);
        Mask sheet; sheet.id = {7, 77}; sheet.track = lead.id; sheet.start = 0; sheet.end = 3 * kFlicks; p.put(sheet);
        again(); settle();
        CHECK(a.binding()->mask()->isEnabled() && a.binding()->mask()->shown() == "Нет" && !a.binding()->full());
        p = kept;
        again(); settle();
    }
    // Две картинки: разные числа — пусто, правка — у обеих
    { Clip k = *p.get<Clip>(c.id); k.id = {3, 2}; k.size = .2; k.keys = {}; p.put(k); }
    only("place");
    a.showPictures(p, {c.id, {3, 2}}); settle();
    a.onEdit = [&](Project q, const QString &, const QString &) { p = std::move(q); a.showPictures(p, {c.id, {3, 2}}); };
    type("Поворот", 40);
    CHECK(placementAt(*p.get<Clip>(Id{3, 2}), time).turn == 40 && placed().turn == 40 && !a.control<Button>("Заменить"));
    // Запертая: разделы открываются, вид не меняется
    { Track x = t; x.locked = true; p.put(x); }
    again(); settle();
    CHECK(!a.control<NumberField>("Размер")->isEnabled() && !a.control<Button>("Заменить")->isEnabled());
    qApp->removeEventFilter(&hide);
}

static void decorPanel(const QDir &d) {
    using namespace core;
    struct Hide : QObject {
        bool eventFilter(QObject *o, QEvent *e) override {
            if (auto *w = e->type() == QEvent::Polish ? qobject_cast<QWidget *>(o) : nullptr; w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    qApp->installEventFilter(&hide);
    QTemporaryDir dir;
    Settings s(dir.path());
    SidePanel left(true), right(false);
    for (SidePanel *x : {&left, &right}) { x->setAttribute(Qt::WA_DontShowOnScreen); x->resize(300, 431); x->setTab(Tab::Decor); x->show(); }
    // Стрелка с макета и картинка обложки
    QImage arrow(480, 300, QImage::Format_ARGB32_Premultiplied), film(1280, 720, QImage::Format_RGB32);
    arrow.fill(Qt::transparent);
    { QPainter q(&arrow); q.setBrush(QColor("#ffd54a")); q.setPen(QPen(Qt::white, 16)); q.drawPolygon(QPolygonF{{20, 90}, {260, 90}, {260, 20}, {460, 150}, {260, 280}, {260, 210}, {20, 210}}); }
    film.fill(QColor("#2c3a43"));
    { QPainter q(&film); q.fillRect(130, 80, 300, 340, QColor("#e2b778")); q.setBrush(QColor("#dba582")); q.drawEllipse(540, 220, 200, 260); }
    const QString png = dir.filePath("стрелка.png"), cov = dir.filePath("обложка.png");
    CHECK(arrow.save(png) && film.save(cov));
    // Чтение картинок: вписана, пропавшей нет
    CHECK(SmallPictures::read(fs::path(png.toStdWString()), 48).size() == QSize(48, 30));
    CHECK(SmallPictures::read(fs::path(dir.filePath("нет.png").toStdWString()), 48).isNull());

    Project p;
    const auto media = [&](Id id, const QString &file) { Media m; m.id = id; m.type = int(MediaType::Image); m.path = toUtf8(fs::path(file.toStdWString())); return m; };
    DecorTab a(left, right, s, nullptr);
    ProTab clips(right, s, nullptr);                           // видео и картинки — своя страница той же вкладки
    ProPicture pic(clips.page(), s, nullptr);
    clips.pictures = &pic;
    Picked picked;
    Id taken;
    QString title;
    std::int64_t at = 32 * kFlicks;
    int pencils = 0, menus = 0, pictures = 0;
    const auto again = [&] { a.show(p, picked, taken, at); if (a.what() == DecorTab::What::Clips) clips.show(p, picked, at); };
    const auto settle = [] { for (int i = 0; i < 4; ++i) QCoreApplication::processEvents(); };
    const auto press = [&](int i) { QTest::mouseClick(a.list(), Qt::LeftButton, {}, a.list()->rowRect(i).center()); };
    const auto shot = [&](SidePanel &w, const QString &name) { settle(); w.grab(); settle(); CHECK(w.grab().save(d.filePath(name + ".png"))); };
    a.onEdit = [&](Project q, const QString &x, const QString &) { p = std::move(q); title = x; again(); };
    pic.onEdit = a.onEdit;
    pic.shapeOf = [](const Id &) { return 1.6; };
    pic.where = [&] { return KeyPlace{at, false}; };
    a.onPick = [&](const Id &id) { picked = id ? Picked{id} : Picked{}; taken = id; again(); };
    a.onPencil = [&] { ++pencils; };
    a.onPicture = [&] { ++pictures; };
    a.onMenu = [&](const Id &, const QPoint &) { ++menus; };
    a.onMarkTurn = [&](bool on) { turnMark(p, on); again(); };
    a.onCoverTurn = [&](bool on) { Cover c = coverOf(p); c.on = on; setCover(p, c); again(); };
    a.mark()->onMark = [&](WaterMark m, const QString &x, const QString &) { setMark(p, m); title = x; again(); };
    WaterMark lately;
    a.mark()->onMarkLive = [&](const WaterMark &m) { lately = m; };
    // Пусто
    again();
    shot(left, "TabDecorEmpty-слева");
    shot(right, "TabDecorEmpty-справа");
    CHECK(a.rows().empty() && a.what() == DecorTab::What::None && !a.markRow()->toggle()->isChecked() && a.markRow()->state() == "выключена" && a.coverRow()->state() == "выключена");
    a.pictureButton()->click();
    a.drawButton()->click();
    CHECK(pencils == 1 && pictures == 1);

    // Картинка и два рисунка: по времени начала
    Track t; t.id = {2, 1}; t.type = int(TrackType::Image); t.order = -2; p.put(t);
    Track w; w.id = {2, 2}; w.type = int(TrackType::Drawing); w.order = -1; p.put(w);
    p.put(media({4, 1}, png));
    Clip c; c.id = {3, 1}; c.track = t.id; c.media = {4, 1}; c.start = 30 * kFlicks; c.length = 13 * kFlicks; p.put(c);
    PenStyle pen; pen.color = "#e5484d"; pen.width = 12;
    const auto drawing = [&](Id id, const char *name, double from, double to, Strokes st) { Drawing x; x.id = id; x.track = w.id; x.name = name; x.start = std::int64_t(from * double(kFlicks)); x.end = std::int64_t(to * double(kFlicks)); x.strokes = std::make_shared<const Strokes>(std::move(st)); p.put(x); };
    drawing({5, 2}, "Рисунок 2", 30.4, 37.4, figure(core::Pen::Oval, {.6, .1, 1}, {.8, .4, 1}, false, pen, Canvas(p)));
    Stroke wave = strokeOf({"#ffd54a", 14, false}, {.2, .6, 1});
    for (int i = 1; i <= 40; ++i) addDot(wave, {.2 + .01 * i, .6 - .15 * std::sin(i / 40. * 6.283), 1});
    drawing({5, 1}, "Рисунок 1", 47, 54, {wave});
    WaterMark m = markOf(p); m.on = true; m.text = "@laserbik"; setMark(p, m);
    again();
    QStringList names;
    for (const auto &r : a.rows()) names << r.name;
    CHECK(names == QStringList({"стрелка.png", "Рисунок 2", "Рисунок 1"}));
    CHECK(a.markRow()->toggle()->isChecked() && a.markRow()->state() == "@laserbik");
    // Сдвинули, убрали, вернули: порядок и время верные; правили другое — список не пересобирается
    {
        const Project was = p;
        const auto titles = [&] { QStringList l; for (const auto &r : a.rows()) l << r.name + " " + r.time; return l; };
        const QStringList first = titles();
        { Clip x = c; x.start = 100 * kFlicks; p.put(x); }
        again();
        CHECK(a.rows().size() == 3 && a.rows()[2].id == c.id && titles()[2] == "стрелка.png 01:40" && titles()[0] == first[1]);
        p.erase<Drawing>({5, 2});
        again();
        CHECK(a.rows().size() == 2 && a.rows()[0].name == "Рисунок 1" && a.list()->height() == 43 + 38);
        p = was;
        again();
        CHECK(titles() == first);
        { Cue x; x.id = {9, 1}; x.end = kFlicks; p.put(x); }
        again();
        CHECK(titles() == first);
        p = was;
        again();
    }
    { WaterMark x = markOf(p); x.text = "@las"; a.fillMark(x); CHECK(a.markRow()->state() == "@las"); x.text.clear(); a.fillMark(x); CHECK(a.markRow()->state() == "нет текста"); again(); CHECK(a.markRow()->state() == "@laserbik"); }
    a.pictures().get(*p.get<Media>({4, 1}), 48);
    for (int i = 0; i < 200 && a.pictures().get(*p.get<Media>({4, 1}), 48).isNull(); ++i) { QThread::msleep(5); QCoreApplication::processEvents(); }

    // Картинка: размер в единицах, поворот, видимость
    press(0);
    CHECK(a.what() == DecorTab::What::Clips && a.clips() == std::vector<Id>{c.id} && a.picked().contains(c.id));
    shot(left, "TabDecor-слева");
    shot(right, "TabDecor-справа");
    const auto number = [&](const char *name) { return a.control<NumberField>(name); };
    CHECK(number("Размер") && number("Размер")->value() == 1080);
    number("Размер")->setValue(420);
    CHECK(title == "Размер картинки" && std::abs(placementAt(*p.get<Clip>(c.id), at).size - 420. / 1080) < 1e-6);
    number("Поворот")->setValue(-15);
    CHECK(title == "Поворот картинки" && placementAt(*p.get<Clip>(c.id), at).turn == -15);
    number("Непрозрачность")->setValue(40);
    CHECK(title == "Непрозрачность картинки" && std::abs(placementAt(*p.get<Clip>(c.id), at).opacity - .4) < 1e-9);

    // Знак и обложка закрывают панель картинки, картинка — их
    CHECK(clips.page()->isVisibleTo(&right));
    a.choose(DecorTab::What::Mark); settle();
    CHECK(!clips.page()->isVisibleTo(&right));
    press(0); settle();
    CHECK(clips.page()->isVisibleTo(&right) && clips.onPictures() && clips.images() == std::vector<Id>{c.id});

    // Рисунок
    press(1);
    CHECK(a.what() == DecorTab::What::Drawing);
    shot(left, "TabDecorDraw-слева");
    shot(right, "TabDecorDraw-справа");
    CHECK(!number("Длина") && !a.control<LengthField>("Начало"));        // это — на таймлайне
    a.setPencil(true);
    CHECK(a.what() == DecorTab::What::Drawing);
    a.setPencil(false);

    // Водяной знак
    a.markRow()->click();
    CHECK(a.what() == DecorTab::What::Mark && picked.empty() && a.markRow()->picked());
    shot(left, "TabDecorMark-слева");
    shot(right, "TabDecorMark-справа");
    MarkTab &k = *a.mark();
    k.text()->setText("");
    QTest::keyClicks(k.text(), "abc");
    CHECK(lately.text == "abc" && markOf(p).text == "@laserbik");
    emit k.text()->editingFinished();
    CHECK(markOf(p).text == "abc" && title == "Вотермарка: текст");
    k.control<NumberField>("Размер")->setValue(48);
    CHECK(markOf(p).style.size == 48 && title == "Вотермарка: размер");
    k.control<NumberField>("Непрозрачность")->setValue(70);
    CHECK(markOf(p).style.opacity == 70 && title == "Вотермарка: непрозрачность");
    k.control<ComboBox>("Где")->setCurrent(1); settle();
    CHECK(markOf(p).corners && title == "Вотермарка: где" && k.control<NumberField>("Каждые"));
    if (auto *n = k.control<NumberField>("Каждые")) n->setValue(25);
    CHECK(markOf(p).seconds == 25);
    k.setFont("Verdana");
    CHECK(markOf(p).style.face == "Verdana" && title == "Вотермарка: шрифт");
    for (const char *x : {"outline", "shadow", "back", "turn"}) k.openSection(x, true);
    settle();
    k.control<NumberField>("Толщина")->setValue(6);
    CHECK(markOf(p).style.outline.on && markOf(p).style.outline.width == 6);
    k.control<Switch>("Фон")->click(); settle();
    CHECK(markOf(p).style.box && k.control<NumberField>("Скругление"));
    k.control<Switch>("Сияние")->click(); settle();
    CHECK(markOf(p).style.glow);
    k.control<NumberField>("Поворот")->setValue(12);
    CHECK(markOf(p).style.turn == 12 && !p.get<Cue>(kMark));
    right.resize(300, 1000);
    shot(right, "TabDecorMark-всё");
    right.resize(300, 431);
    a.markRow()->toggle()->click();
    CHECK(!markOf(p).on && a.markRow()->state() == "выключена" && a.what() == DecorTab::What::Mark);

    // Обложка
    a.coverRow()->toggle()->click();
    CHECK(coverOf(p).on && a.what() == DecorTab::What::Cover && a.coverRow()->state() == "Картинка не выбрана");
    putCover(p, media({4, 9}, cov), false); again();
    for (int i = 0; i < 200 && a.pictures().get(*p.get<Media>(coverOf(p).media), 276).isNull(); ++i) { QThread::msleep(5); QCoreApplication::processEvents(); }
    settle(); QThread::msleep(100); settle();
    CHECK(a.coverRow()->state() == "кадр из ролика");
    shot(left, "TabDecorCover-слева");
    shot(right, "TabDecorCover-справа");
    putCover(p, media({4, 10}, dir.filePath("нет.png")), true); again();
    for (int i = 0; i < 200 && a.coverRow()->state() != "Файл картинки не найден"; ++i) { right.grab(); left.grab(); QThread::msleep(5); QCoreApplication::processEvents(); again(); }
    CHECK(a.coverRow()->state() == "Файл картинки не найден");
    // Щелчок по картинке уводит от обложки; внутри составного знака и обложки нет
    press(0);
    CHECK(a.what() == DecorTab::What::Clips);

    // Окно «Обложка через ChatGPT»
    CHECK(CoverWindow::prompt("Нарисуй", 1920, 1080).endsWith("- Соотношение сторон как у кадра: 16:9 (1920×1080)."));
    CHECK(CoverWindow::prompt("Нарисуй", 1366, 768).endsWith("1366×768 (1366×768)."));
    QWidget owner;
    owner.resize(1366, 768);
    owner.setAttribute(Qt::WA_DontShowOnScreen);
    owner.show();
    auto *g = new CoverWindow(&owner, film, "промт");
    int put = 0, site = 0;
    QString text;
    QImage clip, got;
    g->putImage = [&](const QImage &) { ++put; return true; };
    g->putText = [&](const QString &x) { text = x; };
    g->takeImage = [&] { return clip; };
    g->onSite = [&] { ++site; };
    bool good = false;
    g->onPaste = [&](const QImage &i, std::function<void(bool)> done) { got = i; done(good); };
    g->ask();
    settle();
    CHECK(put == 1 && g->status() == "Кадр в буфере обмена — вставьте его в чат ChatGPT.");
    g->grab(); settle();
    CHECK(g->grab(g->body()).save(d.filePath("WinCoverGPT.png")));
    g->button(0)->click(); g->button(1)->click();
    CHECK(put == 2 && site == 1 && text == "промт" && g->status().startsWith("Промт в буфере"));
    g->button(2)->click();
    CHECK(g->status().startsWith("В буфере нет картинки") && got.isNull());
    g->grab(); settle();
    CHECK(g->grab(g->body()).save(d.filePath("WinCoverGPT-пусто.png")));
    clip = film;
    g->button(2)->click();
    CHECK(g->status().startsWith("Не получилось сохранить") && g->isVisible());
    good = true;
    g->button(2)->click();
    CHECK(!got.isNull() && !g->isVisible());
    delete g;

    // Панель инструментов: «Точка» и «Авто» словами, в узкой — значками; ничего не налезает
    {
        Commands cmds;
        for (const char *id : {"cursor", "cut.tool", "magnet", "key.add", "autokey", "pencil", "marker", "frame.prev", "frame.next", "full", "play"}) cmds.add(id, id, {}, [] {});
        QWidget top;
        top.setAttribute(Qt::WA_DontShowOnScreen);
        ToolStrip tools(cmds, &top);
        QList<Button *> tabs;
        const std::pair<const char *, const char *> titles[] = {{"Субтитры", "sub"}, {"Чистка кадра", "mask"}, {"Видео и картинки", "frm"}, {"Звук", "sound"}};
        int x = 300;
        for (const auto &[name, icon] : titles) {
            auto *b = new Button(Button::Tab, QString::fromUtf8(name), icon, &top);
            b->setChecked(tabs.isEmpty());
            b->setCorners(tabs.isEmpty(), tabs.size() == 3);
            b->setGeometry(x, 0, b->sizeHint().width(), 40);
            x += b->width();
            tabs << b;
        }
        TabPlate plate(tabs, &top);
        plate.setGeometry(300, 0, x - 300, 40);
        for (const int wide : {1366, 1120, 1000, 900, 870, 800, 690, 600, 530}) {
            top.resize(wide, 90);
            tools.setGeometry(0, 42, wide, 48);
            top.show();
            settle(); top.grab(); settle();
            CHECK(top.grab().save(d.filePath(QStringLiteral("Полоса-%1.png").arg(wide))));
            int words = 0;
            const auto all = tools.findChildren<QWidget *>(Qt::FindDirectChildrenOnly);
            for (QWidget *one : all) {
                if (auto *b = dynamic_cast<Button *>(one)) words += b->text() == "Точка" || b->text() == "Авто";
                for (QWidget *b : all) if (dynamic_cast<Button *>(one) && dynamic_cast<Button *>(b) && one != b && one->isVisibleTo(&tools) && b->isVisibleTo(&tools)) CHECK(!one->geometry().intersects(b->geometry()));
            }
            CHECK(words == (wide >= 1120 ? 2 : 0));
            // Длина ролика справа от пуска ни на что не налезает
            for (QWidget *one : all) if (dynamic_cast<Label *>(one) && one->isVisibleTo(&tools) && one->x() > wide / 3) {
                const QRect said(one->x(), one->y(), 66, one->height());
                for (QWidget *b : all) if ((dynamic_cast<Slider *>(b) || dynamic_cast<ComboBox *>(b)) && b->isVisibleTo(&tools)) CHECK(!said.intersects(b->geometry()));
            }
            // Списки и ползунки не закрывают ни пуск, ни соседей
            for (QWidget *one : all) for (QWidget *b : all) if (one != b && (dynamic_cast<ComboBox *>(one) || dynamic_cast<Slider *>(one)) && !dynamic_cast<Label *>(b) && one->isVisibleTo(&tools) && b->isVisibleTo(&tools)) CHECK(!one->geometry().intersects(b->geometry()));
        }
    }

    // Полоска карандаша
    QWidget strip;
    strip.setAttribute(Qt::WA_DontShowOnScreen);
    strip.resize(PenBar::kWidth, 40);
    PenBar bar(s, &strip);
    bar.resize(PenBar::kWidth, 40);
    strip.show();
    int changes = 0;
    bool erasable = false;
    bar.onChange = [&] { ++changes; };
    bar.canErase = [&] { return erasable; };
    settle(); strip.grab(); settle();
    CHECK(strip.grab().save(d.filePath("PenBar.png")));
    CHECK(bar.pen() == core::Pen::Free && bar.style().width == 10 && !bar.fillBox()->isEnabled());
    bar.shape(core::Pen::Rect)->click();
    CHECK(bar.pen() == core::Pen::Rect && bar.fillBox()->isEnabled() && changes == 1);
    bar.fillBox()->click();
    bar.width_()->setValue(120);
    CHECK(bar.style().fill && bar.style().width == 120 && bar.slider()->value() == 60);
    bar.slider()->setValue(25);
    CHECK(bar.style().width == 25 && bar.width_()->value() == 25);
    bar.eraserButton()->click();
    CHECK(!bar.eraser());
    erasable = true;
    bar.eraserButton()->click();
    CHECK(bar.eraser() && !bar.fillBox()->isEnabled());
    bar.shape(core::Pen::Rect)->click();
    CHECK(!bar.eraser() && bar.pen() == core::Pen::Rect);
    const PenBar next(s, &strip);                  // настройки пера помнятся
    CHECK(next.pen() == core::Pen::Rect && next.style().fill && next.style().width == 25);
    qApp->removeEventFilter(&hide);
}

// Движение: действие сразу, число доезжает само; без разрешения или с выключенной настройкой всё на месте мгновенно
static void moving(const QDir &d) {
    QWidget box;
    box.setAttribute(Qt::WA_DontShowOnScreen);
    box.resize(300, 200);
    box.show();
    const auto wait = [](int ms) { QElapsedTimer t; t.start(); while (t.elapsed() < ms) { QCoreApplication::processEvents(QEventLoop::AllEvents, 5); } };
    motion::Glide g;
    CHECK(g.follow(&box, 1, 100) == 1 && g.follow(&box, 0, 100) == 0);
    int steps = 0;
    double last = -1;
    motion::run(&box, 100, [&](double k) { ++steps; last = k; });
    CHECK(steps == 1 && last == 1);
    motion::allow(true);
    motion::set(false);
    CHECK(!motion::on() && g.follow(&box, 1, 100) == 1);
    motion::set(true);
    CHECK(motion::on() && g.follow(&box, 0, 100) > .8);
    wait(140);
    CHECK(g.now() == 0 && !g.moving());
    steps = 0;
    motion::run(&box, 100, [&](double k) { ++steps; CHECK(k >= last || steps == 1); last = k; });
    wait(150);
    CHECK(steps > 3 && last == 1);
    { auto *gone = new QObject; bool ran = false; motion::run(gone, 60, [&](double) { ran = true; }); delete gone; wait(100); CHECK(!ran); }      // хозяина удалили на ходу
    CHECK(motion::mix(QColor(0, 0, 0), QColor(100, 200, 50), .5) == QColor(50, 100, 25) && motion::mix(Qt::transparent, QColor(80, 80, 80), .5) == QColor(80, 80, 80, 128));
    // Выключатель: включён сразу, кружок едет следом; новый на его месте продолжает движение
    auto *one = new Switch(QStringLiteral("Свет"), &box);
    one->setCheckable(true);
    one->resize(26, 16);
    one->show();
    const auto look = [](QWidget *w) { return w->grab().toImage(); };
    const QImage off = look(one);
    one->click();
    CHECK(one->isChecked());
    auto *two = new Switch(QStringLiteral("Свет"), &box);
    two->setCheckable(true);
    two->setChecked(true);
    two->resize(26, 16);
    two->show();
    const QImage first = look(two);
    wait(200);
    const QImage done = look(two);
    CHECK(first != done && look(two) == done);
    delete one;
    delete two;
    // Раздел раскрывается: настоящие строки уже на местах, сверху лист, потом его нет
    QTemporaryDir dir;
    Settings s(dir.path());
    SidePanel left(true), right(false);
    for (SidePanel *x : {&left, &right}) { x->setAttribute(Qt::WA_DontShowOnScreen); x->resize(300, 431); x->setTab(Tab::Sound); x->show(); }
    core::Project p;
    core::Track t; t.id = {2, 1}; t.type = int(core::TrackType::Audio); t.name = "Голос"; t.duck.under = {2, 2}; p.put(t);
    { core::Track v = t; v.id = {2, 2}; v.name = "Речь"; v.duck = {}; p.put(v); }
    SoundTab a(left, right, s, nullptr);
    a.show(p, {core::SoundPick::Track, {}, t.id});
    wait(50);
    const auto sheets = [&] { return int(right.findChildren<QWidget *>(QStringLiteral("motionSheet")).size()); };
    CHECK(sheets() == 0);
    QElapsedTimer took;
    took.start();
    const QImage calm = right.grab().toImage(); CHECK(calm.save(d.filePath("Движение-до.png")));
    a.openSection("duck", true);
    const double ms = double(took.nsecsElapsed()) / 1e6;
    const int during = sheets();
    CHECK(during == 1);
    wait(60);
    const QImage half = right.grab().toImage();
    CHECK(half.save(d.filePath("Движение-раздел.png")));
    CHECK(half != calm && half.copy(0, 0, 180, 80) == calm.copy(0, 0, 180, 80));      // то, что выше раздела, не шевелится и не гаснет
    wait(260);
    CHECK(sheets() == 0);
    a.openSection("duck", false);
    wait(260);
    CHECK(sheets() == 0);
    took.restart();
    motion::arrive(&right);
    const double tab = double(took.nsecsElapsed()) / 1e6;
    CHECK(right.findChildren<QWidget *>(QStringLiteral("motionSheet")).size() == 1);
    wait(260);
    CHECK(sheets() == 0);
    std::printf("Движение: раздел %.1f мс, лист %d, вкладка %.1f мс\n", ms, during, tab);
    motion::allow(false);
}

// Подчёркивание, меню слова и окно «Проверка текста»; LanguageTool — подделка
struct FakeSpell : SpellNet {
    struct Known { std::string was, to, type, category, message; };
    std::vector<Known> all;
    std::atomic<int> calls = 0, busy = 0;
    std::atomic<bool> off = false;
    FakeSpell() { pauseMs = busyMs = 20; }
    Reply post(const std::string &form, std::stop_token) override {
        ++calls;
        if (off) return {};
        if (busy > 0) { --busy; return {429, {}}; }
        const QString text = QString::fromUtf8(QByteArray::fromPercentEncoding(QByteArray::fromStdString(form.substr(form.find("&text=") + 6))));
        QJsonArray m;
        for (const Known &k : all) {
            const QString w = QString::fromStdString(k.was);
            for (qsizetype i = 0; (i = text.indexOf(w, i)) >= 0; i += w.size()) {
                QJsonArray to;
                for (const QString &o : QString::fromStdString(k.to).split(u'|')) to << QJsonObject{{"value", o}};
                m << QJsonObject{{"message", QString::fromStdString(k.message)}, {"offset", int(i)}, {"length", int(w.size())}, {"replacements", to}, {"rule", QJsonObject{{"issueType", QString::fromStdString(k.type)}, {"category", QJsonObject{{"id", QString::fromStdString(k.category)}, {"name", "Своя"}}}}}};
            }
        }
        return {200, QJsonDocument(QJsonObject{{"matches", m}}).toJson(QJsonDocument::Compact).toStdString()};
    }
};

// Окно переходов: шестнадцать видов, сторона есть не у всех, выбор не закрывает, «Убрать» закрывает
static void joinWindow(const QDir &d) {
    using core::JoinType, core::JoinSide, core::kJoins;
    QWidget host;
    auto *w = new JoinWindow(&host, int(JoinType::Wipe), int(JoinSide::Left), .5, 2);
    int picked = -1, side = -1, dropped = 0;
    w->onPick = [&](JoinType t, std::optional<JoinSide> s, double) { picked = int(t); side = s ? int(*s) : -1; };
    w->onDrop = [&] { ++dropped; };
    w->show();
    QCoreApplication::processEvents();
    CHECK(w->grab(w->body()).save(d.filePath("Joins.png")));
    w->choose(JoinWindow::kSides + int(JoinSide::Up));
    CHECK(picked == int(JoinType::Wipe) && side == int(JoinSide::Up));
    w->choose(int(JoinType::Mosaic));
    CHECK(picked == int(JoinType::Mosaic) && side == -1 && w->isVisible());
    w->choose(JoinWindow::kSides);                              // у мозаики стороны нет
    CHECK(picked == int(JoinType::Mosaic) && side == -1);
    w->show(-1, 0, .5, 2);
    CHECK(!w->playButton()->isEnabled() && !w->length()->isEnabled());       // перехода нет — проигрывать нечего
    w->show(int(JoinType::Clock), 0, 1.2, 2);
    CHECK(w->playButton()->isEnabled() && std::abs(w->length()->value() - 1.2) < 1e-9);
    w->choose(JoinWindow::kDrop);
    CHECK(dropped == 1);
    QStringList names;
    for (int i = 0; i < kJoins; ++i) names << joinName(JoinType(i));
    CHECK(names.removeDuplicates() == 0);
    QCoreApplication::processEvents();
}

static void spelling(const QDir &d) {
    using namespace core;
    struct Hide : QObject {
        bool eventFilter(QObject *o, QEvent *e) override {
            if (auto *w = e->type() == QEvent::Polish ? qobject_cast<QWidget *>(o) : nullptr; w && w->isWindow()) w->setAttribute(Qt::WA_DontShowOnScreen);
            return false;
        }
    } hide;
    qApp->installEventFilter(&hide);
    const auto until = [](const std::function<bool()> &ok, int ms = 15000) { QElapsedTimer t; t.start(); while (!ok() && t.elapsed() < ms) QTest::qWait(5); return ok(); };
    const auto settle = [] { for (int i = 0; i < 4; ++i) QCoreApplication::processEvents(); };
    QTemporaryDir dir;
    Settings s(dir.path());
    const QString words = QCoreApplication::applicationDirPath() + "/dictionaries";
    Project p;
    Track t; t.id = {2, 1}; t.type = int(TrackType::Subs); p.put(t);
    Track shut = t; shut.id = {2, 2}; shut.order = 1; shut.locked = true; p.put(shut);
    const char *texts[] = {"Всем привет", "Сегодня говорим о звуке", "Это просто", "Сначала проверим", "Потом послушаем", "Микрофон стаял слишком далеко", "Вот так", "Хорошо", "Дальше", "Слушаем", "Ещё раз", "Готово", "Это зопись", "А теперь новая часть"};
    for (int i = 0; i < 14; ++i) { Cue c; c.id = {3, std::uint64_t(i + 1)}; c.track = i == 12 ? shut.id : t.id; c.start = i * kFlicks; c.end = c.start + kFlicks / 2; c.text = texts[i]; p.put(c); }

    // Без связи: словарь, а «стаял» он знает не как ошибку — слова «стаял» и «новая» верные
    TextCheck check(s, words, nullptr);
    CueList list;
    list.setAttribute(Qt::WA_DontShowOnScreen);
    list.resize(300, 420);
    list.setSpelling(&check);
    list.setVisible(true);
    list.show(p, {false, true, false}, true);
    check.quiet().setInterval(30);
    int signals_ = 0;
    QObject::connect(&check, &TextCheck::changed, &list, [&] { ++signals_; list.viewport()->update(); });
    check.setLines(list.lines());
    CHECK(check.count() == 0 && check.unchecked(false).size() == 14);
    CHECK(until([&] { return check.count() == 1; }) && !check.allOnline());

    // Появилась связь: сервер сначала просит подождать
    auto net = std::make_shared<FakeSpell>();
    net->all = {{"стаял", "стоял|ставил|таял", "misspelling", "TYPOS", "Возможно, опечатка. Подходит ли сюда это слово?"}, {"зопись", "запись", "misspelling", "TYPOS", "Возможно, найдена орфографическая ошибка."}, {"теперь новая", "теперь, новая", "uncategorized", "PUNCTUATION", "Пропущена запятая."}};
    net->busy = 2;
    TextCheck live(s, words, nullptr);
    live.goOnline(net);
    live.quiet().setInterval(30);
    list.setSpelling(&live);
    live.setLines(list.lines());
    CHECK(until([&] { return live.count() == 3; }) && live.allOnline() && net->calls == 3);
    const Id six{3, 6}, thirteen{3, 13}, last{3, 14};
    CHECK(live.slips(six, texts[5]).size() == 1 && live.slips(last, texts[13]).at(0).kind == Flaw::Comma);
    settle();
    CHECK(list.grab().save(d.filePath("Spell-list.png")));

    // Поле правки: черта и меню
    list.edit(six);
    settle();
    CueField *f = list.editor()->field();
    CHECK(until([&] { return f->slips().size() == 1; }) && f->extraSelections().size() == 1 && f->extraSelections()[0].cursor.selectedText() == "стаял");
    const int at = int(f->toPlainText().indexOf("стаял"));
    CHECK(f->mending(2).isEmpty() && f->mending(at + 5).size() == 6 && f->mending(at).size() == 6);
    CHECK(list.grab().save(d.filePath("Spell-field.png")));
    QTextCursor c(f->document());
    c.setPosition(at); c.setPosition(at + 5, QTextCursor::KeepAnchor);
    f->setTextCursor(c);
    f->toggle(CueField::Bold);
    const QList<MenuItem> m = f->mending(at + 1);
    CHECK(m.size() == 6 && !m[0].enabled && m[1].text == "→ стоял" && m[4].text == tx("spell.remember.menu") && m[5].line);
    m[1].run();
    RichText r = f->rich();
    CHECK(r.text == "Микрофон стоял слишком далеко" && r.words.size() == 1 && r.text.substr(r.words[0].from, r.words[0].to - r.words[0].from) == "стоял" && r.words[0].look.bold);
    CHECK(until([&] { return f->extraSelections().isEmpty(); }));
    // Оформление сменили в панели или отменой: черта остаётся под своим словом
    f->selectAll();
    f->insertPlainText("Это зопись тут");
    CHECK(until([&] { return f->extraSelections().size() == 1; }, 4000));
    {
        RichText other = f->rich();
        other.words = {{0, other.text.size(), {}}};
        other.words[0].look.italic = true;
        f->follow(other);
        const auto right = [&] { return f->extraSelections().size() == 1 && f->extraSelections()[0].cursor.selectedText() == "зопись"; };
        CHECK(until(right, 4000));
        QTest::qWait(TextCheck::kQuiet + 200);
        CHECK(right());
    }
    // Ошибка в конце, и конец стирают: прежнее место уже за краем текста
    {
        static std::atomic<int> beyond;
        beyond = 0;
        static QtMessageHandler before;
        before = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext &c, const QString &s) { if (s.contains("out of range")) ++beyond; else if (before) before(t, c, s); });
        for (int n = 0; n < 3; ++n) {
            f->selectAll();
            f->insertPlainText("Это тут зопись");
            until([&] { return f->extraSelections().size() == 1; }, 4000);
            QTextCursor end(f->document());
            end.movePosition(QTextCursor::End);
            f->setTextCursor(end);
            if (n == 0) for (int i = 0; i < 6; ++i) QTest::keyClick(f, Qt::Key_Backspace);
            else if (n == 1) { f->selectAll(); QTest::keyClick(f, Qt::Key_Delete); }
            else { RichText none; f->follow(none); QTest::qWait(TextCheck::kQuiet + 200); }
            settle();
        }
        qInstallMessageHandler(before);
        CHECK(beyond == 0);
        if (beyond) std::printf("[НЕТ]   мест за краем: %d\n", beyond.load());
    }
    // Недописанное слово не подчёркивается, пока курсор за ним; потом — да
    f->selectAll();
    f->insertPlainText("Это зопись");
    CHECK(until([&] { return f->slips().size() == 1; }) && f->extraSelections().isEmpty());
    CHECK(until([&] { return f->extraSelections().size() == 1; }, 4000));
    QString kept;
    f->onRemember = [&](const QString &w) { kept = w; };
    { const auto items = f->mending(6); CHECK(items.size() > 2); if (items.size() > 2) items[items.size() - 2].run(); }
    CHECK(kept == "зопись");
    list.finish(false);

    // Окно
    QWidget owner;
    owner.resize(1366, 768);
    owner.show();
    auto *w = new SpellWindow(&owner, live);
    Id went;
    int fixes = 0, again = 0;
    w->number = [&] { return list.numbers(); };
    w->locked = [&](const Id &id) { return p.get<Cue>(id)->track == shut.id; };
    w->onPick = [&](const Id &id) { went = id; };
    w->onAgain = [&] { ++again; };
    w->onRemember = [&](const QString &x) { live.remember(x); };
    w->onFix = [&](const SpellRow &x, const std::string &with) {
        Cue k = *p.get<Cue>(x.cue);
        if (k.text != x.text) return false;
        RichText rich{k.text, {}};
        if (!mend(rich, x.slip.from, x.slip.to, x.text.substr(x.slip.from, x.slip.to - x.slip.from), with)) return false;
        k.text = rich.text;
        p.put(k);
        ++fixes;
        list.show(p, {false, true, false}, false);
        live.setLines(list.lines());
        return true;
    };
    w->open();
    settle();
    CHECK(w->rows().size() == 3 && w->current() == 0 && went == six && w->phrase() == texts[5] && w->left() == "Осталось: 3");
    CHECK(w->list()->lineAt(0) == "6 | стаял | Орфография" && w->list()->lineAt(1) == "13 | зопись | Орфография" && w->list()->lineAt(2) == "14 | теперь новая | Запятая");
    CHECK(w->options().size() == 3 && w->options()[0]->text() == "стоял" && w->rememberButton()->isVisible());
    CHECK(w->body().width() == 520 && w->list()->height() == 112);
    const auto snap = [&](const char *name) { settle(); w->grab(); settle(); CHECK(w->grab(w->body()).save(d.filePath(name))); };
    snap("WinSpell.png");
    // Запертая — без замен; у запятой запоминать нечего
    w->list()->onPick(1);
    CHECK(went == thirteen && w->options().isEmpty());
    w->list()->onPick(2);
    CHECK(went == last && !w->rememberButton()->isVisible() && w->options().size() == 1);
    snap("WinSpell-comma.png");
    const int skipY = w->skipButton()->y();
    w->options()[0]->click();
    settle();
    CHECK(fixes == 1 && p.get<Cue>(last)->text == "А теперь, новая часть" && w->rows().size() == 2 && w->current() == 1 && went == thirteen);
    CHECK(w->skipButton()->y() == skipY);                  // кнопки не прыгают
    // Слово запомнили — ушло отовсюду
    w->rememberButton()->click();
    settle();
    CHECK(w->rows().size() == 1 && w->current() == 0 && went == six && WordsPage::words(s) == QStringList{"зопись"} && live.count() == 1);
    // Реплику изменили мимо окна: ошибка остаётся у того же слова
    { Cue k = *p.get<Cue>(six); k.text = "Наш микрофон стаял далеко"; p.put(k); list.show(p, {false, true, false}, false); live.setLines(list.lines()); }
    settle();
    CHECK(w->rows().size() == 1 && w->phrase() == "Наш микрофон стаял далеко" && w->rows()[0].text.substr(w->rows()[0].slip.from, w->rows()[0].slip.to - w->rows()[0].slip.from) == "стаял");
    CHECK(until([&] { return live.allOnline(); }) && w->rows().size() == 1);
    QTest::keyClick(w, Qt::Key_Return);                    // «Пропустить»
    settle();
    CHECK(w->rows().empty() && w->headline() == "Всё исправлено" && w->under() == "Проверены все 14 реплик" && live.count() == 0);
    snap("WinSpellDone.png");
    went = {};
    { Cue k = *p.get<Cue>(last); k.text = "Ещё одна зпись"; p.put(k); list.show(p, {false, true, false}, false); net->all.push_back({"зпись", "запись", "misspelling", "TYPOS", ""}); live.setLines(list.lines()); }
    CHECK(until([&] { return w->rows().size() == 1; }) && went == Id{});      // нашлось само — просмотр на месте
    live.skip(last, "зпись", Flaw::Spelling);
    settle();
    w->againButton()->click();
    settle();
    CHECK(again == 1 && w->rows().size() == 2 && went == six);
    w->setDoing("LanguageTool · часть 1 из 2");
    CHECK(!w->againButton()->isEnabled());
    w->setDoing({});
    // Много ошибок: шесть строк и прокрутка; перенос вариантов
    w->close();
    settle();
    net->all = {{"слово", "очень длинный вариант замены|второй длинный вариант|третий вариант подлиннее|четвёртый|пятый", "нечто", "MISC", "Длинное пояснение, которое не помещается в одну строку окна и поэтому переносится на вторую."}};
    Project q;
    q.put(t);
    for (int i = 0; i < 300; ++i) { Cue k; k.id = {3, std::uint64_t(i + 1)}; k.track = t.id; k.start = i * kFlicks; k.end = k.start + kFlicks / 2; k.text = "Это слово номер " + std::to_string(i) + (i ? "" : " и длинная реплика, которая не поместится в одну строку окна проверки текста совсем никак"); q.put(k); }
    CueList long_;
    long_.setAttribute(Qt::WA_DontShowOnScreen);
    long_.resize(300, 420);
    long_.setVisible(true);
    long_.show(q, {false, true, false}, true);
    live.setLines(long_.lines());
    CHECK(until([&] { return live.count() == 300; }));
    auto *z = new SpellWindow(&owner, live);
    z->number = [&] { return long_.numbers(); };
    z->open();
    settle();
    CHECK(z->rows().size() == 300 && z->options().size() == 5 && z->list()->height() == 214 && z->list()->lineAt(299).startsWith("300 | слово | Своя"));
    z->grab(); settle();
    CHECK(z->grab(z->body()).save(d.filePath("WinSpell-long.png")));
    z->close();
    // Связи нет: только словарь, об этом сказано
    net->off = true;
    Cue only; only.id = {3, 900}; only.track = t.id; only.end = kFlicks; only.text = "Совсем другая реплика";
    live.setLines({{only.id, only.text}});
    CHECK(until([&] { return live.known(only.text); }) && !live.allOnline());
    auto *n = new SpellWindow(&owner, live);
    n->number = [id = only.id] { return std::map<Id, int>{{id, 1}}; };
    n->open();
    settle();
    CHECK(n->headline() == "Ошибок нет" && n->under() == "Проверена 1 реплика");
    n->grab(); settle();
    CHECK(n->grab(n->body()).save(d.filePath("WinSpell-offline.png")));
    n->close();
    // Остановка не ждёт сервера
    net->off = false; net->busy = 100; net->busyMs = 60000;
    std::stop_source stop;
    std::thread later([&] { std::this_thread::sleep_for(std::chrono::milliseconds(100)); stop.request_stop(); });
    QElapsedTimer clock; clock.start();
    CHECK(live.job()({"новый текст"}, stop.get_token(), {}).stopped && clock.elapsed() < 3000);
    later.join();
    list.setSpelling(nullptr);
    qApp->removeEventFilter(&hide);
}

// Поменяли несколько реплик — меняются только их строки. Список тот же, что собранный с нуля; ошибки в тексте сочтены так же
static void cueRows(const QDir &) {
    using namespace core;
    Project p;
    const Id one = addTrack(p, TrackType::Subs, "Субтитры", true), two = addTrack(p, TrackType::Subs, "Субтитры 2");
    Person who; who.id = {8, 1}; who.name = "Иван"; p.put(who);
    unsigned seed = 7;
    const auto any = [&](unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; };
    const auto cue = [&](int n) { Cue c; c.id = {3, std::uint64_t(n + 1)}; c.track = any(3) ? one : two; c.start = std::int64_t(any(40)) * kFlicks; c.end = c.start + kFlicks; c.text = "Реплика " + std::to_string(any(50)); if (any(2)) c.original = "Line"; if (any(2)) c.speaker = who.id; return c; };
    for (int i = 0; i < 200; ++i) p.put(cue(i));
    CueList live;
    live.resize(300, 400);
    live.show(p, {false, true, false}, true);
    int wrong = 0;
    for (int step = 0; step < 120; ++step) {
        for (unsigned k = any(4) + (step % 40 == 39 ? 90 : 0); k-- > 0;) { const int n = int(any(260)); if (any(4)) p.put(cue(n)); else p.erase<Cue>({3, std::uint64_t(n + 1)}); }
        if (step % 30 == 29) { Track t = *p.get<Track>(two); t.order = -t.order - 1; t.locked = !t.locked; p.put(t); }
        live.show(p, {false, true, false}, false);
        CueList fresh;
        fresh.resize(300, 400);
        fresh.show(p, {false, true, false}, true);
        bool same_ = live.count() == fresh.count();
        for (int i = 0; same_ && i < live.count(); ++i) same_ = live.idAt(i) == fresh.idAt(i) && live.textAt(i) == fresh.textAt(i) && live.timeAt(i) == fresh.timeAt(i) && live.tintAt(i) == fresh.tintAt(i);
        wrong += !same_;
    }
    CHECK(wrong == 0);
}

// Обновление качается: проценты в плашке, скачанное до закрытия программы не качается заново
static void updating(const QDir &d) {
    using namespace core;
    const auto settle = [] { for (int i = 0; i < 6; ++i) QTest::qWait(10); };
    const auto until = [](const std::function<bool()> &f, int ms = 8000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(10); } return true; };
    struct Net : Http {
        std::mutex m;
        std::map<std::string, std::string> files;
        QStringList asked;
        std::string hold;                          // этот файл застрял на середине
        std::atomic<bool> go{false};
        Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) override {
            std::string s;
            bool wait;
            {
                std::lock_guard l(m);
                asked << QString::fromStdString(url).section(u'/', -1);
                const auto f = files.find(url);
                if (f == files.end()) { const Reply r{404}; head(r); return r; }
                s = f->second;
                wait = !hold.empty() && url.ends_with(hold);
            }
            Reply r{206, s.size()};
            if (!head(r)) return r;
            const std::uint64_t end = std::min<std::uint64_t>(to, s.size()), half = wait ? from + (end - from) / 2 : end;
            if (!sink(s.data() + from, std::size_t(half - from))) return r;
            while (wait && !go && !stop.stop_requested()) Sleep(5);
            if (stop.stop_requested()) { r.cut = true; return r; }
            if (half < end) sink(s.data() + half, std::size_t(end - half));
            return r;
        }
        QStringList nupkg() { std::lock_guard l(m); return std::exchange(asked, {}).filter("nupkg"); }
    };
    const auto sum = [](const std::string &s) { Sha256 h; h.add(s.data(), s.size()); return h.hex(); };
    const auto keys = makeSignKeys();
    const std::string old(5000, 'o'), one(300, 'a'), two(700, 'b'), full(9000, 'f');
    Json::Array files{Json::Object{{"version", "2.0.2"}, {"name", "P-2.0.2-full.nupkg"}, {"size", std::int64_t(full.size())}, {"sha256", sum(full)}},
                      Json::Object{{"version", "2.0.1"}, {"from", "2.0.0"}, {"name", "P-2.0.1-delta.nupkg"}, {"size", std::int64_t(one.size())}, {"sha256", sum(one)}},
                      Json::Object{{"version", "2.0.2"}, {"from", "2.0.1"}, {"name", "P-2.0.2-delta.nupkg"}, {"size", std::int64_t(two.size())}, {"sha256", sum(two)}}};
    auto net = std::make_shared<Net>();
    net->files = {{"b/latest/download/update.json", signedList(Json(Json::Object{{"program", "P"}, {"version", "2.0.2"}, {"notes", "# 2.0.2\n- Новое."}, {"files", std::move(files)}}).dump(), keys.secret)},
                  {"b/download/v2.0.2/P-2.0.2-full.nupkg", full}, {"b/download/v2.0.1/P-2.0.1-delta.nupkg", one}, {"b/download/v2.0.2/P-2.0.2-delta.nupkg", two}};
    net->hold = "P-2.0.2-delta.nupkg";
    QTemporaryDir dir;
    const QString data = dir.path() + "/data", root = dir.path() + "/root";
    const auto at = [](const QString &s) { return fs::path(QDir::toNativeSeparators(s).toStdWString()); };
    QDir().mkpath(root + "/packages");
    QDir().mkpath(data + "/update");
    writeFile(at(root + "/packages/P-2.0.0-full.nupkg"), old);
    std::atomic<int> glued = 0;
    std::atomic<bool> gluing{true};
    const auto make = [&] {
        auto u = std::make_unique<Updates>(data);
        u->now = *Version::parse("2.0.0");
        u->key = keys.open; u->base = "b/"; u->program = "P"; u->root = root; u->http = net;
        u->fetch.waits = {5, 5};
        u->fetch.freeSpace = [](const fs::path &) { return 1ull << 40; };
        u->metered = [] { return false; };
        u->patch = [&](const fs::path &o, const fs::path &d, const fs::path &to, std::stop_token stop) {
            while (!gluing && !stop.stop_requested()) Sleep(5);
            ++glued;
            std::string a, b;
            readFile(o, a); readFile(d, b);
            writeFile(to, a + b);
            return true;
        };
        return u;
    };
    auto u = make();
    QList<int> seen;
    QObject::connect(u.get(), &Updates::moved, [&] { seen << u->percent(); });
    u->check(true);
    CHECK(until([&] { return u->percent() == 65; }));     // 300 и половина от 700 из 1000
    settle();
    CHECK(!seen.isEmpty() && seen.last() == 65 && std::is_sorted(seen.begin(), seen.end()) && glued == 0);
    CHECK(net->nupkg() == (QStringList{"P-2.0.1-delta.nupkg", "P-2.0.2-delta.nupkg"}));
    // Закрыли посередине. Первые отличия целы, вторые продолжатся; чужое и старое убрано
    u.reset();
    writeFile(at(data + "/update/P-1.9.0-delta.nupkg"), "x");
    writeFile(at(data + "/update/step-2.0.1.nupkg"), "x");
    net->go = true;
    gluing = false;
    u = make();
    u->begin(false);
    settle();
    CHECK(until([&] { return !QFile::exists(data + "/update/P-1.9.0-delta.nupkg") && !QFile::exists(data + "/update/step-2.0.1.nupkg"); }) && QFile::exists(data + "/update/P-2.0.1-delta.nupkg"));
    u->check(true);
    CHECK(until([&] { return u->percent() == 100; }) && u->state() == Updates::State::Loading);          // всё здесь, собирается
    CHECK(net->nupkg() == QStringList("P-2.0.2-delta.nupkg"));
    gluing = true;
    CHECK(until([&] { return u->state() == Updates::State::Ready; }) && glued == 2);
    std::string made;
    CHECK(readFile(fromUtf8(UpdateState::load(at(data)).package), made) == Error::None && made == old + one + two);
    CHECK(QDir(data + "/update").entryList(QDir::Files) == QStringList("P-2.0.2-full.nupkg"));

    // Плашка: вторая строка меняется на месте
    QWidget window;
    window.resize(900, 600);
    window.show();
    Messages all(&window);
    const int id = all.show(MessageKind::Info, tx("update.arrived").arg("2.0.6"), tx("update.part").arg(0), {{tx("help.news"), [] {}, {}}}, true);
    CHECK(all.open(id) && !all.open(0) && all.toastWindows().size() == 1);
    const QSize was = all.toastWindows()[0]->size();
    all.retext(id, tx("update.part").arg(37));
    const auto said = [&](const QString &s) { for (QWidget *x : all.toastWindows()[0]->findChildren<QWidget *>()) if (auto *l = dynamic_cast<Label *>(x); l && l->text() == s) return true; return false; };
    CHECK(said("Скачано 37 %") && all.toastWindows().size() == 1 && all.toastWindows()[0]->size() == was && all.center().history().size() == 1);
    settle();
    CHECK(all.toastWindows()[0]->grab().save(d.filePath("Update-part.png")));
    all.retext(id, tx("update.glue"));
    CHECK(said(tx("update.glue")));
    all.retext(id, {});
    all.close(id);
    CHECK(!all.open(id) && all.toastWindows().isEmpty() && all.center().history().front().text.empty());
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    QApplication app(argc, argv);
    QTranslator tr;
    CHECK(tr.load(":/i18n/lassubbik_ru.qm"));
    app.installTranslator(&tr);
    theme::apply();
    CHECK(tx("cancel") != QLatin1StringView("cancel"));
    {   // Надписи из нескольких потоков сразу; рядом Qt спрашивает своё
        std::atomic<int> bad = 0;
        std::atomic<bool> stop = false;
        std::thread other([&] { while (!stop) (void)QCoreApplication::translate("QWidgetTextControl", "&Copy"); });
        std::vector<std::thread> all;
        for (int t = 0; t < 4; ++t) all.emplace_back([&] { for (const char *id : {"task.line", "paint.left", "mask.erase", "light.task", "erase.busy", "cancel"}) for (int i = 0; i < 5000; ++i) if (tx(id) == QLatin1StringView(id)) ++bad; });
        for (std::thread &t : all) t.join();
        stop = true;
        other.join();
        CHECK(bad == 0);
    }
    CHECK(QFontInfo(theme::inter(13, 600)).family() == "Inter");
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 2 && !std::strcmp(argv[2], "--cue")) {         // только панель реплики
        const QDir d(QString::fromLocal8Bit(argv[1]));
        d.mkpath(".");
        cuePanel(d);
        picturePanel(d);
        std::printf("Панель реплики: проверок %d, не прошло %d\n", total, failed);
        return failed ? 1 : 0;
    }
    if (argc > 1 && !std::strcmp(argv[1], "--languagetool")) {   // настоящий сервер, по одному запросу на язык; в общий прогон не входит
        const std::vector<std::string> texts{"Микрофон стаял слишком далеко", "Сначала проверим зопись", "А теперь новая часть", "This are a wrold", "и продолжаем со строчной", "Меня зовут Лазербик"};
        const auto net = languageTool();
        for (const auto &b : core::spellBatches(texts)) {
            QElapsedTimer clock;
            clock.start();
            const auto a = net->post(core::spellForm(b), {});
            std::vector<std::vector<core::Slip>> r;
            const bool ok = a.code == 200 && core::readAnswer(b, a.body, texts, r);
            CHECK(ok);
            std::printf("ответ %d, %zu байт, %lld мс\n", a.code, a.body.size(), clock.elapsed());
            for (std::size_t i = 0; i < r.size(); ++i) for (const auto &x : r[i]) { std::printf("  «%s» | %s | %s |", texts[i].substr(x.from, x.to - x.from).c_str(), qPrintable(TextCheck::kindName(x)), qPrintable(TextCheck::why(x))); for (const auto &o : x.options) std::printf(" %s;", o.c_str()); std::printf("\n"); }
        }
        return failed ? 1 : 0;
    }
    if (argc > 2 && !std::strcmp(argv[2], "--spell")) {       // только проверка текста
        const QDir d(QString::fromLocal8Bit(argv[1]));
        d.mkpath(".");
        spelling(d);
        std::printf("Проверка текста: проверок %d, не прошло %d\n", total, failed);
        return failed ? 1 : 0;
    }
    if (argc > 2 && !std::strcmp(argv[2], "--decor")) {       // только вкладка «Оформление»
        const QDir d(QString::fromLocal8Bit(argv[1]));
        d.mkpath(".");
        moving(d);
        decorPanel(d);
        std::printf("Вкладка «Оформление»: проверок %d, не прошло %d\n", total, failed);
        return failed ? 1 : 0;
    }
    if (argc > 2 && !std::strcmp(argv[2], "--katalog")) {     // образцы каталога из скачанных шрифтов: tools/katalog
        const auto fonts = letters::systemFonts();
        fonts->refresh(QDir::toNativeSeparators(QString::fromLocal8Bit(argv[1])).toStdString());
        const auto have = fonts->families();
        QFile f(QStringLiteral(LAS_SOURCE) + "/res/catalog/fonts.json");
        CHECK(f.open(QIODevice::ReadOnly));
        const QJsonArray all = QJsonDocument::fromJson(f.readAll()).object()["fonts"].toArray();
        const QSize z = FontShop::kSampleSize;
        const QString text = "Сначала проверим звук";
        QImage out(z.width() * 2, int(all.size()) * z.height() * 2, QImage::Format_Grayscale8);
        out.fill(0);
        QPainter p(&out);
        for (int i = 0; i < all.size(); ++i) {
            const QString name = all[i].toObject()["name"].toString();
            const auto it = std::find_if(have.begin(), have.end(), [&](const auto &x) { return x.ours && core::sameFont(x.name, name.toStdString()); });
            if (it == have.end()) { ++failed; std::printf("НЕТ\t%s\n", qPrintable(name)); continue; }
            double px = 22;                                    // широкий шрифт — мельче, чтобы строка влезла целиком
            while (px > 8 && fontPicture(*fonts, name, text, px).width > z.width() - 4) px -= .5;
            QImage s = fontLine(*fonts, name, text, px, z, 2, Qt::white);
            s.setDevicePixelRatio(1);
            p.drawImage(0, i * z.height() * 2, s);
            std::printf("%s\t%d\t%d\t%.1f\n", qPrintable(name), it->faces, int(it->russian), px);
        }
        p.end();
        CHECK(out.save(QStringLiteral(LAS_SOURCE) + "/res/catalog/fonts.png"));
        return failed ? 1 : 0;
    }
    if (argc > 2 && !std::strcmp(argv[2], "--fonts")) {       // только окно «Шрифты»
        const QDir d(QString::fromLocal8Bit(argv[1]));
        d.mkpath(".");
        fontsWindow(d);
        fontsLoad(d);
        std::printf("Окно «Шрифты»: проверок %d, не прошло %d\n", total, failed);
        return failed ? 1 : 0;
    }
    strings();
    shadows();
    controls();
    shutVideo();
    pressTwice();
    grayText();
    if (argc > 1) {
        const QDir d(QString::fromLocal8Bit(argv[1]));
        d.mkpath(".");
        underText(d);
    soundPanels(d);
        joinWindow(d);
        cuePanel(d);
        moving(d);
        picturePanel(d);
        decorPanel(d);
        spelling(d);
        cueRows(d);
        updating(d);
        fontsWindow(d);
        fontsLoad(d);
        for (auto [name, w] : {std::pair{"WinKit", kitSheet()}, std::pair{"WinKit2", kitSheet2()}}) {
            w->ensurePolished();
            QCoreApplication::processEvents();
            w->grab();  // первый раз появляются обводки, второй — снимок
            QCoreApplication::processEvents();
            const QImage img = w->grab().toImage();
            CHECK(img.save(d.filePath(QString(name) + ".png")));
            delete w;
        }
    }
    std::printf("Окна: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
