// «Настройки»: все разделы, горячие клавиши, перенос в файл. Пятая часть window_tests, на своём невидимом рабочем столе.
#include "app.h"
#include "mainwindow.h"
#include "secret.h"
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); std::fflush(stdout); } } while (0)
static QString shots;
static void save(QWidget &w, const char *name) { if (!shots.isEmpty()) { w.grab(); QCoreApplication::processEvents(); w.grab().save(shots + "/" + name + ".png"); } }
template <class F> static bool until(F f, int ms = 8000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(10); } return true; }
static QByteArray bytes(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
static void put(const QString &p, const QByteArray &b) { QFile f(p); if (f.open(QIODevice::WriteOnly)) f.write(b); }
static void click(QWidget *w) { QTest::mouseClick(w, Qt::LeftButton); QTest::qWait(20); }
// Настоящее сообщение Windows: клавиши программы разбираются до Qt
static void press(QWidget *w, int vk) { PostMessageW(HWND(w->window()->winId()), WM_KEYDOWN, WPARAM(vk), 1); PostMessageW(HWND(w->window()->winId()), WM_KEYUP, WPARAM(vk), LPARAM(0xC0000001)); QTest::qWait(30); }
static core::Key key(const char *t) { return core::parseKey(t); }
static QStringList toasts(MainWindow &w) { QStringList r; for (const auto &m : w.messages().center().history()) r << QString::fromStdU32String(m.title); return r; }

// Файл настроек: копия, порча, занятость
static void file(const QString &root) {
    const QString d = root + "/file", p = d + "/settings.json", copy = d + "/settings.copy.json";
    {
        Settings s(d);
        CHECK(s.start() == Settings::Fresh);
        QStringList seen;
        QObject::connect(&s, &Settings::changed, &s, [&](const QString &k) { seen << k; });
        s.set("a", 1);
        s.set("a", 1);
        s.set("b", "два");
        s.remove("нет такого");
        CHECK(seen == (QStringList{"a", "b"}) && s.save() && bytes(p) == bytes(copy) && !bytes(p).isEmpty());
    }
    for (const QByteArray bad : {QByteArray("{\"a\": 1, \"b"), QByteArray(), QByteArray(3000, '\0'), QByteArray("[1,2]")}) {
        put(p, bad);
        Settings s(d);
        CHECK(s.start() == Settings::FromCopy && s.value("a").toInt() == 1 && s.value("b").toString() == "два");
        CHECK(bytes(p + ".bad") == bad && bytes(p) == bytes(copy));       // сразу записан заново
    }
    put(p, "{");
    put(copy, "{");
    { Settings s(d); CHECK(s.start() == Settings::Broken && s.value("a").isUndefined() && bytes(p + ".bad") == "{"); }
    // Файл на миг занят другой программой — настройки не теряются
    { Settings s(d); s.set("a", 7); }
    const HANDLE h = CreateFileW(QDir::toNativeSeparators(p).toStdWString().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    std::thread t([h] { Sleep(100); CloseHandle(h); });
    { Settings s(d); CHECK(s.start() == Settings::Read && s.value("a").toInt() == 7); }
    t.join();
    // Ключи — только зашифрованные; испорченный ключ — пустой
    {
        Settings s(d);
        CHECK(s.setSecret("groq", "gsk_test_4815162342") && s.secret("groq") == "gsk_test_4815162342" && s.secret("deepl").isEmpty());
        s.save();
        CHECK(!bytes(p).contains("4815162342") && !bytes(copy).contains("4815162342") && bytes(p).contains("serviceKeys"));
        CHECK(s.setSecret("groq", {}) && s.secret("groq").isEmpty());
        s.set("serviceKeys", QJsonObject{{"groq", "мусор"}});
        CHECK(s.secret("groq").isEmpty());
    }
    // Записать нельзя: прежний файл цел, правка не пропадает и запишется, когда станет можно
    {
        Settings s(d);
        s.set("a", 8);
        s.save();
        const QByteArray was = bytes(p);
        const HANDLE busy = CreateFileW(QDir::toNativeSeparators(p).toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        s.set("a", 9);
        CHECK(!s.save() && bytes(p) == was && s.value("a").toInt() == 9);
        CloseHandle(busy);
        CHECK(s.save() && bytes(p) != was && bytes(p) == bytes(copy));
        CHECK(QDir(d).entryList(QDir::Files).size() == 3);        // настройки, копия, .bad — обрывков записи нет
    }
    // Диск занят: окно не ждёт, последняя правка записана, закрытие дожидается записи
    {
        Settings s(root + "/slow");
        std::atomic<int> writes = 0;
        Settings::onWrite = [&] { ++writes; Sleep(400); };
        QElapsedTimer all, gap;
        qint64 worst = 0;
        int told = 0;
        all.start();
        for (int i = 0; all.elapsed() < 2200; ++i) {
            gap.start();
            if (i < 40) s.set("n", i);
            if (i == 20) s.saveSoon([&](bool ok) { told += ok ? 1 : 100; });
            QCoreApplication::processEvents();
            worst = qMax(worst, gap.elapsed());
            Sleep(1);
        }
        const auto read = [&] { return QJsonDocument::fromJson(bytes(root + "/slow/settings.json")).object().value("n").toInt(-1); };
        CHECK(worst < (qEnvironmentVariableIsSet("GITHUB_ACTIONS") ? 250 : 100) && told == 1 && writes == 2 && read() == 39);      // машина облака втрое медленнее
        s.set("n", 1000);
        s.saveSoon();
        CHECK(s.save() && read() == 1000);
        s.set("n", 1001);
        Settings::onWrite = {};
    }
    CHECK(bytes(root + "/slow/settings.json").contains("1001"));
    // Значение не того вида — обычное
    Settings s(root + "/kinds");
    s.set("undoSteps", "много");
    s.set("windowsNotify", 5);
    CHECK(option(s, "undoSteps").toInt() == 1000 && optionOn(s, "windowsNotify"));
}

static void general(MainWindow &w, Settings &s) {
    std::vector<QString> notes;
    w.notifier().instead = [&](const QString &t, const QString &) { notes.push_back(t); };
    CHECK(w.commands().trigger("settings"));
    SettingsWindow *v = w.settingsWindow();
    CHECK(v && v->isVisible() && v->section() == SettingsWindow::General && !v->isModal());
    GeneralPage *g = v->general();
    if (!g) return;
    v->setFocus();
    save(*v, "set-general");
    g->verticalScrollBar()->setValue(g->verticalScrollBar()->maximum());
    save(*v, "set-general-end");
    g->verticalScrollBar()->setValue(0);
    CHECK(g->autosave()->current() == 0 && !g->silent()->isEnabled() && g->silent()->isChecked());      // сохраняется сам — спрашивать нечего
    g->autosave()->setCurrent(3);
    CHECK(s.value("autosave").toString() == "off" && g->silent()->isEnabled() && !g->silent()->isChecked());
    click(g->silent());
    CHECK(s.value("saveSilently").toBool());
    // Время кадрами: сразу на счётчике, и обратно правой кнопкой по нему
    ToolStrip *strip = w.timeline()->strip();
    CHECK(strip->timeText() == "00:00.000");
    g->time()->setCurrent(1);
    CHECK(strip->timeText() == "0" && s.value("timeInFrames").toBool());
    QContextMenuEvent e(QContextMenuEvent::Mouse, strip->counter().center(), strip->mapToGlobal(strip->counter().center()));
    QCoreApplication::sendEvent(strip, &e);
    CHECK(strip->timeText() == "00:00.000" && g->time()->current() == 0);
    // Где сообщения
    const int id = w.messages().show(core::MessageKind::Error, "Проверка места", {}, {}, true), two = w.messages().show(core::MessageKind::Error, "Вторая", {}, {}, true);
    for (int i = 0; i < 5; ++i) {
        g->spot()->setCurrent(i);
        const auto t = w.messages().toastWindows();
        CHECK(t.size() == 2);
        if (t.size() != 2) break;
        const auto body = [&](int k) { return static_cast<Popup *>(t[k])->body().translated(t[k]->pos() - w.mapToGlobal(QPoint())); };
        const QRect a = body(0), b = body(1);
        CHECK(b.top() == a.bottom() + 1 + 10 && a.left() == b.left());
        const bool left = i == 1 || i == 3, top = i == 2 || i == 3;
        if (i == 4) CHECK(qAbs(a.center().x() - w.width() / 2) <= 1 && qAbs((a.top() + b.bottom()) / 2 - w.height() / 2) <= 1);
        else CHECK((left ? a.left() == 16 : w.width() - a.right() - 1 == 16) && (top ? a.top() == core::kTop + 16 : w.height() - b.bottom() - 1 == 36));
        if (i == 2) save(w, "set-toast-top");
    }
    w.messages().close(id);
    w.messages().close(two);
    // Уведомления
    click(g->tryButton());
    CHECK(notes.size() == 1);
    click(g->notify());
    CHECK(!s.value("windowsNotify").toBool(true) && !g->tryButton()->isEnabled());
    // Шагов отмены: больше — сразу, меньше — при сохранении
    CHECK(g->steps()->currentText() == "1000");
    auto &doc = w.workspace().session().doc;
    for (int i = 0; i < 130; ++i) w.workspace().edit(core::withFps(w.workspace().project(), 20 + i, 1), "Проверка");
    CHECK(doc.state().steps.size() == 130);
    g->steps()->setCurrent(0);
    CHECK(doc.limit() == 1000 && doc.state().steps.size() == 130);
    const QString file = QFileInfo(s.path()).path() + "/проект.lsub";
    w.workspace().pickSave = [&](const QString &) { return file; };
    w.workspace().save();
    CHECK(until([&] { return QFile::exists(file) && !w.workspace().session().saving(); }) && doc.limit() == 100 && doc.state().steps.size() == 100 && doc.canUndo());
    g->steps()->setCurrent(3);
    CHECK(doc.limit() == 5000);
    s.set("undoSteps", 750);
    CHECK(g->steps()->currentText() == "750" && g->steps()->items().size() == 5 && doc.limit() == 5000);
    // Вернуть обычные: вопрос, своё остаётся
    s.set("dictionary", QJsonArray{"апскейл"});
    click(g->resetButton());
    CHECK(g->question() && g->question()->isVisible());
    if (g->question()) { save(*g->question(), "set-reset"); g->question()->buttons()[0]->click(); }
    QTest::qWait(50);
    CHECK(s.value("saveSilently").toBool());
    click(g->resetButton());
    if (g->question()) g->question()->buttons()[1]->click();
    CHECK(until([&] { return !s.value("saveSilently").toBool(); }));
    CHECK(g->autosave()->current() == 0 && !g->silent()->isEnabled() && g->notify()->isChecked() && g->tryButton()->isEnabled() && g->spot()->current() == 0 && s.value("undoSteps").toInt() == 750 && s.value("dictionary").toArray().size() == 1);
    s.set("undoSteps", 1000);
}

static void window(MainWindow &w, Settings &s) {
    SettingsWindow *v = w.settingsWindow();
    // Ни один раздел не серый; открытие раздела быстрое
    double slow = 0;
    for (int i = 0; i < SettingsWindow::kSections; ++i) {
        const auto k = SettingsWindow::Section(i);
        CHECK(v->row(k)->isEnabled());
        QElapsedTimer t;
        t.start();
        QTest::mouseClick(v->row(k), Qt::LeftButton);
        QCoreApplication::processEvents();
        const double ms = double(t.nsecsElapsed()) / 1e6;
        if (ms > 50) std::printf("Раздел %d открылся за %.0f мс\n", i, ms);
        slow = qMax(slow, ms);
        CHECK(v->section() == k);
    }
    std::printf("Самый долгий раздел настроек: %.0f мс\n", slow);
    // Из «Настроек» работают только отмена, повтор, сохранение и F1
    v->show(SettingsWindow::General);
    v->setFocus();
    const auto steps = w.workspace().session().doc.state().pos;
    press(v, 'F');
    CHECK(!w.previewFull());
    press(v, VK_F1);
    CHECK(w.settingsWindow() == v && v->section() == SettingsWindow::Keys);
    using R = KeyFilter::Reach;
    CHECK(w.keys().ours(quintptr(v->winId())) == R::Few && w.keys().ours(quintptr(w.hwnd())) == R::All && w.keys().ours(1) == R::None);
    CHECK(w.keys().handle(key("Ctrl+Z"), false, R::Few) && !w.keys().handle(key("Ctrl+O"), false, R::Few) && !w.keys().handle(key("F10"), false, R::Few) && !w.keys().handle(key("Esc"), false, R::Few));
    QTest::qWait(30);
    CHECK(w.workspace().session().doc.state().pos == steps - 1);
    // Помнит раздел и место
    v->move(v->pos() + QPoint(40, 25));
    // На маленьком экране окно за край не уходит
    const QRect a = v->screen()->availableGeometry(), b = v->body().translated(v->pos());
    const QPoint in(qMax(a.left(), qMin(b.left(), a.right() + 1 - b.width())), qMax(a.top(), qMin(b.top(), a.bottom() + 1 - b.height())));
    const QPoint at = in - v->body().topLeft();
    v->show(SettingsWindow::Words);
    QTest::keyClick(v, Qt::Key_Escape);
    CHECK(until([&] { return !w.settingsWindow(); }) && s.value("settingsSection").toInt() == SettingsWindow::Words);
    w.openSettings();
    CHECK(w.settingsWindow() && w.settingsWindow()->section() == SettingsWindow::Words && w.settingsWindow()->pos() == at);
    s.remove("settingsPlace");
    w.settingsWindow()->close();
    QTest::qWait(30);
    s.set("settingsPlace", QJsonObject{{"x", 90000}, {"y", -90000}});    // того экрана больше нет
    w.openSettings(SettingsWindow::Keys);
    CHECK(w.settingsWindow() && w.settingsWindow()->screen()->availableGeometry().intersects(w.settingsWindow()->geometry()));
    s.remove("settingsPlace");
}

static void keys(MainWindow &w, Settings &s) {
    SettingsWindow *v = w.settingsWindow();
    KeysPage *p = v->keys();
    Commands &c = w.commands();
    // В таблице — все команды, кроме подменю
    QStringList all;
    for (const Command &k : c.all()) if (!k.sub && k.id != u"panel.history") all << k.id;
    QStringList listed = KeysPage::listed();
    all.sort();
    listed.sort();
    CHECK(all == listed);
    if (all != listed) for (const QString &x : all) if (!listed.contains(x)) std::printf("нет в таблице: %s\n", qPrintable(x));
    for (const QString &id : KeysPage::listed()) CHECK(c.get(id) && c.get(id)->keys.size() <= 2);
    p->setFocus();
    save(*v, "set-keys");
    CHECK(p->cell("play", 0)->text() == "Пробел" && p->cell("full", 1)->text() == "F11" && p->cell("split", 1)->text().isEmpty() && !p->allButton()->isEnabled());
    // Назначить: щелчок, клавиша — и сразу в меню, в файле и в подсказке
    click(p->cell("split", 1));
    CHECK(p->listening() == p->cell("split", 1));
    save(*v, "set-keys-press");
    CHECK(p->scroll()->viewport()->rect().contains(QRect(p->cell("split", 1)->mapTo(p->scroll()->viewport(), QPoint()), p->cell("split", 1)->size())));
    press(v, VK_F2);
    CHECK(p->listening() && p->note() == "Эту клавишу назначить нельзя.");
    press(v, VK_TAB);
    CHECK(p->listening());
    press(v, 'Q');
    CHECK(!p->listening() && p->cell("split", 1)->text() == "Q" && p->note().isEmpty() && c.byKey(key("Q")) && c.byKey(key("Q"))->id == u"split");
    CHECK(s.value("shortcuts").toObject()["split"].toArray() == (QJsonArray{"Ctrl+B", "Q"}) && s.value("shortcuts").toObject().size() == 1);
    CHECK(p->back("split")->isVisible() && !p->back("cursor")->isVisible() && p->allButton()->isEnabled());
    // Занятая клавиша переходит
    click(p->cell("save", 1));
    press(v, 'V');
    CHECK(p->note() == "V была у команды «Курсор» — там она убрана." && p->cell("cursor", 0)->text().isEmpty() && p->cell("save", 1)->text() == "V");
    save(*v, "set-keys-note");
    // Клавиша без латинского знака — знак раскладки; цифровой блок — обычные цифры
    click(p->cell("marker", 1));
    press(v, VK_OEM_1);
    CHECK(!p->cell("marker", 1)->text().isEmpty() && !p->cell("marker", 1)->text().contains("VK") && c.byKey({VK_OEM_1}) && c.byKey({VK_OEM_1})->id == u"marker");
    click(p->cell("magnet", 1));
    press(v, VK_NUMPAD5);
    CHECK(p->cell("magnet", 1)->text() == "5");
    // Сочетание поля ввода — можно, с предупреждением
    p->listen(p->cell("history", 0));
    w.keys().capture(key("Ctrl+A"), false);
    CHECK(p->note() == "Ctrl+A была у команды «Выделить всё» — там она убрана. Пока вы печатаете, это сочетание остаётся за полем ввода.");
    CHECK(c.key("history") == "Ctrl+A");
    // С клавишей Windows нельзя; Esc, щелчок мимо и уход со страницы — передумал
    p->listen(p->cell("cursor", 0));
    w.keys().capture(key("J"), true);
    CHECK(p->listening() && c.get("cursor")->keys.isEmpty());
    press(v, VK_ESCAPE);
    CHECK(!p->listening() && v->isVisible() && !w.keys().capture);
    click(p->cell("cursor", 0));
    click(p->find());
    CHECK(!p->listening());
    click(p->cell("cursor", 0));
    v->show(SettingsWindow::General);
    CHECK(!p->listening() && !w.keys().capture);
    v->show(SettingsWindow::Keys);
    // Крестик и «Вернуть обычную»
    KeyCell *x = p->cell("full", 0);
    QTest::mouseClick(x, Qt::LeftButton, {}, x->cross().center());
    CHECK(x->text() == "F11" && p->cell("full", 1)->text().isEmpty() && !p->listening() && !c.byKey(key("F")));
    click(p->back("cursor"));
    CHECK(p->cell("cursor", 0)->text() == "V" && p->cell("save", 1)->text().isEmpty() && p->note() == "V была у команды «Сохранить» — там она убрана.");
    // Поиск: по названию, по клавише, одна буква — именно она
    p->find()->setText("отрез");
    CHECK(p->shown() == (QStringList{"range.in", "range.out", "range.clear"}));
    CHECK(p->note().isEmpty());
    save(*v, "set-keys-find");
    p->find()->setText("ctrl+shift");
    CHECK(p->shown().contains("save.as") && p->shown().contains("redo") && !p->shown().contains("save"));
    p->find()->setText("p");
    CHECK(p->shown() == QStringList{"pencil"});
    p->find()->setText("йцукен");
    CHECK(p->shown().isEmpty());
    p->find()->clear();
    CHECK(p->shown().size() == KeysPage::listed().size());
    p->scroll()->verticalScrollBar()->setValue(p->scroll()->verticalScrollBar()->maximum());
    save(*v, "set-keys-end");
    // Меню и подсказки знают новую клавишу; клавиша работает на самом деле
    CHECK(c.item("split").right == "Ctrl+B");
    c.map().assign("undo", 1, key("Ctrl+Q"));
    c.apply();
    const auto was = w.workspace().session().doc.state().pos;
    CHECK(w.keys().handle(key("Ctrl+Q"), false));
    QTest::qWait(30);
    CHECK(w.workspace().session().doc.state().pos == was - 1);
    // Всё как было — с вопросом
    click(p->allButton());
    CHECK(p->question());
    if (p->question()) { save(*p->question(), "set-keys-all"); p->question()->buttons()[1]->click(); }
    CHECK(until([&] { return !c.map().anyChanged(); }) && s.value("shortcuts").isUndefined() && p->cell("full", 0)->text() == "F" && !p->allButton()->isEnabled());
}

static void texts(MainWindow &w, Settings &s) {
    SettingsWindow *v = w.settingsWindow();
    // Ключи
    v->show(SettingsWindow::Translate);
    TranslatePage *t = v->translate();
    v->setFocus();
    save(*v, "set-translate");
    KeyField *f = t->field(0);
    // Сервис без ключа не выбрать
    CHECK(t->asr()->items().size() == 3 && t->asr()->current() == 0 && t->words()->current() == 0);
    t->asr()->setCurrent(1);
    CHECK(t->asr()->current() == 0 && w.asrWhere() == "here" && toasts(w).contains("Сначала вставьте ключ Groq — строкой ниже."));
    CHECK(f->text().isEmpty() && f->echoMode() == QLineEdit::Password);
    f->setFocus();
    QTest::keyClicks(f, " gsk_live_31415926 ");
    CHECK(f->echoMode() == QLineEdit::Normal && s.secret("groq").isEmpty());
    t->field(2)->setFocus();
    CHECK(s.secret("groq") == "gsk_live_31415926" && f->echoMode() == QLineEdit::Password && f->text() == "gsk_live_31415926");
    CHECK(until([&] { return bytes(s.path()).contains("serviceKeys"); }) && !bytes(s.path()).contains("31415926"));
    save(*v, "set-translate-key");
    t->asr()->setCurrent(1);
    t->words()->setCurrent(1);
    CHECK(w.asrWhere() == "groq" && s.value("asrWords").toBool() && t->asr()->currentText() == "Онлайн через Groq");
    t->asr()->setCurrent(0);
    t->words()->setCurrent(0);
    CHECK(w.asrWhere() == "here");
    f->setFocus();
    QTest::keyClicks(f, "extra");             // кириллицу keyClicks не печатает
    QTest::keyClick(f, Qt::Key_Escape);
    CHECK(v->isVisible() && f->text() == "gsk_live_31415926" && f->echoMode() == QLineEdit::Password);
    QStringList opened;
    w.openUrl = [&](const QString &u) { opened << u; };
    for (int i = 0; i < 3; ++i) click(t->where(i));
    CHECK(opened == (QStringList{"https://console.groq.com/keys", "https://www.assemblyai.com/dashboard/get-started?product=tts", "https://www.deepl.com/pro-api"}));
    f->setFocus();
    f->selectAll();
    QTest::keyClick(f, Qt::Key_Delete);
    v->show(SettingsWindow::Prompts);          // ушли в другой раздел — записалось
    CHECK(s.secret("groq").isEmpty());

    // Промты
    PromptsPage *p = v->prompts();
    v->setFocus();
    save(*v, "set-prompts");
    CHECK(p->field(0)->toPlainText() == PromptsPage::usual(0) && !p->back(0)->isEnabled() && s.value("prompts").isUndefined());
    CHECK(p->field(0)->verticalScrollBar()->maximum() == 0 && PromptsPage::usual(0).count('\n') == 3);
    p->field(1)->setFocus();
    p->field(1)->moveCursor(QTextCursor::End);
    QTest::keyClicks(p->field(1), " More");
    CHECK(p->back(1)->isEnabled() && until([&] { return PromptsPage::prompt(s, 1).endsWith("логотипов. More"); }) && s.value("prompts").toObject().size() == 1);
    CHECK(p->field(1)->hasFocus() && p->field(1)->textCursor().atEnd());        // запись не сбивает курсор
    QMimeData rich;
    rich.setHtml("<b>жирный</b>");
    rich.setText("жирный");
    p->field(1)->selectAll();
    QTest::keyClick(p->field(1), Qt::Key_Delete);
    p->commit();
    CHECK(s.value("prompts").isUndefined() && PromptsPage::prompt(s, 1) == PromptsPage::usual(1) && p->field(1)->toPlainText().isEmpty());
    p->field(0)->setPlainText("Мой промт");
    p->commit();
    click(p->back(1));
    CHECK(p->field(1)->toPlainText() == PromptsPage::usual(1) && PromptsPage::prompt(s, 0) == "Мой промт");
    click(p->back(0));
    CHECK(s.value("prompts").isUndefined());

    // Словарь
    s.remove("dictionary");
    v->show(SettingsWindow::Words);
    WordsPage *d = v->words();
    CHECK(d->count() == "Слов в словаре: 0" && !d->addButton()->isEnabled() && !d->removeButton()->isEnabled());
    for (const char *x : {"Хромакей", "апскейл", "лассуббик", "монтажка", "ремастер", "стрим", "таймкод", "фрилансить"}) { d->field()->setText(x); QTest::keyClick(d->field(), Qt::Key_Return); }
    CHECK(d->count() == "Слов в словаре: 8" && d->list()->words().first() == "апскейл" && d->list()->words().last() == "хромакей" && d->field()->text().isEmpty());
    d->field()->setText(" МОНТАЖКА ");
    d->add();
    CHECK(d->list()->words().size() == 8 && d->list()->picked() == QStringList{"монтажка"} && d->removeButton()->isEnabled());
    v->setFocus();
    save(*v, "set-words");
    QTest::mouseClick(d->list()->viewport(), Qt::LeftButton, Qt::ShiftModifier, QPoint(50, WordList::kPad + 4 * WordList::kRow + 5));
    CHECK(d->list()->picked() == (QStringList{"монтажка", "ремастер", "стрим"}));   // от выбранного до щелчка
    QTest::mouseClick(d->list()->viewport(), Qt::LeftButton, Qt::ControlModifier, QPoint(50, WordList::kPad + 3 * WordList::kRow + 5));
    CHECK(d->list()->picked() == (QStringList{"монтажка", "стрим"}));
    click(d->removeButton());
    CHECK(d->list()->words().size() == 6 && !d->removeButton()->isEnabled() && s.value("dictionary").toArray().size() == 6);
    // Полный словарь: листается легко, лишнее не добавляется
    QStringList many;
    for (int i = 0; i < WordsPage::kMax; ++i) many << QStringLiteral("слово%1").arg(i, 5, 10, QLatin1Char('0'));
    QElapsedTimer e;
    e.start();
    s.set("dictionary", QJsonArray::fromStringList(many));
    const qint64 fill = e.restart();
    for (int i = 0; i < 20; ++i) { d->list()->verticalScrollBar()->setValue(i * 7000); d->list()->viewport()->repaint(); }
    std::printf("Словарь из 5000 слов: заполнился за %lld мс, кадр прокрутки %.1f мс\n", fill, double(e.elapsed()) / 20);
    CHECK(d->count() == "Слов в словаре: 5000" && e.elapsed() < 600);
    d->field()->setText("лишнее");
    d->add();
    CHECK(d->list()->words().size() == 5000 && toasts(w).contains("Словарь полон") && d->field()->text() == "лишнее");
    d->list()->setFocus();
    d->list()->pick("слово00010");
    QTest::keyClick(d->list(), Qt::Key_Down, Qt::ShiftModifier);
    QTest::keyClick(d->list(), Qt::Key_Delete);
    CHECK(d->list()->words().size() == 4998);
    d->field()->clear();
    s.remove("dictionary");
}

static void soundPage(MainWindow &w, Settings &s) {
    SettingsWindow *v = w.settingsWindow();
    v->show(SettingsWindow::Sound);
    SoundPage *p = v->sound();
    CHECK(until([&] { return p->devices().ready(); }));
    std::printf("Звуковых устройств: вывод %d, запись %d\n", int(p->devices().list(AudioDevices::Out).size()), int(p->devices().list(AudioDevices::In).size()));
    auto *out = p->box(AudioDevices::Out);
    CHECK(out->current() == 0 && out->currentText() == "Как в Windows" && p->box(AudioDevices::In)->items().size() == p->devices().list(AudioDevices::In).size() + 1);
    v->setFocus();
    save(*v, "set-sound");
    // Пояснение стоит на своём месте: над первой строкой чужих букв нет
    const QImage i = v->grab().toImage();
    const qreal k = i.devicePixelRatio();
    const QPoint o = p->page()->mapTo(v, QPoint(0, 0));
    const auto lit = [&](const QRect &r) { int n = 0; for (int y = int(r.top() * k); y < int(r.bottom() * k); ++y) for (int x = int(r.left() * k); x < int(r.right() * k); ++x) n += qGray(i.pixel(x, y)) > 110; return n; };
    const auto &second = p->page()->cards()[1].rows[0];
    CHECK(lit({o.x() + 16, o.y() + 3, 380, 10}) == 0 && lit({o.x() + 14, o.y() + second.top + second.height - 28, 380, 18}) > 50);
    QList<AudioDevice> now{{"{a}", "Колонки"}, {"{b}", "Наушники"}};
    p->devices().read = [&](AudioDevices::Kind k) { return k == AudioDevices::Out ? now : QList<AudioDevice>(); };
    p->devices().refresh();
    CHECK(until([&] { return out->items() == QStringList{"Как в Windows", "Колонки", "Наушники"}; }));
    out->setCurrent(2);
    CHECK(s.value("audioOut").toObject()["id"].toString() == "{b}" && out->currentText() == "Наушники");
    // Отключили и подключили снова
    now.removeLast();
    p->devices().refresh();
    CHECK(until([&] { return out->currentText() == "Наушники (отключено)"; }) && s.value("audioOut").isObject());
    now = {{"{b}", "Наушники"}};
    p->devices().refresh();
    CHECK(until([&] { return out->currentText() == "Наушники" && out->items().size() == 2; }));
    out->setCurrent(0);
    CHECK(s.value("audioOut").isUndefined());
}

static void transfer(MainWindow &w, Settings &s, const QString &root) {
    using namespace settingsfile;
    SettingsWindow *v = w.settingsWindow();
    v->show(SettingsWindow::General);
    GeneralPage *g = v->general();
    Commands &c = w.commands();
    c.map().assign("split", 1, key("Q"));
    c.apply();
    s.set("dictionary", QJsonArray{"апскейл", "стрим"});
    s.set("prompts", QJsonObject{{"cover", "Моя обложка"}});
    s.set("timeInFrames", true);
    s.setSecret("deepl", "deepl-secret-777");
    s.set("audioOut", QJsonObject{{"id", "{secret-device}"}, {"name", "Мои наушники"}});
    s.set("modelsFolder", "D:/Тайная папка");
    const QString file = root + "/мои настройки";
    w.pickSettingsSave = [&](const QString &) { return file; };
    click(g->saveButton());
    const QByteArray data = bytes(file + ".lsubsettings");
    CHECK(toasts(w).contains("Настройки сохранены в файл") && data.size() > 100);
    CHECK(QString::fromStdU32String(w.messages().center().history().front().text) == "мои настройки.lsubsettings");
    // Окно встало вперёд — сообщение всё равно поверх него
    v->raise();
    w.activateWindow();
    v->activateWindow();
    CHECK(until([&] {
        const auto all = w.messages().toastWindows();
        if (all.isEmpty()) return false;
        for (HWND h = GetWindow(HWND(all.back()->winId()), GW_HWNDNEXT); h; h = GetWindow(h, GW_HWNDNEXT)) if (h == HWND(v->winId())) return true;
        return false;
    }, 2000));
    // Ничего личного
    for (const char *x : {"deepl", "serviceKeys", "secret-device", "наушники", "Тайная", "modelsFolder", "recent", "projectFolder", "window\"", "contact"}) CHECK(!data.contains(x));
    // На другом компьютере: своё слово остаётся, остальное берётся
    c.map().resetAll();
    c.apply();
    s.set("dictionary", QJsonArray{"стрим", "ямб"});
    s.remove("prompts");
    s.remove("timeInFrames");
    w.pickSettingsLoad = [&] { return file + ".lsubsettings"; };
    click(g->loadButton());
    TransferWindow *t = w.transferWindow();
    CHECK(t && t->isVisible() && t->checks().size() == 5);
    if (!t) return;
    QStringList names;
    for (CheckBox *b : t->checks()) names << b->text();
    CHECK(names == (QStringList{"Горячие клавиши", "Словарь проверки, слов: 2", "Промты для чатов", "Остальные настройки", "Расположение панелей"}) && !t->checks()[4]->isChecked() && t->checks()[0]->isChecked());
    save(*t, "set-port");
    t->checks()[2]->click();
    for (int i : {0, 1, 3}) t->checks()[i]->click();
    CHECK(!t->yes()->isEnabled());
    for (int i : {0, 1, 3}) t->checks()[i]->click();
    click(t->yes());
    CHECK(until([&] { return toasts(w).contains("Настройки загружены"); }));
    CHECK(c.key("split") == "Ctrl+B" && c.byKey(key("Q")) && s.value("dictionary").toArray() == (QJsonArray{"апскейл", "стрим", "ямб"}) && s.value("prompts").isUndefined() && s.value("timeInFrames").toBool());
    CHECK(s.secret("deepl") == "deepl-secret-777" && s.value("modelsFolder").toString() == "D:/Тайная папка" && s.value("shortcuts").isObject());
    // Панели — если попросили
    w.setPanelVisible(Panel::Right, false);
    const QByteArray hidden = pack(s, c.map());
    w.resetPanels();
    put(root + "/панели.lsubsettings", hidden);
    w.pickSettingsLoad = [&] { return root + "/панели.lsubsettings"; };
    w.loadSettingsFile();
    if ((t = w.transferWindow())) { CHECK(t->checks().size() == 4); t->checks().last()->click(); click(t->yes()); }
    CHECK(until([&] { return w.hiddenPanel(Panel::Right); }) && !w.hiddenPanel(Panel::Left));
    w.resetPanels();
    // Плохие файлы ничего не меняют
    const QByteArray before = pack(s, c.map());
    const auto load = [&](const QByteArray &b, const char *say) {
        put(root + "/плохой.lsubsettings", b);
        w.pickSettingsLoad = [&] { return root + "/плохой.lsubsettings"; };
        const int n = int(toasts(w).count(say));
        w.loadSettingsFile();
        CHECK(!w.transferWindow() && (toasts(w).count(say) == n + 1 || toasts(w).first() == say || toasts(w).last() == say) && pack(s, c.map()) == before);
    };
    load("{", "Не получилось прочитать файл настроек.");
    load("", "Не получилось прочитать файл настроек.");
    load("{\"format\":1}", "Не получилось прочитать файл настроек.");
    load(data.left(data.size() / 2), "Не получилось прочитать файл настроек.");
    load("{\"format\":2,\"program\":\"LasSubbik 2\"}", "Файл сделан в более новой версии LasSubbik 2.");
    // Чужое внутри файла не проходит
    QJsonObject o;
    CHECK(unpack(R"({"format":1,"program":"LasSubbik 2","other":{"undoSteps":"x","saveSilently":true,"modelsFolder":"Z:/","serviceKeys":{}},"dictionary":["А б","а",5,""],"prompts":{"cover":"  ","x":"y"},"shortcuts":[],"layout":{"window":{}}})", o) == Read::Ok);
    CHECK(o["other"].toObject() == (QJsonObject{{"saveSilently", true}}) && o["dictionary"].toArray() == (QJsonArray{"а", "б"}) && groups(o) == (QList<Group>{Words, Other}));
    s.setSecret("deepl", {});
}

void showCrashes();                           // window_tests.cpp

int settingsPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir dir;
    const QString root = dir.path();
    file(root);
    engine::Engine engine;
    {
        Settings s(root + "/set");
        MainWindow w(engine, s, root + "/set/Data");
        w.open();
        w.resize(1366, 768);
        w.workspace().edit(core::withFps(w.workspace().project(), 50, 1), "Проверка");
        w.workspace().undo();
        QTest::qWait(150);
        general(w, s);
        window(w, s);
        keys(w, s);
        texts(w, s);
        soundPage(w, s);
        transfer(w, s, root);
        w.settingsWindow()->close();
        QTest::qWait(30);
        w.hide();
    }
    {
        // Всё пережило перезапуск; испорченный файл — прошлая копия и плашка
        QFile f(root + "/set/settings.json");
        CHECK(f.resize(f.size() / 2));
        Settings s(root + "/set");
        MainWindow w(engine, s, root + "/set/Data");
        w.open();
        CHECK(toasts(w).contains("Настройки были повреждены, взята прошлая копия.") && w.timeline()->strip()->timeText() == "0");
        CHECK(w.commands().byKey(key("Q")) && w.commands().byKey(key("Q"))->id == u"split" && WordsPage::words(s).size() == 3);
        w.hide();
    }
    std::printf("Настройки: проверок %d, не прошло %d\n", total, failed);
    std::fflush(stdout);
    return failed != 0;
}
