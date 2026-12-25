// Проверка кнопок, полей и окон без показа на экране.
//   app_tests [папка] — ещё и сохранить снимки листов
#include "controls.h"
#include "popup.h"
#include <QElapsedTimer>
#include "sheets.h"
#include "soundtab.h"
#include "tracks.h"
#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>
#include <QXmlStreamReader>
#include <cstdio>
#include <windows.h>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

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
            if (cyr.match(line).hasMatch() && !line.contains("qWarning")) { ++failed; std::printf("[НЕТ] надпись в коде: %s: %s\n", qPrintable(f.fileName()), qPrintable(line.trimmed())); }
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
    { auto *w = a.control<Switch>("Тише под речь"); CHECK(w && w->isEnabled()); if (w) w->click(); }
    CHECK(bool(p.get<Track>(music)->duck.under));
    shot("SoundMusic", track);
    shot("SoundOut", {P::Output, {}, {}});
    s.set("pro", true);
    shot("SoundPro", clip);
    for (const char *k : {"clipFx", "fades", "channels", "duck"}) a.openSection(k, true);
    { SoundChain c; addSound(c, SoundFx::Equalizer); addSound(c, SoundFx::Compressor); p = withChain(p, said, c); }
    shot("SoundAll-кусок", clip, 700);
    shot("SoundAll-дорожка", track, 700);
    { Track t = *p.get<Track>(own); t.locked = true; t.solo = true; p.put(t); t = *p.get<Track>(voice); t.muted = true; p.put(t); }
    s.remove("pro");
    for (const char *k : {"clipFx", "fades", "channels", "duck"}) a.openSection(k, false);
    shot("SoundAll-заперта", clip);
    for (int i = 4; i < 12; ++i) lane(i, "Ещё дорожка", 0);
    shot("Sound-много-дорожек", clip);
    for (SidePanel *x : {&left, &right}) x->setFixedWidth(240);
    shot("Sound-узко", clip);
    for (SidePanel *x : {&left, &right}) x->setFixedWidth(300);
    p = {};
    shot("SoundNone", {});
    left.recordButton()->setRecording(true, 7);
    shot("SoundRec", {});
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    QApplication app(argc, argv);
    QTranslator tr;
    CHECK(tr.load(":/i18n/lassubbik_ru.qm"));
    app.installTranslator(&tr);
    theme::apply();
    CHECK(QFontInfo(theme::inter(13, 600)).family() == "Inter");
    strings();
    shadows();
    controls();
    grayText();
    if (argc > 1) {
        const QDir d(QString::fromLocal8Bit(argv[1]));
        d.mkpath(".");
        soundPanels(d);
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
