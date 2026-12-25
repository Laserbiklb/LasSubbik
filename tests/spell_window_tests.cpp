// Проверка текста в настоящем окне: счётчик, окно «Проверка текста», исправления шагами отмены. Без интернета: только словарь.
#include "app.h"
#include "mainwindow.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }

static void work(MainWindow &w, Settings &s, const QString &dir) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto errors = [&] { return dynamic_cast<Button *>(w.findChild<QWidget *>(QStringLiteral("errors"))); };
    QFile f(dir + "/реплики.srt");
    CHECK(f.open(QIODevice::WriteOnly));
    f.write("1\n00:00:01,000 --> 00:00:02,000\nСначала <b>праверим</b> звук\n\n2\n00:00:03,000 --> 00:00:04,000\nВсё хорошо\n\n3\n00:00:05,000 --> 00:00:06,000\nЭто зопись и ещё зопись\n\n4\n00:00:07,000 --> 00:00:08,000\nВот и лазербик\n");
    f.close();
    CHECK(errors() && !errors()->isVisible());
    w.openSpelling();
    CHECK(!w.spellWindow());                               // реплик нет
    w.loadSubs({f.fileName()});
    CHECK(until([&] { return now().table(Kind::Cue).size() == 4; }));
    w.setTab(Tab::Subs);
    CHECK(until([&] { return errors()->isVisible(); }) && errors()->text() == "4 ошибки" && w.text().count() == 4);
    QTest::qWait(60);
    if (!shots.isEmpty()) w.grab().save(shots + "/Проверка-счётчик.png");

    // Окно: первая ошибка выбрана, курсор — чуть позже начала реплики
    QTest::mouseClick(errors(), Qt::LeftButton);
    QPointer<SpellWindow> z = w.spellWindow();
    CHECK(z && z->isVisible());
    if (!z) return;
    QTest::qWait(60);
    CHECK(z->rows().size() == 4 && z->rows()[0].number == 1 && z->rows()[3].number == 4 && z->phrase() == "Сначала праверим звук");
    CHECK(std::abs(double(w.player().cursor()) / kFlicks - 1.2) < .05);
    if (!shots.isEmpty()) z->grab(z->body()).save(shots + "/Проверка-окно.png");
    const auto pos = doc.state().pos;
    CHECK(!z->options().isEmpty() && z->options()[0]->text() == "проверим");
    if (!z->options().isEmpty()) QTest::mouseClick(z->options()[0], Qt::LeftButton);
    QTest::qWait(60);
    std::shared_ptr<const Cue> first;
    now().each<Cue>([&](const Cue &c) { if (c.text.starts_with("Сначала")) first = now().get<Cue>(c.id); });
    CHECK(first && first->text == "Сначала проверим звук" && doc.state().pos == pos + 1 && title() == "Исправление ошибки");
    if (first) { const auto k = wordsFrom(first->words, first->text.size()); CHECK(k.size() == 1 && k[0].look.bold && first->text.substr(k[0].from, k[0].to - k[0].from) == "проверим"); }
    CHECK(z->rows().size() == 3 && z->rows()[0].number == 3 && std::abs(double(w.player().cursor()) / kFlicks - 5.2) < .05);
    // Пока окно открыто, реплику правят в списке: напечатанное не пропадает, окно исправляет уже новое
    const Id third = z->rows()[0].cue;
    w.cueList()->edit(third);
    CHECK(w.cueList()->editor());
    if (w.cueList()->editor()) { auto *e = w.cueList()->editor()->field(); e->selectAll(); e->insertPlainText("Наша зопись"); w.cueList()->finish(true); }
    QTest::qWait(30);
    CHECK(now().get<Cue>(third)->text == "Наша зопись");
    CHECK(until([&] { return z && z->rows().size() == 2 && w.text().known("Наша зопись"); }));
    z->list()->onPick(0);
    CHECK(!z->options().isEmpty() && z->options()[0]->text() == "запись");
    if (!z->options().isEmpty()) QTest::mouseClick(z->options()[0], Qt::LeftButton);
    QTest::qWait(60);
    CHECK(now().get<Cue>(third)->text == "Наша запись" && z->rows().size() == 1);
    // Своё слово: пропало отовсюду и лежит в словаре
    QTest::mouseClick(z->rememberButton(), Qt::LeftButton);
    QTest::qWait(60);
    CHECK(s.value("dictionary").toArray().size() == 1 && z->rows().empty() && z->headline() == "Всё исправлено" && !errors()->isVisible());
    if (!shots.isEmpty()) z->grab(z->body()).save(shots + "/Проверка-чисто.png");
    // Отмена возвращает ошибку в список; «Проверить снова» — задачей
    w.commands().trigger("undo");
    CHECK(until([&] { return z->rows().size() == 1 && errors()->isVisible(); }));
    QTest::mouseClick(z->againButton(), Qt::LeftButton);
    CHECK(until([&] { return z->againButton()->isEnabled(); }) && z->rows().size() == 1);
    QTest::keyClick(z, Qt::Key_Escape);
    QTest::qWait(30);
    CHECK(!z && !w.spellWindow());
}

int spellPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(temp.path() + "/set");
        s.set("serviceFolder", temp.path() + "/кэш");
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        work(w, s, temp.path());
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Проверка текста в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
