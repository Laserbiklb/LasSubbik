// Окно «Рендер» в настоящей программе: списки, пресеты, проверки имени и папки, память, сам рендер процессором.
#include "app.h"
#include "mainwindow.h"
#include "take.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QTemporaryDir>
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
    CHECK(w.renderButton()->isEnabled());

    w.importFiles({dir + "/ролик.mp4"});
    CHECK(until([&] { return !w.player().empty(); }));
    {
        // Убрали все клипы: рендерить нечего
        Project none = w.workspace().whole();
        std::vector<Id> all;
        none.each<Clip>([&](const Clip &c) { all.push_back(c.id); });
        for (const Id &id : all) none.eraseObject(Kind::Clip, id);
        w.workspace().editWhole(none, "Пусто");
        CHECK(!open() && toasts().contains("Сначала добавьте видео."));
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
    CHECK(z->startButton()->isEnabled() && z->makerBox()->current() == 0 && z->note().isEmpty());
    CHECK(pick(z->presetItems(), "YouTube 1080p") && z->presetBox()->shown() == "YouTube 1080p");
    CHECK(z->setup().quality == RenderQuality::High && z->setup().norm == RenderNorm::Net && z->sizeBox()->shown() == "1920×1080" && z->extra() == "−14 LUFS");
    shot(z, "Рендер");
    const int low = z->body().height();
    click(z->moreButton());
    CHECK(!z->boxBox()->isHidden() && z->moreButton()->text() == "Скрыть редкое" && z->extra().isEmpty() && z->body().height() == low + 249 && s.value("renderMore").toBool());
    CHECK(z->boxBox()->shown() == "MP4" && z->codecBox()->shown() == "H.264" && z->fpsBox()->shown() == "Как в проекте, 30" && z->soundBox()->shown() == "AAC 320 кбит/с" && z->normBox()->shown() == "Соцсети, −14");
    CHECK(z->check(0)->isChecked() && !z->check(1)->isEnabled() && !z->check(3)->isEnabled() && z->check(4)->isEnabled());
    CHECK(!z->makerBox()->itemEnabled(1) && z->check(1)->toolTip().startsWith("10 бит умеют"));
    shot(z, "Рендер-ещё");

    // Что с чем сочетается
    CHECK(pick(z->codecItems(), "H.265") && z->check(1)->isEnabled() && z->presetBox()->shown() == "Свои настройки");
    click(z->check(1));
    CHECK(z->setup().ten);
    CHECK(pick(z->codecItems(), "AV1") && z->setup().cpu && z->makerBox()->current() == 1 && z->makerBox()->toolTip().contains("не записывает AV1"));
    CHECK(pick(z->codecItems(), "H.264") && !z->setup().ten && !z->setup().cpu);          // желание «Видеокарта» помнится
    z->boxBox()->setCurrent(1);
    CHECK(gray(z->codecItems(), "ProRes 422"));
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
    CHECK(until([&] { return !z; }) && w.tasks().list().any(TaskGroup::Render));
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
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        w.powerOff = [] { std::printf("[НЕТ] выключение не ждали\n"); ++failed; return false; };
        work(w, s, dir);
        if (!w.tasks().list().size()) goes(w, dir);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Окно «Рендер»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
