// Окно «Рендер» в настоящей программе: списки, пресеты, проверки имени и папки, память, сам рендер процессором.
#include "app.h"
#include "collect.h"
#include "library.h"
#include "decor.h"
#include "mainwindow.h"
#include "take.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QTemporaryDir>
#include <QImage>
#include <QTest>
#include <atomic>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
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
static bool pick(const QList<MenuItem> &l, const QString &text) { for (const MenuItem &m : l) if (m.text == text && m.enabled && m.run) { m.run(); return true; } return false; }
static bool gray(const QList<MenuItem> &l, const QString &text) { for (const MenuItem &m : l) if (m.text == text) return !m.enabled && !m.hint.isEmpty(); return false; }
static void click(QWidget *b) { QTest::mouseClick(b, Qt::LeftButton); QTest::qWait(20); }
static void shot(RenderWindow *z, const char *name) { QTest::qWait(60); if (!shots.isEmpty()) z->grab(z->body()).save(shots + "/" + QString::fromUtf8(name) + ".png"); }
static NameDialog *asked() { return dynamic_cast<NameDialog *>(QApplication::activeModalWidget()); }
static Question *question() { return dynamic_cast<Question *>(QApplication::activeModalWidget()); }

static void work(MainWindow &w, Settings &s, const QString &dir) {
    using namespace core;
    const auto toasts = [&] { QStringList r; for (const auto &m : w.messages().center().history()) r << QString::fromStdU32String(m.title); return r; };
    const auto open = [&] { w.commands().trigger("render"); QTest::qWait(60); return w.renderWindow(); };
    CHECK(!open() && toasts().isEmpty());          // проекта ещё нет
    CHECK(!w.renderButton()->isEnabled());                     // рендерить ещё нечего

    w.importFiles({dir + "/ролик.mp4"});
    CHECK(until([&] { return !w.player().empty(); }));
    {
        // Убрали все клипы: рендерить нечего
        Project none = w.workspace().whole();
        std::vector<Id> all;
        none.each<Clip>([&](const Clip &c) { all.push_back(c.id); });
        for (const Id &id : all) none.eraseObject(Kind::Clip, id);
        w.workspace().editWhole(none, "Пусто");
        CHECK(!w.commands().item("render").enabled && !open());
        w.commands().trigger("undo");
        CHECK(until([&] { return !w.player().empty(); }));
    }
    click(w.renderButton());
    QPointer<RenderWindow> z = w.renderWindow();
    CHECK(z && z->isVisible());
    if (!z) return;
    // Первый раз: как в проекте, MP4, H.264, обычное качество; имя — по первому видео, папка — его же
    CHECK(z->presetBox()->shown() == "Свои настройки" && z->sizeBox()->shown() == "Как в проекте (1920×1080)" && z->qualityBox()->current() == 1);
    CHECK(z->nameField()->text() == "ролик_ru" && QDir::fromNativeSeparators(z->folderField()->text()) == QDir(dir).path());
    CHECK(z->nameField()->hasFocus() && z->nameField()->selectedText() == "ролик_ru");
    CHECK(z->partCheck()->isHidden() && z->length() == "0:02" && z->size().startsWith("около ") && z->time().contains("первая прикидка"));
    CHECK(z->boxBox()->isHidden() && z->moreButton()->text() == "Ещё" && z->extra().isEmpty());

    // Видеокарта как у Дмитрия: снимки — на листы макета
    RenderCan card;
    card.maker = RenderMaker::Nvenc;
    card.h264 = {true, false, 4096};
    card.h265 = {true, true, 8192};
    CHECK(until([&] { return !z->startButton()->isEnabled() || z->time().size(); }));
    QTest::qWait(1500);                            // настоящая проверка видеокарты успела ответить
    z->setCan(card);
    CHECK(z->startButton()->isEnabled() && z->makerBox()->current() == 0 && until([&] { return z->note() == "Картинка не менялась — видео возьмётся из исходника без потери качества."; }));
    CHECK(pick(z->presetItems(), "YouTube 1080p") && z->presetBox()->shown() == "YouTube 1080p");
    CHECK(z->setup().quality == RenderQuality::High && z->setup().norm == RenderNorm::Net && z->sizeBox()->shown() == "1920×1080" && z->extra() == "−14 LUFS");
    shot(z, "Рендер");
    QTest::qWait(100);                             // проверка исходника дописала строку: высота установилась
    const int low = z->body().height();
    click(z->moreButton());
    CHECK(!z->boxBox()->isHidden() && z->moreButton()->text() == "Скрыть редкое" && z->extra().isEmpty() && s.value("renderMore").toBool());
    CHECK(until([&] { return z->body().height() == low + 249 || (z->body().height() > low && z->body().height() + 60 >= z->screen()->availableGeometry().height()); }, 3000));      // на низком экране — сколько помещается
    CHECK(z->boxBox()->shown() == "MP4" && z->codecBox()->shown() == "H.264" && z->fpsBox()->shown() == "Как в проекте, 30" && z->soundBox()->shown() == "AAC 320 кбит/с" && z->normBox()->shown() == "Соцсети, −14");
    CHECK(z->check(0)->isChecked() && !z->check(1)->isEnabled() && !z->check(3)->isEnabled() && z->check(4)->isEnabled());
    CHECK(z->makerBox()->itemEnabled(0) && z->makerBox()->itemEnabled(1) && z->check(1)->toolTip().startsWith("10 бит умеют"));
    shot(z, "Рендер-ещё");

    // Что с чем сочетается
    CHECK(pick(z->codecItems(), "H.265") && z->check(1)->isEnabled() && z->presetBox()->shown() == "Свои настройки");
    click(z->check(1));
    CHECK(z->setup().ten);
    CHECK(pick(z->codecItems(), "AV1") && z->setup().cpu && z->makerBox()->current() == 1 && z->makerBox()->toolTip().contains("не записывает AV1"));
    CHECK(pick(z->codecItems(), "H.264") && !z->setup().ten && !z->setup().cpu);          // желание «Видеокарта» помнится
    z->boxBox()->setCurrent(1);
    CHECK(pick(z->codecItems(), "ProRes 422") && z->setup().cpu && !z->makerBox()->isEnabled() && !z->check(3)->isEnabled());
    CHECK(pick(z->codecItems(), "ProRes 4444") && z->check(3)->isEnabled() && !z->check(2)->isEnabled());
    click(z->check(3));
    CHECK(z->setup().clear && z->setup().ten);
    click(z->check(3));
    CHECK(!z->setup().clear);
    z->boxBox()->setCurrent(3);
    CHECK(z->codecBox()->shown() == "VP9" && z->soundBox()->shown() == "Opus 256 кбит/с" && !z->makerBox()->isEnabled() && z->startButton()->isEnabled());
    z->boxBox()->setCurrent(0);
    CHECK(z->codecBox()->shown() == "H.264" && z->soundBox()->shown() == "AAC 320 кбит/с");
    CHECK(pick(z->presetItems(), "TikTok / Shorts") && z->note() == "Картинка 1080×608, по краям чёрные поля.");
    shot(z, "Рендер-поля");
    CHECK(pick(z->sizeItems(), "2160p (4K)") && z->note() == "Больше, чем проект: резче картинка не станет.");
    click(z->check(0));
    CHECK(z->note().endsWith("Без субтитров.") && !z->setup().subs);
    click(z->check(0));

    // Свои пресеты
    CHECK(pick(z->presetItems(), "Telegram") && z->presetBox()->shown() == "Telegram" && !z->setsItems()[1].enabled && !z->setsItems()[2].enabled);
    z->fpsBox()->setCurrent(4);
    CHECK(z->presetBox()->shown() == "Свои настройки" && z->setup().fpsNum == 50);
    const auto name = [&](int item, const QString &text) {
        z->setsItems()[item].run();
        QTest::qWait(30);
        NameDialog *n = asked();
        CHECK(n);
        if (!n) return;
        n->field()->setText(text);
        click(n->okButton());
    };
    name(0, "YouTube 4k");
    CHECK(question() && question()->text().startsWith("Так называется встроенный пресет"));
    if (question()) click(question()->buttons().last());
    CHECK(s.value("renderPresets").toArray().isEmpty());
    name(0, "Для Маши");
    CHECK(z->presetBox()->shown() == "Для Маши" && s.value("renderPresets").toArray().size() == 1 && z->presetItems().size() == 6);
    z->fpsBox()->setCurrent(5);
    name(0, "для маши");
    CHECK(question() && question()->title() == "Пресет «для маши» уже есть. Заменить?");
    if (question()) click(question()->buttons().last());
    CHECK(s.value("renderPresets").toArray().size() == 1 && z->presetBox()->shown() == "для маши");
    name(1, "Быстрый");
    CHECK(z->presetBox()->shown() == "Быстрый" && s.value("renderPresets").toArray()[0].toObject()["name"].toString() == "Быстрый");
    CHECK(pick(z->presetItems(), "Telegram") && z->setup().fpsNum == 0 && pick(z->presetItems(), "Быстрый") && z->setup().fpsNum == 60);
    z->setsItems()[2].run();
    QTest::qWait(30);
    CHECK(question() && question()->title() == "Удалить пресет «Быстрый»?");
    if (question()) click(question()->buttons().last());
    CHECK(s.value("renderPresets").toArray().isEmpty() && z->presetBox()->shown() == "Свои настройки" && z->setup().fpsNum == 60);
    z->fpsBox()->setCurrent(0);
    CHECK(z->isVisible());
    QTest::keyClick(z, Qt::Key_Escape);
    QTest::qWait(30);
    CHECK(!z);
    CHECK(!s.value("render").isObject());          // не начали — не запомнилось

    // Отрезок
    Project p = w.workspace().whole();
    ProjectSettings set = *p.settings();
    set.rangeIn = kFlicks / 2;
    set.rangeOut = kFlicks * 3 / 2;
    p.put(set);
    w.workspace().editWhole(p, "Отрезок");
    z = open();
    CHECK(z && !z->partCheck()->isHidden() && z->partCheck()->isChecked() && z->nameField()->text() == "ролик_ru_отрезок" && z->length() == "0:01");
    if (!z) return;
    z->setCan(card);
    shot(z, "Рендер-отрезок");
    click(z->partCheck());
    CHECK(z->nameField()->text() == "ролик_ru" && z->length() == "0:02");
    click(z->partCheck());

    // Проверки перед началом: причина — строкой, окно открыто
    const auto refused = [&](const QString &n, const QString &folder, const QString &why) {
        z->nameField()->setText(n);
        z->folderField()->setText(folder);
        click(z->startButton());
        const bool ok = until([&] { return z && z->note() == why; }, 5000);
        if (!ok) std::printf("   вместо «%s»: «%s»\n", qPrintable(why), z ? qPrintable(z->note()) : "окно закрылось");
        return ok && z->isVisible();
    };
    z->boxBox()->setCurrent(3);
    z->normBox()->setCurrent(0);
    pick(z->sizeItems(), "720p");
    CHECK(refused("", dir, "Введите название."));
    CHECK(refused("проба", dir + "/нет", "Такой папки нет. Выберите папку кнопкой «Обзор»."));
    CHECK(refused(QString(250, u'я'), dir, "Слишком длинное название или путь."));
    shot(z, "Рендер-ошибка");
    z->boxBox()->setCurrent(0);
    CHECK(refused("ролик", dir, "Этот файл используется в проекте. Выберите другое название."));
    z->boxBox()->setCurrent(3);
    w.pickRender = [&](const QString &) { return dir + "/готовое"; };
    QTest::keyClick(z, Qt::Key_Tab);
    for (QWidget *x : z->findChildren<QWidget *>()) if (auto *b = dynamic_cast<Button *>(x); b && b->text() == "Обзор") click(b);
    CHECK(QDir::fromNativeSeparators(z->folderField()->text()) == dir + "/готовое" && z->note().isEmpty());

    // Такой файл уже есть: вопрос, «Отмена» возвращает в окно
    z->nameField()->setText("проба_отрезок");
    click(z->startButton());
    CHECK(until([&] { return w.renderQuestion(); }) && w.renderQuestion()->title() == "Файл проба_отрезок.webm уже есть. Заменить?");
    if (w.renderQuestion()) click(w.renderQuestion()->buttons().first());
    CHECK(z && z->isVisible() && w.tasks().list().size() == 0);
    QFile was(dir + "/готовое/проба_отрезок.webm");
    CHECK(was.size() == 10);
    QStringList opened, showed;
    w.openFile = [&](const QString &f) { opened << f; };
    w.showFile = [&](const QString &f) { showed << f; };
    click(z->startButton());
    CHECK(until([&] { return w.renderQuestion(); }));
    if (w.renderQuestion()) click(w.renderQuestion()->buttons().last());
    CHECK(until([&] { return !z; }) && until([&] { return w.tasks().list().any(TaskGroup::Render); }));     // сначала в стороне смотрятся файлы
    CHECK(until([&] { return w.tasks().list().size() == 0; }, 60000));
    CHECK(until([&] { return toasts().contains("Видео готово"); }));
    if (!toasts().contains("Видео готово"))
        for (const auto &m : w.messages().center().history()) std::printf("   %s | %s\n", qPrintable(QString::fromStdU32String(m.title)), qPrintable(QString::fromStdU32String(m.text)));
    CHECK(was.size() > 1000 && QDir(dir + "/готовое").entryList(QDir::Files).size() == 1);
    for (const auto &m : w.messages().center().history())
        if (QString::fromStdU32String(m.title) == "Видео готово") CHECK(QString::fromStdU32String(m.text).startsWith("проба_отрезок.webm\n") && QString::fromStdU32String(m.text).contains(", заняло ") && m.actions.size() == 2 && m.sticky && m.card);
    CHECK(s.value("renderLessons").toObject()["size"].toObject().size() == 1);

    // Помнится: настройки и папка — программе, имя — проекту
    z = open();
    CHECK(z);
    if (!z) return;
    CHECK(z->setup().box == RenderBox::WebM && z->setup().size == RenderSize::P720 && z->nameField()->text() == "проба_отрезок" && QDir::fromNativeSeparators(z->folderField()->text()) == dir + "/готовое");
    CHECK(!z->boxBox()->isHidden());               // «Ещё» так и открыто
    z->close();
    QTest::qWait(30);
    CHECK(w.workspace().placeNow()["render"].toObject()["name"].toString() == "проба");
    const QJsonObject place = w.workspace().placeNow();
    CHECK(!place["render"].toObject().contains("clear"));
    // Задача, запущенная рукой, закрывает кнопку
    TaskSpec hand;
    hand.kind = "one";
    hand.text.name = "Проверка";
    hand.window = false;
    hand.work = [](TaskControl &c) { while (!c.stopped()) std::this_thread::sleep_for(std::chrono::milliseconds(5)); };
    const int id = w.tasks().start(hand);
    CHECK(!w.renderButton()->isEnabled() && w.renderButton()->toolTip() == "Рендер будет доступен, когда закончится «Проверка»");
    CHECK(!open() && toasts().contains("Рендер будет доступен, когда закончится «Проверка»"));
    w.tasks().stop(id);
    CHECK(until([&] { return w.renderButton()->isEnabled(); }));
}

// Ход, остановка, итог, ошибка и выключение. Сам рендер подставной: стоит на 43 % сколько нужно
static void goes(MainWindow &w, const QString &dir) {
    using namespace core;
    enum Mode { Hold, Good, Bad };
    struct Fake { std::atomic<int> mode{0}, runs{0}; std::atomic<bool> plugin{false}; };
    auto fake = std::make_shared<Fake>();
    int offs = 0;
    w.powerOff = [&] { ++offs; return true; };
    w.renderWith = [fake](const render::TakeJob &j, std::stop_token stop) {
        ++fake->runs;
        const auto nap = [] { std::this_thread::sleep_for(std::chrono::milliseconds(5)); };
        render::TakeResult r;
        render::TakeNow n;
        n.all = 2520;
        n.sound = sound::Doing::Plugin;
        j.progress(n);
        while (fake->plugin && !stop.stop_requested()) nap();
        n.step = render::TakeStep::Film;
        n.done = 1084;
        n.percent = 43;
        j.progress(n);
        while (fake->mode == Hold && !stop.stop_requested()) nap();
        r.seconds = 44;
        r.filmed = 40;
        if (stop.stop_requested()) { r.fail = render::TakeFail::Stopped; return r; }
        r.file = j.to;
        if (fake->mode == Bad) { r.fail = render::TakeFail::Full; r.film.encoder = "h264_nvenc"; return r; }
        QFile f(QString::fromStdWString(j.to.wstring()));
        if (f.open(QIODevice::WriteOnly)) f.resize(84000000);
        return r;
    };
    const auto task = [&] { for (const Task *t : w.tasks().list().ordered()) if (t->group == TaskGroup::Render) return t->id; return 0; };
    const auto start = [&](Mode m, bool off = false) {
        fake->mode = m;
        w.commands().trigger("render");
        QTest::qWait(60);
        QPointer<RenderWindow> z = w.renderWindow();
        CHECK(z);
        if (!z) return;
        CHECK(z->check(4)->isEnabled() && !z->check(4)->isChecked());              // «Выключить» не помнится
        if (off) click(z->check(4));
        z->nameField()->setText("интервью_ru");
        z->folderField()->setText(dir + "/готовое");
        const int was = fake->runs;
        click(z->startButton());
        CHECK(until([&] { return fake->runs > was || w.renderQuestion(); }));
        if (w.renderQuestion() && fake->runs == was) click(w.renderQuestion()->buttons().last());
        CHECK(until([&] { return fake->runs > was; }));
    };
    const auto idle = [&] { return until([&] { return !task() && w.renderButton()->text() == "Рендер"; }); };
    const auto snap = [&](QWidget *x, const char *name) { if (!shots.isEmpty()) x->grab().save(shots + "/" + QString::fromUtf8(name) + ".png"); };
    const auto last = [&] { const auto &h = w.messages().center().history(); return h.empty() ? Message{} : h.front(); };
    const QString file = "интервью_ru.webm";

    // Пока готовится звук — процентов нет, только чем занят
    fake->plugin = true;
    start(Hold);
    const int id = task();
    CHECK(until([&] { return w.tasks().windowOf(id); }, 4000));
    TaskWindow *t = w.tasks().windowOf(id);
    if (!t) return;
    CHECK(w.tasks().doing(id) == "Загружаю плагин…" && w.taskbar().state() == Taskbar::Unknown);
    CHECK(w.workspace().session().dataHeld());
    fake->plugin = false;
    CHECK(until([&] { return w.renderButton()->text() == "43 %"; }));
    CHECK(w.renderButton()->isEnabled() && qAbs(w.renderButton()->part() - .43) < .001);
    CHECK(until([&] { return w.taskbar().state() == Taskbar::Going; }) && w.taskbar().percent() == 43);
    CHECK(w.tasks().windowTitle(id) == file && w.tasks().doing(id) == "Кадр 1084 из 2520");
    CHECK(t->check() && !t->check()->isChecked() && t->check()->text() == "Выключить компьютер в конце");
    QTest::qWait(100);
    snap(t, "Ход-окно");
    snap(w.renderButton(), "Ход-кнопка");
    // «Можно работать дальше»: пробел из окна хода включает и останавливает просмотр
    QTest::keyClick(t, Qt::Key_Space);
    CHECK(until([&] { return w.player().playing(); }));
    QTest::keyClick(t, Qt::Key_Space);
    CHECK(until([&] { return !w.player().playing(); }));
    // Свернули — ход внизу; кнопка наверху возвращает окно, галочка на месте
    click(t->check());
    click(t->minButton());
    CHECK(until([&] { return !w.tasks().windowOf(id); }) && w.tasks().inStrip().contains(id));
    snap(&w, "Ход-свёрнут");
    click(w.renderButton());
    CHECK(until([&] { return w.tasks().windowOf(id); }) && w.tasks().windowOf(id)->check()->isChecked());
    // Ждёт ответа — жёлтая; «Продолжить» ничего не прерывает
    bool left = false;
    w.tasks().askBusy(Leaving::Close, [&] { left = true; });
    CHECK(w.tasks().question() && w.tasks().question()->title().contains("43"));
    CHECK(until([&] { return w.taskbar().state() == Taskbar::Waits; }));
    if (w.tasks().question()) click(w.tasks().question()->buttons().last());
    CHECK(until([&] { return w.taskbar().state() == Taskbar::Going; }) && task() == id && !left);
    // Идёт меньше минуты: «Остановить» — сразу, без вопроса и без выключения
    w.tasks().askStop(id);
    CHECK(!w.tasks().question() && idle());
    CHECK(QString::fromStdU32String(last().title).startsWith("Рендер остановлен") && w.taskbar().state() == Taskbar::None);
    CHECK(!w.workspace().session().dataHeld() && !w.offWindow() && !offs && w.renderButton()->part() < 0);

    // Ошибка: причина, «Повторить» с тем же снимком и той же галочкой
    start(Bad, true);
    CHECK(until([&] { return w.renderQuestion() && w.renderQuestion()->isVisible() && !task(); }));
    Question *q = w.renderQuestion();
    if (!q) return;
    CHECK(q->title().contains(file) && q->text().contains("кончилось место") && q->buttons().size() == 2 && q->leftButton() && q->leftButton()->text() == "Отправить отчёт");
    CHECK(w.taskbar().state() == Taskbar::Failed && w.workspace().session().dataHeld() && !w.offWindow() && !offs);
    snap(q, "Рендер-сбой");
    fake->mode = Good;
    const int was = fake->runs;
    click(q->buttons().last());
    CHECK(until([&] { return fake->runs == was + 1; }) && idle());
    CHECK(QString::fromStdU32String(last().title) == "Видео готово" && QString::fromStdU32String(last().text) == file + "\n84 МБ, заняло 44 с");
    CHECK(until([&] { return w.offWindow(); }));
    if (!w.offWindow()) return;
    CHECK(w.offWindow()->windowTitle() == "Видео готово" && w.offWindow()->text() == "Компьютер выключится через 60 с.");
    snap(w.offWindow(), "Выключение");
    CHECK(until([&] { return w.offWindow() && w.offWindow()->left() < 60; }));
    click(w.offWindow()->stayButton());
    QTest::qWait(1200);
    CHECK(!w.offWindow() && !offs);
    // Место с листа: 16 справа, 38 от низа. Выше стоит карточка настоящего рендера
    QWidget *card = nullptr;
    QRect at;
    for (QWidget *x : w.messages().toastWindows()) {
        const QRect b = static_cast<Popup *>(x)->body().translated(w.mapFromGlobal(x->mapToGlobal(QPoint())));
        std::printf("   плашка %dx%d, справа %d, снизу %d\n", b.width(), b.height(), w.width() - b.right() - 1, w.height() - b.bottom() - 1);
        if (!card || b.bottom() > at.bottom()) { card = x; at = b; }
    }
    CHECK(card && at.width() == 372 && w.width() - at.right() - 1 == 16 && w.height() - at.bottom() - 1 == 38);
    if (card) snap(card, "Видео-готово");
    snap(&w, "Итог-окно");

    // Другая задача ещё идёт — выключение ждёт её, потом отсчёт до конца
    w.offSeconds = 1;
    start(Hold, true);
    TaskSpec hand;
    hand.kind = "one";
    hand.text.name = "Проверка";
    hand.window = false;
    hand.work = [](TaskControl &c) { while (!c.stopped()) std::this_thread::sleep_for(std::chrono::milliseconds(5)); };
    const int other = w.tasks().start(hand);
    fake->mode = Good;
    CHECK(until([&] { return !task(); }));
    QTest::qWait(800);
    CHECK(!w.offWindow() && !offs && QString::fromStdU32String(last().title).startsWith("Компьютер выключится, когда"));
    w.tasks().stop(other);
    CHECK(until([&] { return w.offWindow(); }) && until([&] { return offs == 1; }));
    QTest::qWait(1200);
    CHECK(offs == 1 && !w.offWindow());

    // Папку убрали, пока висела ошибка
    QDir().mkpath(dir + "/уйдёт");
    fake->mode = Bad;
    w.commands().trigger("render");
    QTest::qWait(60);
    if (RenderWindow *z = w.renderWindow()) { z->nameField()->setText("ещё"); z->folderField()->setText(dir + "/уйдёт"); click(z->startButton()); }
    CHECK(until([&] { return w.renderQuestion() && !task(); }));
    QDir(dir + "/уйдёт").removeRecursively();
    if (w.renderQuestion()) { QPointer<Question> old = w.renderQuestion(); click(old->buttons().last()); CHECK(until([&] { return w.renderQuestion() && w.renderQuestion() != old; })); }
    if (w.renderQuestion()) { CHECK(w.renderQuestion()->text() == "Папки, куда сохранялось видео, больше нет."); click(w.renderQuestion()->buttons().first()); }
    QTest::qWait(50);
    CHECK(w.taskbar().state() == Taskbar::None && !w.workspace().session().dataHeld());
    w.renderWith = {};
}

// «Перед рендером»: всё в одном окне, «Найти файлы…», согласие один раз, запуск после скачивания
static void before(MainWindow &w, const QString &dir) {
    using namespace core;
    struct Fake { std::atomic<int> runs{0}, said{0}; std::string late; std::mutex lock; };
    auto fake = std::make_shared<Fake>();
    w.renderWith = [fake](const render::TakeJob &j, std::stop_token stop) {
        render::TakeResult r;
        std::string late;
        { std::lock_guard g(fake->lock); late = fake->late; }
        ++fake->runs;
        r.sounded = true;
        r.seconds = 3;
        if (!late.empty()) {
            const bool yes = j.agree && j.agree({late}, stop);
            fake->said = yes ? 1 : -1;
            if (!yes) { r.fail = render::TakeFail::Stopped; return r; }
            r.sound.without = {late};
        }
        r.file = j.to;
        QFile f(QString::fromStdWString(j.to.wstring()));
        if (f.open(QIODevice::WriteOnly)) f.resize(1000000);
        return r;
    };
    const auto last = [&] { const auto &h = w.messages().center().history(); return h.empty() ? Message{} : h.front(); };
    const auto idle = [&] { return until([&] { return !w.tasks().list().any(TaskGroup::Render); }); };
    const auto press = [&](const QString &name) {
        w.commands().trigger("render");
        QTest::qWait(60);
        QPointer<RenderWindow> z = w.renderWindow();
        CHECK(z);
        if (!z) return;
        z->nameField()->setText(name);
        z->folderField()->setText(dir + "/готовое");
        click(z->startButton());
        CHECK(until([&] { return !z || w.renderQuestion(); }));
        if (z && w.renderQuestion()) { click(w.renderQuestion()->buttons().last()); CHECK(until([&] { return !z; })); }
    };
    const auto shown = [&] { return until([&] { return w.beforeWindow() && w.beforeWindow()->isVisible(); }); };
    const auto edit = [&](const char *title, const std::function<void(Project &)> &f) { Project p = w.workspace().whole(); f(p); w.workspace().editWhole(p, title); };

    // Нет видео, плагина и шрифта
    QDir().mkpath(dir + "/другое");
    CHECK(QFile::copy(dir + "/ролик.mp4", dir + "/другое/интервью-2.mp4"));
    edit("Не хватает", [&](Project &p) {
        ProjectSettings s = *p.settings();
        s.rangeIn = s.rangeOut = 0;
        p.put(s);
        Media m;
        m.id = Id::make();
        m.path = (dir + "/нет/интервью-2.mp4").toStdString();
        m.duration = 2 * kFlicks;
        p.put(m);
        std::shared_ptr<const Clip> first;
        p.each<Clip>([&](const Clip &c) { if (const auto t = p.get<Track>(c.track); t && t->type == int(TrackType::Video) && !first) first = p.get<Clip>(c.id); });
        CHECK(first);
        if (!first) return;
        Clip c = *first;
        c.id = Id::make();
        c.link = c.group = {};
        c.media = m.id;
        c.track = addTrack(p, TrackType::Video, "Видео 3");
        p.put(c);
        bool done = false;
        p.each<Clip>([&](const Clip &x) {
            const auto t = p.get<Track>(x.track);
            if (done || !t || t->type != int(TrackType::Audio)) return;
            done = true;
            Track v = *t;
            v.name = "Голос";
            PluginUse u;
            u.cid = "00000000000000000000000000000001";
            u.name = "Reverb Pro";
            addPlugin(v.sounds, u);
            p.put(v);
        });
        CHECK(done);
        Cue q;
        q.id = Id::make();
        q.track = addTrack(p, TrackType::Subs, "Субтитры");
        q.end = kFlicks;
        q.text = "раз";
        CueStyle st;
        st.face = "Нет такого шрифта";
        q.style = toJson(st);
        p.put(q);
    });
    press("перед");
    CHECK(shown());
    BeforeWindow *b = w.beforeWindow();
    if (!b) return;
    CHECK(b->rows().size() == 3 && fake->runs == 0);
    for (const auto &r : b->rows()) std::printf("   %s | %s\n", qPrintable(r.title), qPrintable(r.text));
    if (b->rows().size() == 3) {
        CHECK(b->rows()[0].title == "Не нашлось видео: интервью-2.mp4" && b->rows()[0].text == "На его месте будут чёрный кадр и тишина" && b->findButton());
        CHECK(b->rows()[1].title == "Нет плагина: Reverb Pro" && b->rows()[1].text == "Голос будет без этого эффекта");
        CHECK(b->rows()[2].title == "Нет шрифта: Нет такого шрифта" && b->rows()[2].text == "Вместо него будет Arial");
    }
    QTest::qWait(60);
    if (!shots.isEmpty()) b->grab(b->body()).save(shots + "/Перед-рендером.png");
    QTest::keyClick(b, Qt::Key_Return);            // Enter — «Отмена»
    QTest::qWait(150);
    CHECK(!w.beforeWindow() && fake->runs == 0 && !w.tasks().list().any(TaskGroup::Render));

    // Нашли файл — в списке его больше нет
    w.pickLostFolder = [&] { return dir + "/другое"; };
    press("перед");
    CHECK(shown());
    if (w.beforeWindow() && w.beforeWindow()->findButton()) click(w.beforeWindow()->findButton());
    CHECK(until([&] { return w.missingWindow() && w.missingWindow()->isVisible(); }));
    if (!w.missingWindow()) return;
    click(w.missingWindow()->searchButton());
    CHECK(until([&] { return w.missingWindow() && !w.missingWindow()->rows()[0].found.isEmpty(); }));
    if (w.missingWindow()) click(w.missingWindow()->restButton());
    CHECK(shown() && w.beforeWindow()->rows().size() == 2 && !w.beforeWindow()->findButton());
    if (!w.beforeWindow()) return;
    // Плагин, на который согласились, посреди рендера второй раз не спрашивается
    fake->late = "Reverb Pro";
    click(w.beforeWindow()->goButton());
    CHECK(until([&] { return fake->said == 1; }) && idle());
    CHECK(QString::fromStdU32String(last().title) == "Видео готово" && QString::fromStdU32String(last().text).contains("Без плагинов: Reverb Pro"));

    // Другой не загрузился уже в рендере: он ждёт ответа
    const auto late = [&](bool yes) {
        { std::lock_guard g(fake->lock); fake->late = "Поздний"; }
        fake->said = 0;
        press("перед");
        CHECK(shown());
        if (w.beforeWindow()) click(w.beforeWindow()->goButton());
        CHECK(until([&] { return w.renderQuestion() && w.renderQuestion()->isVisible(); }));
        CHECK(until([&] { return w.taskbar().state() == Taskbar::Waits; }) && fake->said == 0);
        if (!w.renderQuestion()) return;
        CHECK(w.renderQuestion()->title() == "Не загрузился плагин: Поздний");
        click(yes ? w.renderQuestion()->buttons().first() : w.renderQuestion()->buttons().last());
        CHECK(until([&] { return fake->said == (yes ? 1 : -1); }) && idle());
        CHECK(QString::fromStdU32String(last().title).startsWith(yes ? "Видео готово" : "Рендер остановлен"));
    };
    late(true);
    late(false);
    { std::lock_guard g(fake->lock); fake->late.clear(); }

    // Сначала надо скачать: рендер ждёт, потом идёт без прежних вопросов
    std::vector<Library::Wanted> wants;
    w.renderFetch = [&](const RenderOrder &, const Library::Wanted &x) { wants.push_back(x); return true; };
    int was = fake->runs;
    press("после");
    CHECK(shown());
    if (w.beforeWindow()) click(w.beforeWindow()->goButton());
    CHECK(until([&] { return wants.size() == 1; }) && fake->runs == was);
    if (wants.empty()) return;
    CHECK(wants[0].button == "Начать рендер");
    wants[0].run();
    CHECK(until([&] { return fake->runs == was + 1; }) && !w.beforeWindow() && idle());
    // Пока качалось, появилось новое: спрашивается только оно, а длина — нынешняя
    press("после");
    CHECK(shown());
    if (w.beforeWindow()) click(w.beforeWindow()->goButton());
    CHECK(until([&] { return wants.size() == 2; }));
    edit("Ещё шрифт", [&](Project &p) { std::shared_ptr<const Cue> q; p.each<Cue>([&](const Cue &c) { q = p.get<Cue>(c.id); }); Cue c = *q; c.id = Id::make(); c.start = c.end; c.end += kFlicks / 2; CueStyle st; st.face = "И этого нет"; c.style = toJson(st); p.put(c); });
    was = fake->runs;
    if (wants.size() == 2) wants[1].run();
    CHECK(shown() && w.beforeWindow()->rows().size() == 1 && w.beforeWindow()->rows()[0].title == "Нет шрифта: И этого нет" && fake->runs == was);
    if (w.beforeWindow()) click(w.beforeWindow()->cancelButton());
    // Новый «Начать рендер» заменяет прежний
    for (int i = 0; i < 2; ++i) { press("после"); CHECK(shown()); if (w.beforeWindow()) click(w.beforeWindow()->goButton()); CHECK(until([&] { return int(wants.size()) == 3 + i; })); }
    if (wants.size() < 4) return;
    wants[2].run();
    QTest::qWait(300);
    CHECK(fake->runs == was);
    // Папки больше нет — окно «Рендер» с причиной
    QDir(dir).rename("готовое", "унесли");
    wants[3].run();
    CHECK(until([&] { return w.renderWindow() && w.renderWindow()->note().startsWith("Такой папки нет"); }) && fake->runs == was);
    if (w.renderWindow()) { CHECK(w.renderWindow()->nameField()->text() == "после"); w.renderWindow()->close(); }
    QDir(dir).rename("унесли", "готовое");
    w.renderFetch = {};

    // Всё на месте: окна нет, предупреждения — плашками
    edit("Всё на месте", [&](Project &p) {
        std::vector<Id> cues;
        p.each<Cue>([&](const Cue &c) { cues.push_back(c.id); });
        for (const Id &id : cues) p.eraseObject(Kind::Cue, id);
        std::vector<Track> all;
        p.each<Track>([&](const Track &t) { if (!t.sounds.empty()) all.push_back(t); });
        for (Track &t : all) { t.sounds.clear(); t.solo = true; p.put(t); }
        Cover c;
        c.on = true;
        setCover(p, c);
    });
    was = fake->runs;
    press("чисто");
    CHECK(until([&] { return fake->runs == was + 1; }) && !w.beforeWindow() && idle());
    QStringList said;
    for (const auto &m : w.messages().center().history()) said << QString::fromStdU32String(m.title);
    CHECK(said.contains("Включено «только эта» — в ролик всё равно идут все дорожки со звуком.") && said.contains("Обложка включена, но картинка не выбрана — ролик будет без обложки."));
    w.renderWith = {};
}

// H.264 на процессоре: ffmpeg.exe скачивается, когда понадобился, а посреди рендера — по вопросу
// Ничего не менялось: видео берётся из исходника, и окно об этом говорит
static void copied(MainWindow &w, const QString &dir) {
    using namespace core;
    struct Fake { std::atomic<int> runs{0}; std::mutex lock; bool copied = false; };
    auto fake = std::make_shared<Fake>();
    w.renderWith = [fake](const render::TakeJob &j, std::stop_token stop) {
        const render::TakeResult r = render::takeAll(j, stop);
        { std::lock_guard g(fake->lock); fake->copied = r.copied; }
        ++fake->runs;
        return r;
    };
    const Project was = w.workspace().whole();
    Project p;
    ProjectSettings o = *was.settings();
    o.width = 1920; o.height = 1080; o.fpsNum = 30; o.fpsDen = 1; o.rangeIn = o.rangeOut = -1; o.mark = o.cover = {}; o.sounds = {};
    p.put(o);
    Track t; t.id = Id::make(); t.name = "Видео 1"; p.put(t);
    Media m; m.id = Id::make(); m.path = (dir + "/ролик.mp4").toStdString(); m.duration = 2 * kFlicks; p.put(m);
    Clip c; c.id = Id::make(); c.track = t.id; c.media = m.id; c.length = 2 * kFlicks; p.put(c);
    w.workspace().editWhole(p, "Ничего не менялось");
    w.commands().trigger("render");
    QTest::qWait(60);
    QPointer<RenderWindow> z = w.renderWindow();
    CHECK(z);
    if (!z) return;
    const QString note = "Картинка не менялась — видео возьмётся из исходника без потери качества.";
    const auto says = [&](bool yes) { return until([&] { return z->note().contains(note) == yes && (z->time() == "несколько секунд") == yes; }); };
    z->boxBox()->setCurrent(0);
    CHECK(pick(z->codecItems(), "H.264"));
    CHECK(pick(z->sizeItems(), "Как в проекте (1920×1080)"));
    z->qualityBox()->setCurrent(int(RenderQuality::Usual));
    CHECK(says(true) && z->size().contains("МБ"));
    shot(z, "Без-пересжатия");
    z->qualityBox()->setCurrent(int(RenderQuality::Small));
    CHECK(says(false));
    z->qualityBox()->setCurrent(int(RenderQuality::Usual));
    CHECK(says(true));
    // Процессор выбран, а ffmpeg.exe нет: качать его незачем
    z->makerBox()->setCurrent(1);
    CHECK(z->setup().cpu && says(true));
    z->nameField()->setText("из исходника");
    z->folderField()->setText(dir + "/готовое");
    click(z->startButton());
    CHECK(until([&] { return !z || w.renderQuestion(); }));
    if (z && w.renderQuestion()) { click(w.renderQuestion()->buttons().last()); CHECK(until([&] { return !z; })); }
    CHECK(until([&] { return fake->runs == 1; }, 20000) && until([&] { return !w.tasks().list().any(TaskGroup::Render); }));
    { std::lock_guard g(fake->lock); CHECK(fake->copied); }
    CHECK(!(w.library().asking() && w.library().asking()->isVisible()) && QFileInfo(dir + "/готовое/из исходника.mp4").size() > 100000);
    w.workspace().editWhole(was, "Как было");
    w.renderWith = {};
}

// «Сохранить кадр…»
static void frame(MainWindow &w, Settings &s, const QString &dir) {
    using namespace core;
    const auto last = [&] { const auto &h = w.messages().center().history(); return h.empty() ? Message{} : h.front(); };
    const auto said = [&](const QString &title) { return until([&] { return QString::fromStdU32String(last().title) == title; }, 15000); };
    const auto pick = w.pickFrame;
    QString offered, answer;
    w.pickFrame = [&](const QString &now) { offered = now; return answer; };
    s.set("frameFolder", QString());
    w.player().go(kFlicks, false);
    QTest::qWait(50);
    w.commands().trigger("save.frame");
    std::printf("   предложено: %s\n", qPrintable(offered));
    CHECK(offered.endsWith("/проект 00-01-000.png") && s.value("frameFolder").toString().isEmpty());        // отменили

    // Имя без «.png»; размер — проекта; папка помнится
    answer = dir + "/готовое/мой кадр";
    w.commands().trigger("save.frame");
    CHECK(said("Кадр сохранён: мой кадр.png"));
    const auto set = w.workspace().project().settings();
    const QImage i(dir + "/готовое/мой кадр.png");
    CHECK(i.width() == set->width && i.height() == set->height && !i.hasAlphaChannel() && s.value("frameFolder").toString() == dir + "/готовое");
    CHECK(last().actions.size() == 1);
    QTest::qWait(150);
    if (!shots.isEmpty()) w.grab().save(shots + "/Кадр-сохранён.png");
    w.commands().trigger("save.frame");            // такой уже есть
    CHECK(until([&] { return question(); }) && question()->title() == "Файл мой кадр.png уже есть. Заменить?");
    if (question()) click(question()->buttons().first());

    for (int k = 0; k < 60; ++k) {
        answer = dir + "/готовое/мой кадр"; w.commands().trigger("save.frame");
        if (until([&] { return question(); }, 3000)) click(question()->buttons().first());
        const auto had = w.messages().center().history().size();
        QElapsedTimer t; t.start();
        answer = dir + "/нет такой/кадр.png";
        offered.clear();
        const bool ran = w.commands().trigger("save.frame");
        const bool ok = until([&] { return QString::fromStdU32String(last().title) == "Не получилось сохранить кадр"; }, 60000);
        std::printf("ПРОБА %d: %lld мс, пошла %d, спросили %d, дождались %d, журнал %d -> %d, окно %d\n", k, t.elapsed(), int(ran), int(!offered.isEmpty()), int(ok), int(had), int(w.messages().center().history().size()), int(question() != nullptr));
        answer = dir + "/готовое/другой" + QString::number(k) + ".png"; w.commands().trigger("save.frame");
        until([&] { return QString::fromStdU32String(last().title).startsWith("Кадр сохранён: другой"); }, 60000);
    }
    // Не вышло: папки нет, файл проекта
    answer = dir + "/нет такой/кадр.png";
    w.commands().trigger("save.frame");
    const bool told = said("Не получилось сохранить кадр") && QString::fromStdU32String(last().text) == "Такой папки больше нет.";
    if (!told) for (const auto &m : w.messages().center().history()) std::printf("  в журнале: «%s»\n", qPrintable(QString::fromStdU32String(m.title)));
    if (!told) std::printf("[НЕТ] сказано: «%s» — «%s»\n", qPrintable(QString::fromStdU32String(last().title)), qPrintable(QString::fromStdU32String(last().text)));
    CHECK(told);
    answer = dir + "/готовое/второй.png";
    w.commands().trigger("save.frame");
    CHECK(said("Кадр сохранён: второй.png"));

    // Идёт задача, запущенная рукой
    TaskSpec hand;
    hand.kind = "one";
    hand.text.name = "Проверка";
    hand.window = false;
    hand.work = [](TaskControl &c) { while (!c.stopped()) std::this_thread::sleep_for(std::chrono::milliseconds(5)); };
    const int id = w.tasks().start(hand);
    offered.clear();
    w.commands().trigger("save.frame");
    CHECK(said("Идёт «Проверка»") && QString::fromStdU32String(last().text) == "Кадр можно взять, когда она закончится." && offered.isEmpty());
    w.tasks().stop(id);
    CHECK(until([&] { return !w.tasks().list().any(TaskGroup::Hand); }));

    // Правая кнопка по видео
    CHECK(w.player().frameMouse.menu(QPointF(5, 5), w.mapToGlobal(QPoint(500, 200))));
    QTest::qWait(80);
    Menu *m = nullptr;
    for (QWidget *x : QApplication::topLevelWidgets()) if (auto *y = dynamic_cast<Menu *>(x); y && y->isVisible()) m = y;
    CHECK(m);
    if (m) { if (!shots.isEmpty()) m->grab().save(shots + "/Меню-видео.png"); m->close(); }
    w.pickFrame = pick;
}

// Громкость добавленного файла: в ролике уже −14, а на таймлайне шаг ждёт — есть что повторить
static void fitted(MainWindow &w, const QString &dir) {
    using namespace core;
    const Id import = Id::make();
    auto shared = std::make_shared<std::atomic<bool>>(false);          // рендер знает о тех же измерениях, что и окно
    auto view = std::make_shared<std::atomic<bool>>(false);            // составные клипы разобраны
    w.renderWith = [import, shared, view](const render::TakeJob &j, std::stop_token) {
        *shared = j.fits != nullptr;
        *view = j.project.whole && !j.project.at;
        render::TakeResult r;
        r.sounded = true;
        r.fitted = {import};
        r.unfit = {"C:/звук/тихий.wav"};
        r.file = j.to;
        QFile f(QString::fromStdWString(j.to.wstring()));
        if (f.open(QIODevice::WriteOnly)) f.resize(1000);
        return r;
    };
    const Project was = w.workspace().whole();
    const auto &doc = w.workspace().session().doc;
    const auto press = [&](const QString &name) {
        w.commands().trigger("render");
        QTest::qWait(60);
        QPointer<RenderWindow> z = w.renderWindow();
        CHECK(z);
        if (!z) return QString();
        z->nameField()->setText(name);
        z->folderField()->setText(dir + "/готовое");
        z->makerBox()->setCurrent(0);
        click(z->startButton());
        CHECK(until([&] { return !z || w.renderQuestion(); }));
        if (z && w.renderQuestion()) { click(w.renderQuestion()->buttons().last()); CHECK(until([&] { return !z; })); }
        const auto text = [&]() -> QString {
            for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.text).startsWith(name)) return QString::fromStdU32String(m.text);
            return {};
        };
        CHECK(until([&] { return !text().isEmpty(); }, 15000));
        return text();
    };
    Project p;
    ProjectSettings o = *was.settings();
    o.rangeIn = o.rangeOut = -1; o.mark = o.cover = {}; o.sounds = {};
    p.put(o);
    Track t; t.id = Id::make(); t.type = int(TrackType::Audio); t.name = "Аудио 1"; p.put(t);
    Media m; m.id = Id::make(); m.type = int(MediaType::Audio); m.path = (dir + "/ролик.mp4").toStdString(); m.duration = 2 * kFlicks; p.put(m);
    Clip c; c.id = Id::make(); c.track = t.id; c.media = m.id; c.length = 2 * kFlicks; c.fit = import; p.put(c);
    w.workspace().editWhole(p, "Ждёт громкости");
    Project q = p;
    t.name = "Другое имя"; q.put(t);
    w.workspace().editWhole(q, "Имя дорожки");
    w.commands().trigger("undo");
    CHECK(doc.canRedo());
    const QString waits = "Громкость приведена к −14; на таймлайне она изменится после следующей правки.";
    QString text = press("ждёт");
    CHECK(*shared && text.contains(waits) && text.contains("Не удалось измерить громкость файла «тихий.wav»."));
    // Правка сделана — шаг встал сам, и говорить о нём нечего
    w.commands().trigger("redo");
    CHECK(until([&] { return doc.state().pos && doc.state().steps[doc.state().pos - 1]->title == "Громкость к −14"; }, 20000));
    text = press("встал");
    CHECK(!text.contains(waits) && text.contains("тихий.wav") && !*view);
    // Составной клип: рендер получает ролик, а не содержимое вперемешку, даже когда открыт сам составной
    const Compounded in = compound(w.workspace().project(), {c.id}, "Составной");
    CHECK(in.clip);
    w.workspace().editWhole(wholeOf(in.project), "Составной");
    w.workspace().openAt(w.workspace().project().get<Clip>(in.clip)->media);
    press("составной");
    CHECK(*view);
    w.workspace().openAt({});
    w.workspace().editWhole(was, "Как было");
    w.renderWith = {};
}

static void coder(MainWindow &w, const QString &dir) {
    using namespace core;
    struct Offline : Http { std::atomic<int> asked{0}; Reply get(const std::string &, std::uint64_t, std::uint64_t, const std::function<bool(const Reply &)> &, const Sink &, std::stop_token) override { ++asked; return {}; } };
    const auto net = std::make_shared<Offline>();
    w.library().http = net;                        // в сеть тест не ходит
    w.library().fetch.waits = {20, 20};
    struct Fake { std::atomic<int> runs{0}, said{0}; std::atomic<bool> ask{false}; std::mutex lock; std::filesystem::path had; bool cpu = false; };
    auto fake = std::make_shared<Fake>();
    w.renderWith = [fake](const render::TakeJob &j, std::stop_token stop) {
        render::TakeResult r;
        ++fake->runs;
        { std::lock_guard g(fake->lock); fake->had = j.coder; fake->cpu = j.setup.cpu; }
        if (fake->ask) {
            const auto got = j.fetch(stop);
            fake->said = !got ? -1 : got->empty() ? 2 : 1;
            r.fail = !got ? render::TakeFail::Stopped : got->empty() ? render::TakeFail::Encoder : render::TakeFail::None;
            if (r.fail != render::TakeFail::None) return r;
        }
        r.file = j.to;
        QFile f(QString::fromStdWString(j.to.wstring()));
        if (f.open(QIODevice::WriteOnly)) f.resize(1000);
        return r;
    };
    const auto idle = [&] { return until([&] { return !w.tasks().list().any(TaskGroup::Render); }); };
    const auto press = [&](bool cpu) {
        w.commands().trigger("render");
        QTest::qWait(60);
        QPointer<RenderWindow> z = w.renderWindow();
        CHECK(z);
        if (!z) return;
        z->boxBox()->setCurrent(0);
        CHECK(pick(z->codecItems(), "H.264"));
        z->makerBox()->setCurrent(cpu);
        CHECK(z->setup().cpu == cpu);
        z->nameField()->setText("процессор");
        z->folderField()->setText(dir + "/готовое");
        click(z->startButton());
        CHECK(until([&] { return !z || w.renderQuestion(); }));
        if (z && w.renderQuestion()) { click(w.renderQuestion()->buttons().last()); CHECK(until([&] { return !z; })); }
    };
    const int i = w.library().find("ffmpeg");
    CHECK(i >= 0);
    press(true);
    CHECK(until([&] { return w.library().asking() && w.library().asking()->isVisible(); }) && !fake->runs);
    if (!w.library().asking()) return;
    CHECK(w.library().asking()->title() == "Для кодирования процессором нужен FFmpeg" && w.library().asking()->yes()->text() == "Скачать 119 МБ");
    QTest::qWait(60);
    if (!shots.isEmpty()) w.library().asking()->grab(w.library().asking()->body()).save(shots + "/Нужен-FFmpeg.png");
    click(w.library().asking()->no());
    QTest::qWait(200);
    CHECK(!fake->runs && !net->asked && !w.tasks().list().any(TaskGroup::Render));

    // Видеокарта не смогла посреди рендера: отменить, не скачалось
    fake->ask = true;
    const auto asked = [&] { return until([&] { return w.renderQuestion() && w.renderQuestion()->isVisible(); }) && w.renderQuestion()->title() == "Видеокарта не смогла записать видео"; };
    press(false);
    CHECK(asked() && until([&] { return w.taskbar().state() == Taskbar::Waits; }) && fake->said == 0);
    if (!w.renderQuestion()) return;
    click(w.renderQuestion()->buttons().last());
    CHECK(until([&] { return fake->said == -1; }) && idle());
    fake->said = 0;
    press(false);
    CHECK(asked());
    if (!w.renderQuestion()) return;
    click(w.renderQuestion()->buttons().first());
    CHECK(until([&] { return fake->said == 2; }, 20000) && idle() && net->asked > 0);
    CHECK(until([&] { return w.renderQuestion() && w.renderQuestion()->isVisible(); }));       // «Не получилось записать», «Повторить»
    if (w.renderQuestion()) click(w.renderQuestion()->buttons().first());

    // Скачан: ничего не спрашивается, рендер знает, где он лежит
    fake->ask = false;
    CHECK(!w.library().folder(Library::Models).isEmpty());
    const auto exe = w.library().file(i, "ffmpeg.exe");
    std::filesystem::create_directories(exe.parent_path());
    CHECK(writeFile(exe, "это не программа") == Error::None);
    CHECK(writeFile(exe.parent_path() / "package.json", Json(Json::Object{{"version", w.library().models()[size_t(i)].version()}, {"files", Json::Array{Json::Object{{"name", "ffmpeg.exe"}, {"size", std::int64_t(std::filesystem::file_size(exe))}}}}}).dump()) == Error::None);
    w.library().refresh();
    CHECK(until([&] { return w.library().item(i).state == Library::State::Ready; }));
    const int was = fake->runs;
    press(true);
    CHECK(until([&] { return fake->runs == was + 1; }) && !w.library().asking() && idle());
    { std::lock_guard g(fake->lock); CHECK(fake->had == exe && fake->cpu); }
    w.renderWith = {};
}

int renderPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    const QString dir = temp.path() + "/видео";
    QDir().mkpath(dir + "/готовое");
    CHECK(make(dir, "-f lavfi -i testsrc2=s=1920x1080:r=30:d=2 -f lavfi -i sine=f=440:d=2:r=48000 -c:v libopenh264 -g 30 -pix_fmt yuv420p -c:a aac ролик.mp4"));
    { QFile f(dir + "/готовое/проба_отрезок.webm"); CHECK(f.open(QIODevice::WriteOnly)); f.write("старо"); }
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(temp.path() + "/set");
        s.set("serviceFolder", temp.path() + "/кэш");
        s.set("modelsFolder", temp.path() + "/модели");
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.renderCard = [] { core::RenderCan c; c.maker = core::RenderMaker::Nvenc; c.h264 = {true, false, 4096}; c.h265 = {true, true, 8192}; return c; };     // в облаке видеокарты нет
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        w.powerOff = [] { std::printf("[НЕТ] выключение не ждали\n"); ++failed; return false; };
        work(w, s, dir);
        if (!w.tasks().list().size()) frame(w, s, dir);
        if (!w.tasks().list().size()) fitted(w, dir);
        if (!w.tasks().list().size()) coder(w, dir);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Окно «Рендер»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
