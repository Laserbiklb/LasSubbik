// Гайд в окне: главы, поиск, «Попробовать», первый заход на вкладку. Окно невидимое.
// С LAS_GUIDE=папка снимает ещё и картинки глав с самой программы: запускать так, чтобы окно 1366×720 заняло почти весь экран
// (на экране 1920 точек с масштабом 125 % — QT_SCALE_FACTOR=1.1), класть в res/guide.
#include "app.h"
#include "colorpopup.h"
#include "effect.h"
#include "cueplace.h"
#include "decor.h"
#include "mask.h"
#include "translatewindow.h"
#include "files.h"
#include "guide.h"
#include "mainwindow.h"
#include "options.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QImageReader>
#include <QProcess>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }
static bool make(const QString &dir, const QString &args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y " + args);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start();
    return p.waitForFinished(60000) && p.exitCode() == 0;
}
static QImage engineShot(EngineView &v) {
    auto got = std::make_shared<QImage>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    v.engine().capture(v.hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
    const bool came = until([&] { return done->load(); }, 40000);         // без видеокарты кадр ждёт, пока процессор считает другое
    if (!came) std::printf("[НЕТ] снимок не пришёл: окно %d × %d, видно %d, проверок до него %d\n", v.width(), v.height(), v.isVisible(), total);
    CHECK(came);
    return *got;
}
// Окно программы целиком, с кадром и таймлайном; поверх — окна, что над ним
static QImage whole(MainWindow &w, const QList<QWidget *> &over = {}) {
    QImage all = w.grab().toImage();
    QPainter p(&all);
    for (EngineView *v : {w.preview(), w.timeline()->view()}) {
        if (!v->isVisible()) continue;
        QImage i = engineShot(*v);
        i.setDevicePixelRatio(v->devicePixelRatioF());
        p.drawImage(v->mapTo(&w, QPoint()), i);
    }
    for (QWidget *o : over) if (o) p.drawPixmap(w.mapFromGlobal(o->mapToGlobal(QPoint())), o->grab());
    return all;
}
static void save(const QImage &i, const char *name) { if (!shots.isEmpty()) i.save(shots + "/" + name + ".png"); }

static void work(MainWindow &w, Settings &s, const QString &dir) {
    // Стартовый экран: гайд открывается, «Попробовать» первой главы показывает «Выбрать файлы…»
    CHECK(w.commands().trigger("guide") && w.guide() && w.guide()->isVisible());
    if (!w.guide()) return;
    CHECK(w.guide()->count() == 14 && w.guide()->chapter() == 0 && !w.guide()->backButton()->isEnabled() && w.guide()->nextButton()->isEnabled());
    const QSize most = w.screen()->availableGeometry().size() - QSize(16, 16);        // экран меньше — и окно меньше
    CHECK(w.guide()->body().size() == QSize(880, 712).boundedTo(most));
    w.guide()->tryButton()->click();
    CHECK(until([&] { return w.guideLight() && w.guideLight()->isVisible(); }) && !w.guide()->isVisible());
    if (w.guideLight()) {
        const QRect hole = w.guideLight()->hole();
        CHECK(hole.contains(w.guideLight()->hole().center()) && hole.width() > 100 && !hole.intersects(w.guideLight()->card()));
        save(whole(w, {w.guideLight()}), "гайд-старт");
        w.guideLight()->backButton()->click();
        CHECK(until([&] { return !w.guideLight() && w.guide()->isVisible() && w.guide()->chapter() == 0; }));
    }
    // Без видео глава «Просмотр» не пробуется
    w.guide()->nextButton()->click();
    CHECK(w.guide()->chapter() == 1);
    w.guide()->tryButton()->click();
    QTest::qWait(30);
    CHECK(!w.guideLight() && w.guide()->isVisible() && !w.messages().center().history().empty() && QString::fromStdU32String(w.messages().center().history().back().title) == "Сначала добавьте видео.");
    // Клавиши: влево и вправо — главы, Esc закрывает; глава и место запоминаются
    QTest::keyClick(w.guide(), Qt::Key_Right);
    QTest::keyClick(w.guide(), Qt::Key_Right);
    QTest::keyClick(w.guide(), Qt::Key_Left);
    CHECK(w.guide()->chapter() == 2);
    w.guide()->move(w.guide()->pos() + QPoint(31, 17));
    const QPoint left = w.guide()->pos();
    QTest::keyClick(w.guide(), Qt::Key_Escape);
    CHECK(until([&] { return !w.guide(); }));
    w.openGuide();
    CHECK(w.guide()->chapter() == 2 && ((w.guide()->pos() - left).manhattanLength() <= 2 || most.width() < 1100 || most.height() < 760));      // на маленьком экране сдвинуть некуда
    // Поиск: по словам в шагах тоже
    w.guide()->find()->setText("вшитый");
    QList<int> seen;
    for (int i = 0; i < 14; ++i) if (w.guide()->rows()[i]->isVisible()) seen << i;
    CHECK(seen == QList<int>{8});
    w.guide()->find()->setText("абракадабра");
    const QList<Control *> rows = w.guide()->rows();
    CHECK(std::none_of(rows.begin(), rows.end(), [](Control *r) { return r->isVisible(); }));
    w.guide()->find()->clear();
    CHECK(std::all_of(rows.begin(), rows.end(), [](Control *r) { return r->isVisible(); }));
    // Все главы целы: есть шаги, цель и картинка, скобок без клавиши не осталось
    for (int i = 0; i < 14; ++i) {
        w.guide()->rows()[i]->click();
        const GuideChapter &c = w.guide()->now();
        const bool good = w.guide()->chapter() == i && !c.about.isEmpty() && c.steps.size() == 3 && !c.note.isEmpty() && !c.targets.isEmpty() && !c.head.isEmpty() && !c.text.isEmpty() && !(c.steps.join(u' ') + c.note).contains(u'{');
        if (!good) std::printf("    глава %d: %s\n", i + 1, qPrintable(c.title));
        CHECK(good);
        // Глава видна целиком, без прокрутки
        const auto *area = w.guide()->findChild<QScrollArea *>();
        const bool fits = most.height() < 700 || !area || area->widget()->height() <= area->viewport()->height();
        if (!fits) std::printf("    глава %d выше окна на %d\n", i + 1, area->widget()->height() - area->viewport()->height());
        CHECK(fits);
        if (qEnvironmentVariableIsEmpty("LAS_GUIDE")) {
            const QSize z = QImageReader(QStringLiteral(":/guide/%1.png").arg(i + 1, 2, 10, QChar(u'0'))).size();
            CHECK(z.width() >= 750 && std::abs(double(z.width()) / z.height() - 600. / 262) < .02);
        }
    }
    CHECK(w.guide()->now().title == "Рендер" && !w.guide()->nextButton()->isEnabled() && w.guide()->now().steps[0].contains("(Ctrl+M)"));
    w.guide()->close();
    CHECK(until([&] { return !w.guide(); }));

    // С видео: у каждой главы находится её кнопка, и проект от этого не меняется
    w.importFiles({dir + "/интервью.mp4"});
    CHECK(until([&] { return !w.importing() && !w.player().empty(); }));
    QTest::qWait(300);
    const auto pos = w.workspace().session().doc.state().pos;
    for (int i = 0; i < 14; ++i) {
        w.openGuide(i);
        w.guide()->tryButton()->click();
        if (i == 4 || i == 6 || i == 7) { CHECK(until([&] { return w.guide() && !w.guideLight(); })); QTest::qWait(60); w.guide()->close(); CHECK(until([&] { return !w.guide(); })); continue; }      // «Перевести» без реплик серая: на неё не показывают, гайд остаётся
        const bool lit = until([&] { return w.guideLight() && w.guideLight()->isVisible(); }, 3000);
        if (!lit) std::printf("    не нашлась кнопка главы %d\n", i + 1);
        CHECK(lit);
        if (!lit) continue;
        const QRect hole = w.guideLight()->hole(), card = w.guideLight()->card();
        const bool fits = w.rect().contains(hole) && w.rect().contains(card) && !hole.intersects(card);
        if (!fits) std::printf("    глава %d: подсказка не помещается\n", i + 1);
        CHECK(fits);
        if (!i) CHECK(hole.width() < 80);                       // светлый только «Файл», а не всё меню
        if (i == 3) CHECK(hole.width() > w.guideLight()->hole().height() * 3);   // «Автосубтитры» вместе со стрелкой
        QTest::qWait(30);
        save(whole(w, {w.guideLight()}), qPrintable(QStringLiteral("гайд-попробовать-%1").arg(i + 1)));
        QTest::keyClick(w.guideLight(), Qt::Key_Escape);
        CHECK(until([&] { return !w.guideLight(); }) && !w.guide()->isVisible());
    }
    CHECK(w.workspace().session().doc.state().pos == pos);
    // Щелчок по самой кнопке убирает темноту и делает своё дело
    w.openGuide(1);
    w.guide()->tryButton()->click();
    CHECK(until([&] { return bool(w.guideLight()); }));
    QTest::mouseClick(w.timeline()->strip()->playButton(), Qt::LeftButton);
    CHECK(until([&] { return !w.guideLight() && w.player().playing(); }));
    w.player().pause();
    w.openGuide(3);
    QTest::qWait(60);
    save(whole(w, {w.guide()}), "гайд");
    w.guide()->close();
    CHECK(until([&] { return !w.guide(); }));

    // Просмотр на втором мониторе: монитор здесь один, поэтому вторым считается он же
    {
        const auto item = [&] { for (const MenuItem &m : w.commands().menu("second.screen")) return m; return MenuItem(); };
        w.screens = [] { return QList<QScreen *>{QGuiApplication::primaryScreen()}; };
        CHECK(!item().enabled && !w.second());
        w.screens = [] { return QList<QScreen *>{QGuiApplication::primaryScreen(), QGuiApplication::primaryScreen()}; };
        CHECK(item().enabled && !item().checked);
        core::Project p = w.workspace().project();
        core::WaterMark mark = core::markOf(p);
        mark.on = true; mark.text = "@laserbik"; mark.style.size = 90;
        core::setMark(p, mark);
        w.workspace().edit(p, "Знак");
        CHECK(w.commands().trigger("second.screen") && w.second());
        if (w.second()) {
            CHECK(w.second()->geometry() == QGuiApplication::primaryScreen()->geometry() && item().checked);
            const auto shot = [&] { return engineShot(*w.second()->view()); };
            const auto near_ = [](const QColor &a, const QColor &b) { return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) < 24; };
            // Тот же кадр во весь экран: цвета совпадают с главным просмотром в тех же местах
            const auto same = [&] {
                const QImage a = engineShot(*w.preview()), b = shot();
                const core::Rect f = w.player().frameRect(), g = core::zoomedFrame(b.width(), b.height(), 1280, 720, {});
                for (const auto &[x, y] : {std::pair{.1, .1}, {.5, .5}, {.9, .2}, {.2, .85}}) if (!near_(a.pixelColor(int(f.x + x * f.w), int(f.y + y * f.h)), b.pixelColor(int(g.x + x * g.w), int(g.y + y * g.h)))) return false;
                return b.width() > a.width();
            };
            CHECK(until(same));
            if (!shots.isEmpty()) shot().save(shots + "/второй-экран.png");
            // Знак есть и там: без него кадр другой
            const QImage with = shot();
            mark.on = false;
            p = w.workspace().project();
            core::setMark(p, mark);
            w.workspace().edit(p, "Без знака");
            CHECK(until([&] { return shot() != with; }) && until(same));
            // Идёт ролик — идёт и там
            w.player().go(0, false);
            w.player().toggle(false);
            const double began = engine::nowMs();                  // без видеокарты кадр во весь экран рисуется долго: важно, что идёт
            CHECK(until([&] { return w.second()->view()->engine().frames(w.second()->view()->hwnd(), began, engine::nowMs()).size() >= 5; }, 5000));
            w.player().pause();
            CHECK(until(same));
            const auto menu = w.secondMenu();
            CHECK(menu.size() == 1 && menu[0].checked && menu[0].text.contains(u'×'));
            CHECK(w.commands().trigger("second.screen") && until([&] { return !w.second(); }));
        }
        w.screens = nullptr;
    }

    // Эффект «Убрать цвет фона»: цвет выбирается в окне цвета
    {
        core::Project p = w.workspace().project();
        core::Id film;
        p.each<core::Clip>([&](const core::Clip &c) { if (p.get<core::Track>(c.track)->type == int(core::TrackType::Video)) film = c.id; });
        core::Clip c = *p.get<core::Clip>(film);
        core::Effect e = core::usualEffect(core::EffectType::Key);
        e.id = 1;
        c.effects = {e};
        p.put(c);
        w.workspace().edit(p, "Эффект");
        s.set("videoOpen", QJsonArray{"effects"});
        w.setTab(Tab::Decor);
        w.timeline()->setPicked({film});
        QTest::qWait(80);
        const auto button = [&]() -> ColorButton * { for (QWidget *o : w.findChildren<QWidget *>()) if (auto *b = dynamic_cast<ColorButton *>(o); b && b->isVisible() && b->accessibleName() == tx("vfx.tint")) return b; return nullptr; };
        if (auto *head = dynamic_cast<Control *>(w.findChild<QWidget *>("fxHead")); head && !button()) { head->click(); QTest::qWait(80); }
        ColorButton *tint = button();
        save(whole(w), "профи-цвет");
        CHECK(tint && tint->isEnabled());
        if (tint) {
            tint->click();
            ColorPopup *pick = nullptr;
            for (QWidget *o : QApplication::topLevelWidgets()) if (auto *x = dynamic_cast<ColorPopup *>(o); x && x->isVisible()) pick = x;
            CHECK(pick && pick->color() == "#23b14d");
            if (pick) {
                pick->take(QColor(12, 200, 90));
                pick->close();
                CHECK(until([&] { const auto k = w.workspace().project().get<core::Clip>(film)->effects[0].color; return qRound(k[0]) == 12 && qRound(k[1]) == 200 && qRound(k[2]) == 90; }));
            }
        }
        w.setTab(Tab::Sound);
    }

    // Перенос из старого LasSubbik: придуманная старая программа, плашка, галочки, итог
    {
        const QString old = dir + "/старая";
        QDir().mkpath(old + "/fonts");
        QFile::copy(qEnvironmentVariable("WINDIR") + "/Fonts/arial.ttf", old + "/fonts/arial.ttf");       // такой уже есть: пропустится
        { QFile f(old + "/fonts/битый.ttf"); CHECK(f.open(QIODevice::WriteOnly)); f.write("не шрифт"); }
        const auto put = [&](const char *text) { QFile f(old + "/settings.json"); CHECK(f.open(QIODevice::WriteOnly)); f.write(text); };
        put(R"({"presets":{"Жёлтый":{"color":"#ffd400","size":70},"Мой":{"size":40}},"default_preset":"Жёлтый","volume":55,"colors":["#112233"],"hotkeys":{"razor":["K"],"marker":["C"]},"spell_ignore":["Лазербик"],
               "font_favorites":["Impact"],"prompt_translate":"Весело","deepl_key":"придуманный-ключ","snap":false,"pen_color":"#00ff00","pen_size":33})");
        w.findOld = [] { return std::filesystem::path(); };
        s.remove("oldAsked");
        w.offerOld();
        CHECK(until([&] { return s.value("oldAsked").toBool(); }) && !w.transferWindow());
        s.remove("oldAsked");
        w.findOld = [old] { return std::filesystem::path(old.toStdWString()); };
        w.offerOld();
        const auto toast = [&] { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == "Нашёл старый LasSubbik") return true; return false; };
        CHECK(until(toast) && !s.value("oldAsked").toBool());
        w.takeOldAsked();
        CHECK(until([&] { return bool(w.transferWindow()); }));
        if (TransferWindow *t = w.transferWindow()) {
            QStringList names;
            for (CheckBox *c : t->checks()) names << c->text();
            CHECK(names == QStringList({"Стили субтитров, 2", "Горячие клавиши", "Словарь проверки, слов: 1", "Шрифты, 2", "Избранные шрифты и категории", "Мои цвета", "Промты для чатов", "Ключи Groq, AssemblyAI и DeepL", "Остальные настройки"}));
            CHECK(!t->checks().last()->isChecked() && t->checks().first()->isChecked() && t->no()->text() == "Не нужно");
            QTest::qWait(40);
            save(whole(w, {t}), "перенос");
            t->checks().last()->click();
            t->yes()->click();
        }
        CHECK(until([&] { const auto &h = w.messages().center().history(); for (const auto &m : h) if (QString::fromStdU32String(m.title) == "Перенесено") return QString::fromStdU32String(m.text) == "стилей 2, шрифтов 0, слов 1, клавиш 2."; return false; }));
        const auto styles = LookTab::own(s);
        CHECK(styles.size() == 2 && s.value("cueStyleNew").toString() == "Жёлтый" && s.value("myColors").toArray().contains("#112233"));
        CHECK(w.commands().key("cut.tool") == "K" && w.commands().key("marker") == "C" && WordsPage::words(s).contains("лазербик"));
        CHECK(s.secret("deepl") == "придуманный-ключ" && s.value("prompts").toObject()["translate"].toString() == "Весело" && !option(s, "magnet").toBool() && w.fonts().shelf().favorite("Impact"));
        CHECK(w.penBar()->style().color == "#00ff00" && w.penBar()->style().width == 33);
        { QFile f(s.path()); if (f.open(QIODevice::ReadOnly)) CHECK(!f.readAll().contains("придуманный-ключ")); }        // ключ лежит только зашифрованным
        // Испорченный файл ничего не меняет
        put("{\"presets\": [");
        w.takeOldAsked();
        CHECK(until([&] { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith("Не получилось прочитать настройки")) return true; return false; }) && !w.transferWindow() && LookTab::own(s).size() == 2);
        // Не нашлась — папку показывает человек; отказался — тихо
        w.findOld = [] { return std::filesystem::path(); };
        bool asked = false;
        w.pickOld = [&] { asked = true; return QString(); };
        w.takeOldAsked();
        CHECK(until([&] { return asked; }) && !w.transferWindow());
        s.setSecret("deepl", {});
        s.remove("shortcuts");
        w.commands().map().resetAll();
        w.commands().apply();
    }

    // «Проверить мою видеокарту»: вопрос, ход, итог; отмена; итог — в отчёт
    {
        using namespace render;
        const auto say = [&](CardSays letters, int cards) { return [=](const std::filesystem::path &, const std::function<void(double)> &go, std::stop_token) {
            std::vector<CardResult> all;
            for (int i = 0; i < cards; ++i) { go(double(i + 1) / cards); Sleep(120); all.push_back({"Карта " + std::to_string(i + 1), {{CardPart::Picture, CardSays::Same, .1, 0, {}}, {CardPart::Letters, i ? CardSays::Same : letters, 7, 3, {}}, {CardPart::Read, CardSays::Cannot, 0, 0, {}}}}); }
            return all;
        }; };
        CHECK(w.commands().trigger("gpu.check") && w.cardWindow());
        if (CardWindow *c = w.cardWindow()) {
            c->check = say(CardSays::Same, 2);
            CHECK(c->text().startsWith("Программа нарисует пробные кадры") && c->yes()->text() == "Начать" && c->no()->text() == "Отмена");
            QTest::qWait(40);
            save(whole(w, {c}), "видеокарта-вопрос");
            c->yes()->click();
            QTest::qWait(80);
            CHECK(c->step() == CardWindow::Step::Going && !c->yes()->isVisible());
            save(whole(w, {c}), "видеокарта-ход");
            CHECK(until([&] { return c->step() == CardWindow::Step::Done; }) && c->text() == "Всё в порядке." && c->no()->text() == "Отправить итог");
            save(whole(w, {c}), "видеокарта-итог");
            c->yes()->click();
        }
        CHECK(until([&] { return !w.cardWindow(); }));
        w.commands().trigger("gpu.check");
        if (CardWindow *c = w.cardWindow()) {
            c->check = say(CardSays::Differs, 2);
            c->yes()->click();
            CHECK(until([&] { return c->step() == CardWindow::Step::Done; }) && c->text().startsWith("Карта 1 — есть отличия: надписи."));
            save(whole(w, {c}), "видеокарта-отличия");
            c->no()->click();
        }
        CHECK(until([&] { return !w.cardWindow() && w.reportWindow(); }));
        if (w.reportWindow()) { CHECK(w.reportWindow()->textField()->text().contains("надписи: есть отличия")); w.reportWindow()->close(); }
        CHECK(until([&] { return !w.reportWindow(); }));
        w.commands().trigger("gpu.check");
        if (CardWindow *c = w.cardWindow()) {
            c->check = [](const std::filesystem::path &, const std::function<void(double)> &, std::stop_token s) { while (!s.stop_requested()) Sleep(5); return std::vector<CardResult>(); };
            c->yes()->click();
            QTest::qWait(60);
            c->no()->click();                                   // «Отмена» посреди проверки
        }
        CHECK(until([&] { return !w.cardWindow(); }, 3000) && !w.reportWindow());
    }

    // Первый заход на вкладку: глава открывается сама, один раз; пока идёт ролик — ждёт
    w.setTab(Tab::Subs);
    s.remove("guideSeen");
    w.allowGuides();
    w.activateWindow();
    const bool active = until([&] { return QApplication::activeWindow() == &w; }, 2000);       // на невидимом рабочем столе окно бывает не впереди
    if (active) {
        CHECK(until([&] { return w.guide() && w.guide()->chapter() == 3; }));
        if (w.guide()) w.guide()->close();
        CHECK(until([&] { return !w.guide(); }));
        w.activateWindow();
        w.player().toggle(false);
        w.setTab(Tab::Sound);
        QTest::qWait(900);
        CHECK(!w.guide());
        w.player().pause();
        CHECK(until([&] { return w.guide() && w.guide()->chapter() == 12; }));
        if (w.guide()) {
            CHECK(w.guide()->firstBox()->isChecked());
            w.guide()->firstBox()->click();                     // больше не открывать
            CHECK(!option(s, "guideFirst").toBool());
            w.guide()->close();
        }
        CHECK(until([&] { return !w.guide(); }));
        w.activateWindow();
        w.setTab(Tab::Clean);
        QTest::qWait(900);
        CHECK(!w.guide());
    } else std::printf("  окно не впереди: первый заход не проверен\n");
    w.openSettings(SettingsWindow::Help);
    QTest::qWait(60);
    CHECK(w.settingsWindow() && w.settingsWindow()->help()->guideButton()->isEnabled() && w.settingsWindow()->help()->firstSwitch()->isChecked() == option(s, "guideFirst").toBool());
    if (w.settingsWindow()) {
        w.settingsWindow()->help()->againButton()->click();
        CHECK(option(s, "guideFirst").toBool() && s.value("guideSeen").toArray().isEmpty() && w.settingsWindow()->help()->firstSwitch()->isChecked());
        w.settingsWindow()->close();
    }
}

// ---------------------------------------------------------------- картинки глав

// Сцена для картинок: всё нарисовано здесь, чужого ничего нет
static void scene(const QString &file) {
    QImage i(1920, 1080, QImage::Format_RGB32);
    i.fill(QColor(0x2b, 0x3a, 0x45));
    QPainter p(&i);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xe2, 0xb5, 0x78));                      // окно
    for (const QRect &r : {QRect(180, 110, 220, 235), QRect(420, 110, 220, 235), QRect(180, 365, 220, 235), QRect(420, 365, 220, 235)}) p.drawRect(r);
    p.setBrush(QColor(0x7a, 0x4b, 0x3a));                      // полка с книгами
    p.drawRect(1320, 210, 450, 20);
    for (const auto &[x, h, c] : {std::tuple(1350, 110, 0xb0543f), {1410, 140, 0xd9b38c}, {1465, 105, 0x4f7f78}}) { p.setBrush(QColor::fromRgb(QRgb(c))); p.drawRect(x, 210 - h, 45, h); }
    p.setBrush(QColor(0x6d, 0x8f, 0x4e));
    p.drawEllipse(1615, 100, 110, 110);
    p.setBrush(QColor(0xb4, 0x4a, 0x3a));                      // человек
    p.drawRoundedRect(600, 700, 720, 600, 230, 230);
    p.setBrush(QColor(0xc9, 0x8a, 0x73));
    p.drawRoundedRect(870, 590, 180, 190, 60, 60);
    p.setBrush(QColor(0xdf, 0xa1, 0x88));
    p.drawRoundedRect(810, 250, 300, 390, 140, 150);
    p.setBrush(QColor(0x3d, 0x2a, 0x26));
    p.drawPie(790, 190, 340, 340, 0, 180 * 16);
    p.drawEllipse(895, 420, 22, 26);
    p.drawEllipse(1005, 420, 22, 26);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0x8a, 0x4a, 0x40), 9, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(905, 490, 110, 70, 200 * 16, 140 * 16);
    p.setPen(QPen(QColor(0x17, 0x1c, 0x20), 22, Qt::SolidLine, Qt::RoundCap));     // микрофон
    p.drawPolyline(QPolygon({QPoint(1230, 640), QPoint(1430, 770), QPoint(1430, 1080)}));
    p.setPen(QPen(QColor(0x17, 0x1c, 0x20), 92, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(1185, 560, 1225, 620);
    p.end();
    CHECK(i.save(file));
}

static void photos(MainWindow &w, Settings &, const QString &to, const QString &dir) {
    using namespace core;
    QDir().mkpath(to);
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto rest = [&](int ms = 250) { QTest::qWait(ms); };
    // Всё, что открыто над окном, тоже попадает на картинку
    const auto shot = [&](int chapter, QPoint from) {
        rest();
        QList<QWidget *> over;
        for (QWidget *o : QApplication::topLevelWidgets()) if (o != &w && o->isVisible() && o->width() > 60 && o->objectName() != "dark") over << o;
        const QImage all = whole(w, over);
        // LAS_PAGE=папка — ещё и окно целиком: из них собрана страница на GitHub (tools/vypusk/kartinki.py)
        if (const QString page = qEnvironmentVariable("LAS_PAGE"); !page.isEmpty()) { QDir().mkpath(page); CHECK(all.save(QStringLiteral("%1/%2.png").arg(page).arg(chapter, 2, 10, QChar(u'0')))); }
        const double k = all.devicePixelRatio();
        const QImage part = all.copy(QRect(QPoint(qRound(from.x() * k), qRound(from.y() * k)), QSize(qRound(600 * k), qRound(262 * k))));
        CHECK(w.width() == 1366 && part.convertToFormat(QImage::Format_RGB888).save(QStringLiteral("%1/%2.png").arg(to).arg(chapter, 2, 10, QChar(u'0'))));
    };
    const auto press = [&](const QString &name) { QWidget *b = guideTarget(&w, {name}); CHECK(b); if (auto *c = dynamic_cast<Control *>(b)) c->click(); };
    const auto put = [&](const Project &p) { CHECK(w.workspace().edit(p, "Картинки")); rest(); };
    const auto middle = [&](Dialog *d, int down) { const QPoint o = w.mapFromGlobal(d->mapToGlobal(d->body().topLeft())); return QPoint(qBound(0, o.x() + d->body().width() / 2 - 300, w.width() - 600), qBound(0, o.y() - down, w.height() - 262)); };
    shot(1, {383, 178});
    w.importFiles({dir + "/интервью.mp4"});
    CHECK(until([&] { return !w.importing() && !w.player().empty(); }));
    // Реплики двух человек, как на листах макета
    Project p = now();
    Id lane;
    Person a, b;
    a.id = Id::make(); a.name = "Анна"; a.color = 0x45b8ad;
    b.id = Id::make(); b.name = "Илья"; b.color = 0xf0875a;
    p.put(a);
    p.put(b);
    lane = addTrack(p, TrackType::Subs, "Субтитры", true);
    const std::tuple<double, double, const char *, int> said[] = {{.4, 2.2, "Привет! Рада вас видеть.", 0}, {2.5, 4.6, "Сначала проверим звук", 1}, {5, 7.4, "Микрофон стоял слишком далеко", 1}, {7.8, 10.2, "Поэтому в прошлый раз был шум", 0},
                                                                    {10.6, 13, "Поставим его ближе, вот сюда", 1}, {13.4, 15.8, "Теперь голос звучит громче", 0}, {16.2, 18.4, "А комната почти не слышна", 1}, {18.8, 20.6, "Слышите разницу?", 1}};
    std::vector<Id> cues;
    for (const auto &[from, till, text, who] : said) { Cue c; c.id = Id::make(); c.track = lane; c.start = Grid(p).snap(std::int64_t(from * double(kFlicks))); c.end = Grid(p).snap(std::int64_t(till * double(kFlicks))); c.text = text; c.speaker = who ? b.id : a.id; cues.push_back(c.id); p.put(c); }
    put(p);
    w.timeline()->fitAll();
    w.player().go(std::int64_t(3.2 * double(kFlicks)), false);
    rest(1500);                                                // миниатюры и волна
    w.timeline()->setPicked({});
    shot(2, {383, 262});
    shot(3, {0, w.height() - 262});
    // Меню у «Автосубтитры»
    if (auto *half = dynamic_cast<Button *>(guideTarget(&w, {"Автосубтитры"}))) for (QWidget *x : half->parentWidget()->findChildren<QWidget *>()) if (auto *q = dynamic_cast<Button *>(x); q && q != half && q->isVisible() && std::abs(q->x() - half->geometry().right() - 1) <= 1) QTest::mouseClick(q, Qt::LeftButton);
    shot(4, {0, 40});
    for (QWidget *o : QApplication::topLevelWidgets()) if (dynamic_cast<Menu *>(o)) o->close();
    rest(60);
    press("Перевести");
    rest();
    for (QWidget *o : QApplication::topLevelWidgets()) if (auto *d = dynamic_cast<Dialog *>(o); d && d->isVisible()) { shot(5, middle(d, 10)); d->close(); break; }
    rest(60);
    w.timeline()->setPicked({cues[1]});
    shot(6, {0, 40});
    shot(7, {766, 40});
    if (w.look()) w.look()->shownAt = {};                      // окошко — рядом с панелью, как у надписи в другом месте: на картинке видно и то и другое
    press("Анимация");
    shot(8, {620, 40});
    for (QWidget *o : QApplication::topLevelWidgets()) if (o != &w && o->isVisible()) o->close();
    rest(60);
    // Маска на окне в комнате
    w.setTab(Tab::Clean);
    p = now();
    Mask m;
    m.id = Id::make();
    m.track = addTrack(p, TrackType::Mask, "Маски", true);
    m.start = 0; m.end = kFlicks * 12;
    MaskLook look;
    look.middle = {.213, .33};
    look.size = {.25, .47};
    look.strength = 60;
    setLook(m, look);
    p.put(m);
    put(p);
    w.timeline()->setPicked({m.id});
    shot(9, {0, 40});
    shot(10, {766, 40});
    // Стрелка и водяной знак
    w.setTab(Tab::Decor);
    p = now();
    p.erase<Mask>(m.id);
    WaterMark mark = markOf(p);
    mark.on = true;
    mark.text = "@laserbik";
    mark.style.size = 60; mark.style.side = -640; mark.style.offset = 940; mark.style.opacity = 80;
    setMark(p, mark);
    put(p);
    w.commands().trigger("pencil");
    rest(60);
    const auto spot = [&](double x, double y) { const Rect f = w.player().frameRect(); const double k = w.preview()->devicePixelRatioF(); return QPoint(qRound((f.x + x * f.w) / k), qRound((f.y + y * f.h) / k)); };
    if (w.penBar()) press("Стрелка (Shift — ровно)");
    QTest::mousePress(w.preview(), Qt::LeftButton, {}, spot(.05, .6));
    for (int i = 1; i <= 8; ++i) { QMouseEvent e(QEvent::MouseMove, QPointF(spot(.05 + .02 * i, .6 - .02 * i)), w.preview()->mapToGlobal(QPointF(spot(.05 + .02 * i, .6 - .02 * i))), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(w.preview(), &e); }
    QTest::mouseRelease(w.preview(), Qt::LeftButton, {}, spot(.21, .44));
    w.commands().trigger("pencil");
    shot(11, {0, 40});
    press("Вотермарка");
    shot(12, {766, 40});
    w.setTab(Tab::Sound);
    Id voice;
    now().each<Clip>([&](const Clip &c) { if (now().get<Track>(c.track)->type == int(TrackType::Audio)) voice = c.id; });
    w.timeline()->setPicked({voice});
    shot(13, {766, 40});
    w.commands().trigger("render");
    rest(500);
    for (QWidget *o : QApplication::topLevelWidgets()) if (auto *d = dynamic_cast<Dialog *>(o); d && d->isVisible()) { shot(14, middle(d, 6)); d->close(); break; }
}

int guidePart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    CHECK(make(temp.path(), "-f lavfi -i gradients=s=1280x720:r=25:c0=0x2b4a6f:c1=0xd98f5c:x0=0:y0=0:x1=1280:y1=720:speed=0.00001 -f lavfi -i sine=f=220:r=48000 -t 6 -c:v libopenh264 -b:v 3M -c:a aac интервью.mp4"));
    const QString folder = qEnvironmentVariable("LAS_GUIDE");
    if (!folder.isEmpty()) {
        scene(temp.path() + "/сцена.png");
        CHECK(make(temp.path(), "-loop 1 -framerate 25 -i сцена.png -f lavfi -i \"aevalsrc=0.35*sin(1400*t)*abs(sin(2.1*t))*between(mod(t\\,2.6)\\,0.2\\,2.1):s=48000\" -t 22 -pix_fmt yuv420p -c:v libopenh264 -b:v 3M -c:a aac интервью.mp4"));
    }
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(temp.path() + "/set");
        s.set("serviceFolder", temp.path() + "/кэш");
        s.set("modelsFolder", temp.path() + "/модели");
        s.set("windowsNotify", false);
        if (!folder.isEmpty()) { s.set("pen", QJsonObject{{"color", "#e5484d"}, {"width", 18}}); s.set("renderFolder", "C:/Users/Public/Videos"); }
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.open();
        w.resize(1366, folder.isEmpty() ? 768 : 720);
        QTest::qWait(150);
        if (folder.isEmpty()) work(w, s, temp.path()); else photos(w, s, folder, temp.path());
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Гайд в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
