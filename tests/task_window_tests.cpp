// Задачи, скачивание и место на диске в настоящих окнах. Четвёртая часть window_tests, на своём невидимом рабочем столе.
// Файлы раздаёт маленький сервер на этом же компьютере: обрывает связь, переадресует, подменяет.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "app.h"
#include "homemove.h"
#include "mainwindow.h"
#include "sha256.h"
#include "unzip.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>
#include <random>
#include <set>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); std::fflush(stdout); } } while (0)
static QString shots;
static void save(QWidget &w, const char *name) { if (!shots.isEmpty()) { w.grab(); QCoreApplication::processEvents(); w.grab().save(shots + "/" + name + ".png"); } }
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(10); } return true; }
static core::fs::path fp(const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); }
static std::string noise(std::size_t n, unsigned seed) { std::mt19937 g(seed); std::string s(n, 0); for (char &c : s) c = char(g()); return s; }
static std::string sum(const std::string &s) { core::Sha256 h; h.add(s.data(), s.size()); return h.hex(); }
static std::string read(const QString &p) { std::string s; core::readFile(fp(p), s); return s; }

class FileServer {
public:
    FileServer() {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
        m_s = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(m_s, reinterpret_cast<sockaddr *>(&a), sizeof a);
        int n = sizeof a;
        getsockname(m_s, reinterpret_cast<sockaddr *>(&a), &n);
        port = ntohs(a.sin_port);
        listen(m_s, 50);
        m_t = std::thread([this] { for (SOCKET c; (c = accept(m_s, nullptr, nullptr)) != INVALID_SOCKET;) { std::lock_guard l(m_m); m_all.emplace_back([this, c] { while (serve(c)) {} closesocket(c); }); } });
    }
    ~FileServer() { m_end = true; closesocket(m_s); m_t.join(); for (auto &t : m_all) t.join(); }
    std::string url(const std::string &name) const { return "http://127.0.0.1:" + std::to_string(port) + "/" + name; }
    std::map<std::string, std::string> files;     // до запуска скачивания
    int port = 0;
    std::atomic<int> cuts{0}, wait{0}, asked{0};  // wait — мс на каждые 64 КБ
    std::atomic<bool> dead{false}, ranges{true};
    std::atomic<quint64> sent{0};

private:
    bool serve(SOCKET c) {
        std::string h;
        char b[4096];
        const DWORD ms = 200;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&ms), sizeof ms);
        while (h.find("\r\n\r\n") == std::string::npos) {
            const int n = recv(c, b, sizeof b, 0);
            if (n < 0 && WSAGetLastError() == WSAETIMEDOUT && !m_end && !dead) continue;
            if (n <= 0) return false;
            h.append(b, std::size_t(n));
        }
        ++asked;
        const auto drop = [&] { linger l{1, 0}; setsockopt(c, SOL_SOCKET, SO_LINGER, reinterpret_cast<char *>(&l), sizeof l); return false; };
        if (dead) return drop();
        std::string name = h.substr(5, h.find(' ', 5) - 5);
        const auto reply = [&](const std::string &s) { return ::send(c, s.data(), int(s.size()), 0) == int(s.size()); };
        if (name.starts_with("go/")) return reply("HTTP/1.1 302 Found\r\nLocation: /" + name.substr(3) + "\r\nContent-Length: 0\r\n\r\n");
        const auto f = files.find(name);
        if (f == files.end()) return reply("HTTP/1.1 404 No\r\nContent-Length: 0\r\n\r\n");
        std::size_t from = 0, to = f->second.size();
        const auto r = h.find("Range: bytes=");
        const bool part = ranges && r != std::string::npos;
        if (part) { from = std::strtoull(h.c_str() + r + 13, nullptr, 10); to = std::strtoull(h.c_str() + h.find('-', r + 13) + 1, nullptr, 10) + 1; to = std::min(to, f->second.size()); }
        if (!reply("HTTP/1.1 " + std::string(part ? "206 P" : "200 OK") + "\r\nContent-Length: " + std::to_string(to - from) + (part ? "\r\nContent-Range: bytes " + std::to_string(from) + "-" + std::to_string(to - 1) + "/" + std::to_string(f->second.size()) : "") + "\r\n\r\n")) return false;
        const bool cut = cuts > 0 && cuts-- > 0;
        const std::size_t end = cut ? from + (to - from) / 2 : to;
        while (from < end) {
            if (dead || m_end) return drop();
            const int n = ::send(c, f->second.data() + from, int(std::min<std::size_t>(65536, end - from)), 0);
            if (n <= 0) return false;
            from += std::size_t(n);
            sent += quint64(n);
            if (wait) Sleep(DWORD(wait.load()));
        }
        return cut ? drop() : true;
    }
    SOCKET m_s;
    std::thread m_t;
    std::mutex m_m;
    std::vector<std::thread> m_all;
    std::atomic<bool> m_end{false};
};

// Пробная задача: проценты ставит проверка
struct Trial {
    std::shared_ptr<std::atomic<double>> part = std::make_shared<std::atomic<double>>(0.);
    std::shared_ptr<std::atomic<int>> end = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<int> done = std::make_shared<int>(0);   // 1 — сама, 2 — остановлена
};
static TaskSpec trial(const Trial &t, const char *kind, const QString &name, core::TaskLane lane = core::TaskLane::Free) {
    TaskSpec s;
    s.kind = kind;
    s.lane = lane;
    s.text = {name, "Готовые реплики уже видны на таймлайне. Можно работать дальше.", "Остановить распознавание?", "Готово %1. Реплики, которые уже распознаны, останутся в проекте.",
              "Идёт распознавание речи, готово %1", "Если %1 сейчас, готовые реплики останутся в нём, а остальные придётся распознавать снова.", "Автосубтитры"};
    s.work = [t](TaskControl &c) { c.doing("Отрывок 12 из 28"); while (!c.stopped() && !*t.end) { c.part(*t.part); Sleep(5); } };
    s.done = [t](bool stopped) { *t.done = stopped ? 2 : 1; };
    return s;
}
static void click(QWidget *w) { QTest::mouseClick(w, Qt::LeftButton); QTest::qWait(30); }

static void windows(MainWindow &w) {
    Tasks &k = w.tasks();
    // Короче секунды — ни окна, ни полоски
    Trial q;
    *q.end = 1;
    int id = k.start(trial(q, "speech", "Распознаю речь"));
    bool seen = false;
    CHECK(until([&] { seen = seen || k.windowOf(id) || w.strip()->isVisible(); return *q.done == 1; }) && !seen && !k.running(id));

    Trial a;
    id = k.start(trial(a, "speech", "Распознаю речь", core::TaskLane::Gpu));
    for (int i = 0; i <= 43; ++i) { *a.part = i / 100.; QTest::qWait(40); }
    TaskWindow *t = nullptr;
    CHECK(until([&] { return (t = k.windowOf(id)) != nullptr; }));
    if (!t) return;
    // Сколько осталось — не раньше чем через 2 с
    CHECK(until([&] { return t->percentText() == "43 %" && t->leftText().startsWith("осталось около ") && t->doingText() == "Отрывок 12 из 28"; }, 8000) && t->isVisible() && !w.strip()->isVisible());
    CHECK(!t->isModal() && t->title() == "Автосубтитры");
    save(*t, "task-window");
    // Esc и «Свернуть» — в полоску, щелчок по ней возвращает окно
    QTest::keyClick(t, Qt::Key_Escape);
    CHECK(until([&] { return !k.windowOf(id); }) && k.running(id) && w.strip()->isVisible());
    CHECK(w.strip()->text().startsWith("Распознаю речь, 43 %, осталось ") && w.strip()->side()->text() == "Остановить");
    save(w, "task-strip");
    click(w.strip());
    CHECK((t = k.windowOf(id)) && t->isVisible() && !w.strip()->isVisible());
    if (!t) return;
    click(t->minButton());
    CHECK(until([&] { return w.strip()->isVisible(); }));
    // Следующая такая же начинается свёрнутой; ждёт видеокарту
    Trial b, c;
    const int two = k.start(trial(b, "speech", "Распознаю речь", core::TaskLane::Gpu)), three = k.start(trial(c, "clean", "Проверяю текст"));
    *c.part = .71;
    CHECK(until([&] { return k.windowOf(three) && k.inStrip().size() == 2; }) && !k.windowOf(two) && k.waiting(two));
    CHECK(w.strip()->side()->text() == "Ещё 1");
    k.collapse(three);
    QTest::qWait(150);
    CHECK(w.strip()->side()->text() == "Ещё 2");
    click(w.strip()->side());
    TaskPopup *p = k.popup();
    CHECK(p && p->isVisible() && p->rows().size() == 3 && k.state(two) == "Ждёт видеокарту" && k.line(two) == "Распознаю речь, ждёт видеокарту");
    if (!p) return;
    save(w, "task-strip-many");
    save(*p, "task-list");
    click(p->rows()[1]);                      // идущие впереди ждущей: вторая — «Проверяю текст»
    CHECK(!k.popup() && k.windowOf(three));
    // Крестик окна — вопрос; «Продолжить» ничего не меняет, «Остановить» — меньше секунды
    k.windowOf(three)->close();
    Question *ask = k.question();
    CHECK(ask && ask->isVisible() && k.running(three) && ask->title() == "Остановить распознавание?" && ask->text().startsWith("Готово 71 %."));
    if (!ask) return;
    save(*ask, "task-stop");
    ask->buttons()[1]->click();
    QTest::qWait(60);
    CHECK(k.running(three) && !k.question());
    k.askStop(three);
    QElapsedTimer e;
    e.start();
    if (k.question()) k.question()->buttons()[0]->click();
    CHECK(until([&] { return *c.done == 2; }) && e.elapsed() < 1000 && !k.running(three));
    // Кончилась сама, пока открыт вопрос: вопрос уходит, следующая в очереди пошла
    k.askStop(id);
    CHECK(k.question());
    *a.end = 1;
    CHECK(until([&] { return *a.done == 1; }) && until([&] { return !k.question(); }) && !k.waiting(two));
    // Ждущая снимается без вопроса
    Trial d;
    const int four = k.start(trial(d, "clean", "Стираю текст под масками", core::TaskLane::Gpu));
    k.askStop(four);
    CHECK(!k.question() && until([&] { return *d.done == 2; }) && k.running(two));
    *b.end = 1;
    CHECK(until([&] { return *b.done == 1; }) && until([&] { return !w.strip()->isVisible(); }) && k.list().size() == 0);
}

static void closing(MainWindow &w) {
    Tasks &k = w.tasks();
    w.workspace().edit(core::withFps(w.workspace().project(), 25, 1), "Проверка");
    QTest::qWait(50);
    Trial a, b;
    *a.part = .43;
    TaskSpec dl = trial(b, "download", "Скачиваю модель «Кто говорит»", core::TaskLane::Download);
    dl.group = core::TaskGroup::Download;
    dl.project = false;
    k.start(trial(a, "speech", "Распознаю речь"));
    k.start(dl);
    QTest::qWait(1300);
    CHECK(k.list().size() == 2);
    w.close();
    Question *q = k.question();
    CHECK(q && q->title() == "Идёт распознавание речи, готово 43 %" && q->text().startsWith("Если закрыть проект сейчас") && !w.workspace().question());
    if (!q) return;
    save(*q, "task-busy");
    q->buttons()[1]->click();
    QTest::qWait(80);
    CHECK(w.editing() && !*a.done && !w.workspace().question());
    w.close();
    if (k.question()) k.question()->buttons()[0]->click();
    CHECK(until([&] { return w.workspace().question() != nullptr; }) && *a.done == 2 && !*b.done);   // теперь «Сохранить?»; загрузка идёт дальше
    if (w.workspace().question()) w.workspace().question()->buttons()[0]->click();
    CHECK(until([&] { return !w.editing(); }));
    // Стартовый экран: закрытие программы спрашивает и о загрузке
    w.close();
    CHECK(w.isVisible() && k.question() && k.question()->text().startsWith("Если закрыть программу сейчас"));
    if (k.question()) k.question()->buttons()[1]->click();
    QTest::qWait(60);
    CHECK(w.isVisible() && !*b.done);
    *b.end = 1;
    CHECK(until([&] { return *b.done == 1; }));
}

static std::vector<ModelInfo> testModels(const FileServer &net) {
    auto m = modelCatalogue();
    const auto put = [&](const char *id, const char *file) {
        for (ModelInfo &i : m) if (i.id == id) i.files = {{file, net.files.at(file).size(), sum(net.files.at(file)), {net.url("none"), net.url(std::string("go/") + file)}}};
    };
    put("lama", "lama.onnx");
    put("pp-ocrv6", "ocr.onnx");
    put("ffmpeg", "ffmpeg.zip");
    // Дополнение из двух архивов: распаковываются оба
    for (ModelInfo &i : m) if (i.id == "cuda") {
        i.files.clear();
        for (const char *f : {"ffmpeg.zip", "second.zip"}) i.files.push_back({f, net.files.at(f).size(), sum(net.files.at(f)), {net.url(std::string("go/") + f)}});
        i.take = {"/bin/ffmpeg.exe", "/lib/second.dll"};
    }
    return m;
}

struct Told { core::MessageKind kind; QString title, text; QList<MessageAction> actions; };

static void library(const QString &root, FileServer &net, engine::Engine &engine) {
    const QString set = root + "/lib";
    QDir().mkpath(set);
    QDir().mkpath(root + "/D1");
    QDir().mkpath(root + "/D2");
    Settings s(set);
    s.set("modelsFolder", QDir::toNativeSeparators(root + "/D1/LasSubbik 2 Модели"));
    s.set("serviceFolder", QDir::toNativeSeparators(root + "/D1/LasSubbik 2 Кэш"));
    s.set("tasksCollapsed", QJsonObject{{"download", true}});
    MainWindow w(engine, s, set + "/Data");
    w.resize(1366, 768);
    w.open();
    w.resize(1366, 768);
    QTest::qWait(100);
    Tasks &k = w.tasks();
    Library l(&w, s, k, set + "/Data", testModels(net));
    std::vector<Told> told;
    l.tell = [&](core::MessageKind kind, const QString &t, const QString &x, const QList<MessageAction> &a, bool, bool, qint64) { told.push_back({kind, t, x, a}); };
    l.fetch.waits = {20, 20};
    l.fetch.reserve = 0;
    l.move.reserve = 0;
    const int lama = l.find("lama"), ocr = l.find("pp-ocrv6"), ff = l.find("ffmpeg");

    SettingsWindow v(&w, w.workspace(), l, k, "RTX 4070 Ti", {s, w.commands(), w.keys(), {}, {}, {}});
    v.setAttribute(Qt::WA_DeleteOnClose, false);
    v.openAt({100, 60}, false, false);
    v.show(SettingsWindow::Models);
    CHECK(until([&] { return l.counted(); }));
    QTest::qWait(80);
    ModelsPage *m = v.models();
    CHECK(m && m->button(lama)->isEnabled() && m->button(lama)->text() == "Скачать" && m->button(l.find("sam3"))->isEnabled() && m->button(l.find("qwen3-asr"))->isEnabled());
    CHECK(m->verticalScrollBar()->maximum() > 0);
    save(v, "set-models");
    if (!m) return;

    // Скачать, остановить, докачать; связь рвётся, адрес переадресует
    net.wait = 3;
    click(m->button(lama));
    CHECK(until([&] { return l.taskOf(lama) && k.part(l.taskOf(lama)) > .3; }) && m->button(lama)->text() == "Остановить");
    net.wait = 300;       // снимок на медленном компьютере долгий: без этого загрузка успевает закончиться
    save(v, "set-models-busy");
    k.stop(l.taskOf(lama));
    CHECK(until([&] { return !l.taskOf(lama) && l.item(lama).state == Library::State::Part; }) && told.empty());
    CHECK(until([&] { return m->button(lama)->text() == "Докачать"; }) && l.item(lama).have > 500000);
    const quint64 had = l.item(lama).have, before = net.sent;
    net.wait = 0;
    net.cuts = 2;
    click(m->button(lama));
    CHECK(until([&] { return l.item(lama).state == Library::State::Ready; }) && net.sent - before < net.files["lama.onnx"].size() - had + 3000000);
    CHECK(told.size() == 1 && told[0].title == "Скачано: Стереть: быстро." && told[0].actions.isEmpty());
    CHECK(read(root + "/D1/LasSubbik 2 Модели/lama/lama.onnx") == net.files["lama.onnx"] && m->button(lama)->text() == "Удалить");
    // Архив: остаётся только нужное
    click(m->button(ff));
    CHECK(until([&] { return l.item(ff).state == Library::State::Ready; }));
    CHECK(QDir(root + "/D1/LasSubbik 2 Модели/ffmpeg").entryList(QDir::Files, QDir::Name) == QStringList({"LICENSE", "ffmpeg.exe", "package.json"}));
    CHECK(read(root + "/D1/LasSubbik 2 Модели/ffmpeg/ffmpeg.exe") == net.files["ffmpeg.exe"]);

    // Дополнение для NVIDIA: без такой видеокарты строки нет, с ней — есть; архивов два, удаление сначала отпускает файлы
    const int cuda = l.find("cuda");
    CHECK(!m->button(cuda));
    l.nvidia = 4ull << 30;
    m->refresh();
    CHECK(m->button(cuda) && m->button(cuda)->isEnabled() && m->button(cuda)->text() == "Скачать");
    if (m->button(cuda)) {
        m->ensureWidgetVisible(m->button(cuda));
        QTest::qWait(60);
        save(v, "set-models-cuda");
        click(m->button(cuda));
        CHECK(until([&] { return l.item(cuda).state == Library::State::Ready; }));
        const QString at = root + "/D1/LasSubbik 2 Модели/cuda";
        CHECK(QDir(at).entryList(QDir::Files, QDir::Name) == QStringList({"ffmpeg.exe", "package.json", "second.dll"}) && read(at + "/second.dll") == "вторая");
        int left = 0;
        l.leaving = [&] { ++left; };
        CHECK(until([&] { return m->button(cuda)->text() == "Удалить" && m->button(cuda)->isEnabled(); }));
        l.askRemove(cuda);
        if (l.question()) l.question()->buttons()[1]->click();
        CHECK(until([&] { return l.item(cuda).state == Library::State::Absent; }) && left == 1 && !QDir(at).exists());
        l.leaving = {};
    }
    told.clear();

    // Связи нет: плашка и «Повторить»
    told.clear();
    net.dead = true;
    l.download({ocr});
    CHECK(until([&] { return !told.empty(); }) && told[0].title == "Не получилось скачать «Текст с кадра»: нет связи с интернетом." && told[0].actions.size() == 1 && told[0].actions[0].text == "Повторить" && told[0].actions[0].valid());
    net.dead = false;
    // Места нет
    told.clear();
    l.fetch.freeSpace = [](const core::fs::path &) { return std::uint64_t(3000); };
    l.download({ocr});
    CHECK(until([&] { return !told.empty(); }) && told[0].title.contains("не хватает места: нужно") && told[0].actions.size() == 1 && told[0].actions[0].text.startsWith("Выбрать другую папку"));
    l.fetch.freeSpace = {};

    // Окно «нужно скачать»: уже скачанного в нём нет, потом действие начинается само
    told.clear();
    int ran = 0;
    bool same = true;
    l.mayStart = [&] { return [&] { return same; }; };
    until([&] { return l.item(ocr).state != Library::State::Unknown && !l.taskOf(ocr); });
    l.need("Для автосубтитров нужно скачать модели", "Один раз. Можно работать дальше: распознавание начнётся само, когда всё скачается.", {lama, ocr}, {"Распознать", [&] { ++ran; }});
    CHECK(until([&] { return l.asking() && l.asking()->isVisible(); }));  // если модели ещё считаются, окно ждёт счёта
    if (l.asking()) { l.asking()->setMetered("Подключение лимитное: загрузка 5,8 ГБ может стоить денег."); save(*l.asking(), "download-ask"); l.asking()->yes()->click(); }
    CHECK(until([&] { return ran == 1; }) && told.size() == 1 && told[0].actions.isEmpty());
    // Удалить с вопросом; человек тем временем менял проект — только плашка с кнопкой
    CHECK(until([&] { return l.item(ocr).state == Library::State::Ready; }));
    l.askRemove(ocr);
    CHECK(l.question() && l.question()->title().startsWith("Удалить «Текст с кадра»"));
    if (l.question()) l.question()->buttons()[1]->click();
    CHECK(until([&] { return l.item(ocr).state == Library::State::Absent; }) && !QDir(root + "/D1/LasSubbik 2 Модели/pp-ocrv6").exists());
    told.clear();
    same = false;
    l.download({ocr}, {}, {"Распознать", [&] { ++ran; }});
    CHECK(until([&] { return !told.empty(); }) && ran == 1 && told[0].actions.size() == 1 && told[0].actions[0].text == "Распознать");
    l.need("x", "y", {lama, ocr}, {"", [&] { ++ran; }});  // всё есть — сразу
    CHECK(until([&] { return ran == 2; }));

    // Модель уже качается: второго окна нет, действие начнётся после неё
    l.askRemove(ocr);
    if (l.question()) l.question()->buttons()[1]->click();
    CHECK(until([&] { return l.item(ocr).state == Library::State::Absent; }));
    told.clear();
    same = true;
    net.wait = 20;
    const int own = l.download({ocr});
    l.need("x", "y", {lama, ocr}, {"Распознать", [&] { ++ran; }});
    CHECK(until([&] { return k.list().size() == 2; }) && (!l.asking() || !l.asking()->isVisible()) && l.taskOf(ocr) == own);
    net.wait = 0;
    CHECK(until([&] { return ran == 3; }) && !l.taskOf(ocr) && told.size() == 1);

    // Место на диске
    const core::Cache cache(fp(root + "/D1/LasSubbik 2 Кэш"));
    const auto now = core::nowMs();
    const struct { const char *key, *name; int days, kb; } made[] = {{"p1", "интервью", 0, 2100}, {"p2", "обзор микрофона", 1, 1800}, {"p3", "влог 12", 3, 1600}, {"p4", "урок по монтажу", 5, 900}};
    for (const auto &x : made) core::writeFile(cache.project(x.key, x.name, now - x.days * 86400000ll) / "a.bin", std::string(std::size_t(x.kb) * 1000, 'a'));
    core::writeFile(fp(root + "/D1/чужое.txt"), "чужое");
    core::fs::create_directories(fp(root + "/D1/LasSubbik 2 Модели/Fonts"));
    core::writeFile(fp(root + "/D1/LasSubbik 2 Модели/Fonts/Мой.ttf"), "шрифт");
    v.show(SettingsWindow::Disk);
    DiskPage *d = v.disk();
    CHECK(d && until([&] { return d->clearButtons().size() == 4; }) && !m->isVisible() && d->isVisible());
    if (!d) return;
    QTest::qWait(60);
    save(v, "set-disk");
    d->clearButtons()[3]->click();
    CHECK(until([&] { return l.projects().size() == 3; }) && l.projects()[2].key == "p3");
    d->limitBox()->setCurrent(5);
    QTest::qWait(40);
    CHECK(d->limitField()->isVisible());
    save(v, "set-disk-own");
    d->limitBox()->setCurrent(0);
    CHECK(l.limitGb() == 10 && !d->limitField()->isVisible());
    // Нельзя: внутрь нынешней папки, сеть
    QString pick = root + "/D1/LasSubbik 2 Модели/lama";
    l.pickFolder = [&] { return pick; };
    d->chooseButton(Library::Models)->click();
    CHECK(until([&] { return l.problem(Library::Models).startsWith("Эта папка внутри"); }));
    save(v, "set-disk-bad");
    // Перенос с ходом; пока идёт — кнопки серые; остановка оставляет всё на месте
    told.clear();
    pick = root + "/D2";
    l.move.links = false;
    std::atomic<bool> hold{true};
    l.move.step = [&](const char *) { while (hold) Sleep(5); };
    d->chooseButton(Library::Models)->click();
    CHECK(until([&] { return l.moving(); }) && l.problem(Library::Models).isEmpty());
    const int mv = k.list().ordered().empty() ? 0 : k.list().ordered()[0]->id;
    CHECK(until([&] { return k.windowOf(mv) != nullptr; }) && !d->chooseButton(Library::Models)->isEnabled() && !d->everythingButton()->isEnabled() && d->allButton()->toolTip() == "Дождитесь конца задачи");
    CHECK(l.download({ocr}) == 0);
    if (k.windowOf(mv)) save(*k.windowOf(mv), "task-move");
    k.stop(mv);
    hold = false;
    CHECK(until([&] { return !l.moving(); }) && told.empty() && !QDir(root + "/D2/LasSubbik 2 Модели").exists() && l.folder(Library::Models).contains("D1"));
    l.move.step = {};
    d->chooseButton(Library::Models)->click();
    CHECK(until([&] { return !told.empty(); }) && told[0].title == "Модели перенесены" && l.folder(Library::Models).contains("D2"));
    CHECK(until([&] { return l.item(lama).state == Library::State::Ready; }) && !QDir(root + "/D1/LasSubbik 2 Модели").exists() && read(root + "/D2/LasSubbik 2 Модели/Fonts/Мой.ttf") == "шрифт");
    // Служебные файлы не переносятся: прежние стёрты
    pick = root + "/D2/LasSubbik 2 Кэш";
    QDir().mkpath(pick);
    d->chooseButton(Library::Service)->click();
    CHECK(until([&] { return l.folder(Library::Service).contains("D2") && l.projects().empty(); }) && !QDir(root + "/D1/LasSubbik 2 Кэш").exists());
    CHECK(read(root + "/D1/чужое.txt") == "чужое");
    // Удалить всё: шрифты остаются
    until([&] { return d->everythingButton()->isEnabled() && l.fonts().size() == 1; });
    d->everythingButton()->click();
    CHECK(l.question() && l.question()->title().startsWith("Удалить кэш, все модели, CUDA и FFmpeg ("));
    // Затемняется всё окно программы, а не только «Настройки»
    QWidget *dark = nullptr;
    for (QWidget *x : QApplication::topLevelWidgets()) if (x->objectName() == "dark" && x->isVisible()) dark = x;
    CHECK(dark && dark->geometry().contains(QRect(w.mapToGlobal(QPoint()), w.size())));
    if (l.question()) { save(*l.question(), "disk-everything"); l.question()->buttons()[1]->click(); }
    CHECK(until([&] { return l.item(lama).state == Library::State::Absent; }) && read(root + "/D2/LasSubbik 2 Модели/Fonts/Мой.ttf") == "шрифт");
    d->fontsButton()->click();
    CHECK(l.question() && l.question()->text().startsWith("Мой.ttf ") && l.question()->title().startsWith("Удалить 1 шрифт ("));
    if (l.question()) l.question()->buttons()[1]->click();
    CHECK(until([&] { return l.fonts().isEmpty(); }));

    // Всё вместе: стрелка возвращает к «Данным», показали на них же — тоже
    const QString home = QString::fromStdWString(fp(set).wstring());
    v.show(SettingsWindow::Disk);
    until([&] { return d->backButton(Library::Models)->isEnabled(); });
    CHECK(l.apart(Library::Service) && l.apart(Library::Models) && d->backButton(Library::Service)->isVisible() && !d->chooseButton(Library::All)->isEnabled());
    save(v, "set-disk-apart");
    core::fs::create_directories(fp(root + "/D2/LasSubbik 2 Модели/Fonts"));
    CHECK(core::writeFile(fp(root + "/D2/LasSubbik 2 Модели/Fonts/Мой.ttf"), "шрифт") == core::Error::None);
    d->backButton(Library::Service)->click();
    CHECK(until([&] { return !l.apart(Library::Service) && !QDir(root + "/D2/LasSubbik 2 Кэш").exists(); }) && l.folder(Library::Service) == home + "\\Кэш" && !d->backButton(Library::Service)->isVisible());
    told.clear();
    pick = set;
    until([&] { return d->chooseButton(Library::Models)->isEnabled(); });
    d->chooseButton(Library::Models)->click();
    until([&] { return !told.empty(); });
    if (!told.empty()) std::printf("Модели к остальным: %s\n", qPrintable(told[0].title + " " + told[0].text));
    CHECK(!told.empty() && !l.apart(Library::Models) && !s.value("modelsFolder").isString() && read(set + "/Модели/Fonts/Мой.ttf") == "шрифт" && !QDir(root + "/D2/LasSubbik 2 Модели").exists());
    // Все файлы разом: вопрос с местом и размером; внутрь себя и на занятое место — нельзя
    core::fs::path moved;
    l.moveAll = [&](const core::fs::path &to) { moved = to; };
    until([&] { return !l.locked(); });
    d->refresh();
    QTest::qWait(60);
    CHECK(d->chooseButton(Library::All)->isEnabled());
    save(v, "set-disk-together");
    pick = set + "/Модели";
    d->chooseButton(Library::All)->click();
    CHECK(until([&] { return l.problem(Library::All).startsWith("Эта папка внутри"); }));
    pick = root + "/D3";
    QDir().mkpath(pick + "/LasSubbik 2 Данные/занято");
    d->chooseButton(Library::All)->click();
    CHECK(until([&] { return l.question() && l.question()->isVisible(); }) && l.problem(Library::All).isEmpty() && l.question()->title() == "Перенести все файлы программы?" && l.question()->text().contains("D3\\LasSubbik 2 Данные (2)"));
    if (l.question()) { save(*l.question(), "disk-move-ask"); l.question()->buttons()[1]->click(); }
    CHECK(until([&] { return !moved.empty(); }) && moved == fp(root + "/D3/LasSubbik 2 Данные (2)") && s.value("filesTogether").isUndefined());
    l.settle();                               // папки не в корне диска: переносить нечего
    CHECK(s.value("filesTogether").toBool() && !l.moving());
    {
        std::atomic<bool> hold2{true};
        HomeMoveWindow h([&](std::stop_token stop, const std::function<void(std::uint64_t, std::uint64_t)> &say) {
            say(1400000000, 3400000000);
            while (hold2 && !stop.stop_requested()) Sleep(5);
            return core::FolderMove::Out{stop.stop_requested() ? core::FolderMove::Result::Stopped : core::FolderMove::Result::Done};
        });
        h.setAttribute(Qt::WA_DeleteOnClose, false);
        int ended = 0;
        h.onEnd = [&](const core::FolderMove::Out &o) { ended = o.result == core::FolderMove::Result::Stopped ? 1 : 2; };
        h.open();
        CHECK(until([&] { return h.percentText() == "41 %"; }));
        save(h, "home-move");
        h.close();                            // крестик — «Остановить», окно ждёт конца
        CHECK(h.isVisible() && until([&] { return ended == 1; }));
        h.close();
    }

    // Диск с папкой пропал: плашка при запуске, прежний путь помнится
    s.set("modelsFolder", QDir::toNativeSeparators(root + "/нет диска/LasSubbik 2 Модели"));
    s.set("modelsMade", true);
    told.clear();
    l.begin();
    CHECK(until([&] { return !told.empty(); }) && l.gone() && told[0].title.startsWith("Папка моделей не найдена") && told[0].actions[0].text == "Выбрать…");
    pick = root + "/D2";
    told[0].actions[0].run();
    CHECK(until([&] { return !l.gone(); }) && l.folder(Library::Models).contains("D2"));

    // Окно не замирает: загрузка и две задачи сразу
    v.show(SettingsWindow::Models);
    Trial a, b;
    k.start(trial(a, "speech", "Распознаю речь"));
    k.start(trial(b, "clean", "Проверяю текст"));
    l.download({lama, ff});
    QElapsedTimer t, gap;
    t.start();
    qint64 worst = 0;
    while (t.elapsed() < 2500) { gap.start(); QCoreApplication::processEvents(); worst = qMax(worst, gap.elapsed()); *a.part = t.elapsed() / 3000.; Sleep(1); }
    std::printf("Три задачи сразу: дольше всего окно занято %lld мс\n", worst);
    CHECK(worst < 100);
    *a.end = *b.end = 1;
    CHECK(until([&] { return k.list().size() == 0; }));
    v.close();
    w.hide();
}

static void network(FileServer &net, const QString &root) {
    WinHttp h;
    const std::string &s = net.files["lama.onnx"];
    core::FetchOptions o;
    o.waits = {20, 20, 20};
    o.reserve = 0;
    o.piece = 300000;
    const auto get = [&](const std::vector<std::string> &urls, std::stop_token stop = {}) { QDir(root + "/net").removeRecursively(); return core::fetchFile(h, {"f", s.size(), sum(s), urls}, fp(root + "/net/f"), o, stop); };
    net.cuts = 5;
    CHECK(get({net.url("lama.onnx")}).what == core::Fetch::Done && read(root + "/net/f") == s);
    net.cuts = 0;
    net.ranges = false;
    CHECK(get({net.url("go/lama.onnx")}).what == core::Fetch::Done && read(root + "/net/f") == s);
    net.ranges = true;
    const auto r = get({net.url("none")});
    CHECK(r.what == core::Fetch::Refused && r.code == 404);
    CHECK(get({"http://127.0.0.1:9/x", "не адрес"}).what == core::Fetch::Offline);
    // Сервер молчит — «Остановить» не ждёт сеть
    net.wait = 5000;
    std::stop_source stop;
    std::thread t([&] { Sleep(300); stop.request_stop(); });
    QElapsedTimer e;
    e.start();
    CHECK(get({net.url("lama.onnx")}, stop.get_token()).what == core::Fetch::Stopped && e.elapsed() < 1300);
    t.join();
    net.wait = 0;
    meteredConnection();                      // не падает; ответ зависит от компьютера
    // Испорченный архив и чужие имена
    core::writeFile(fp(root + "/bad.zip"), net.files["ffmpeg.zip"].substr(0, 5000));
    CHECK(unzip(fp(root + "/bad.zip"), [&](const std::string &) { return fp(root + "/x"); }, {}) == core::Error::Broken);
    std::string z = net.files["ffmpeg.zip"];
    z[z.size() / 2] = char(z[z.size() / 2] ^ 0x55);
    core::writeFile(fp(root + "/bad.zip"), z);
    CHECK(unzip(fp(root + "/bad.zip"), [&](const std::string &n) { return n.ends_with("ffmpeg.exe") ? fp(root + "/x.exe") : core::fs::path(); }, {}) != core::Error::None && !QFile::exists(root + "/x.exe") && !QFile::exists(root + "/x.exe.tmp"));
}

static void words() {
    CHECK(sizeText(1348432160) == "1,35 ГБ" && sizeText(5145531232) == "5,15 ГБ" && sizeText(19502694048) == "19,5 ГБ" && sizeText(208044816) == "208 МБ" && sizeText(4000000000) == "4 ГБ");
    CHECK(sizeText(4100000000, 2) == "4,1 ГБ" && sizeText(0) == "0 МБ" && sizeText(1000) == "1 МБ" && sizeText(100000000000, 2) == "100 ГБ" && sizeText(1000000000) == "1 ГБ");
    CHECK(!Notifier::worth(true, true, true, 99999) && Notifier::worth(false, true, false, 5) && Notifier::worth(false, false, true, 5) && !Notifier::worth(false, false, false, 19000) && Notifier::worth(false, false, false, 21000));
    std::set<std::string> ids;
    const auto named = [](const char *id) { return !id || tx(id) != QLatin1String(id); };
    for (const ModelInfo &m : modelCatalogue()) {
        CHECK(ids.insert(m.id).second && named(m.section) && named(m.title) && named(m.warn));
        for (const auto &f : m.files) { CHECK(f.size > 0 && f.sha256.size() == 64 && f.urls.size() == (f.name == "LICENSE.txt" || (m.id == "sam3" && f.name == "vision_encoder_fp16.onnx") || m.id == "aligner-ultra" || m.id == "tapnext" || m.id == "propainter" || m.id == "mossformer2" || m.id == "voice-isolator" || m.id == "cuda" ? 1u : 2u)); for (const auto &u : f.urls) CHECK(u.starts_with("https://")); }
    }
}

void showCrashes();                           // window_tests.cpp

// Просим больше, чем есть: файл пришёл целиком — это не обрыв
static void shortFile() {
    FileServer f;
    f.files["a.json"] = "коротко";
    WinHttp h;
    for (const bool ranges : {true, false}) {
        f.ranges = ranges;
        std::string got;
        const auto r = h.get(f.url("a.json"), 0, 4 << 20, [](const core::Http::Reply &) { return true; }, [&](const char *d, std::size_t n) { got.append(d, n); return true; }, {});
        CHECK(r.code == (ranges ? 206 : 200) && !r.cut && got == f.files["a.json"]);
    }
    f.cuts = 1;
    CHECK(h.get(f.url("a.json"), 0, 4 << 20, [](const core::Http::Reply &) { return true; }, [](const char *, std::size_t) { return true; }, {}).cut);
}

int tasksPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir dir;
    const QString root = dir.path();
    FileServer net;
    net.files["lama.onnx"] = noise(6000000, 1);
    net.files["ocr.onnx"] = noise(900000, 2);
    net.files["ffmpeg.exe"] = noise(700000, 3) + std::string(500000, 'x');
    QDir().mkpath(root + "/z/ffmpeg-9.1/bin");
    core::writeFile(fp(root + "/z/ffmpeg-9.1/bin/ffmpeg.exe"), net.files["ffmpeg.exe"]);
    core::writeFile(fp(root + "/z/ffmpeg-9.1/bin/ffplay.exe"), "не нужен");
    core::writeFile(fp(root + "/z/ffmpeg-9.1/LICENSE"), "GPL");
    QProcess p;
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start("C:/Windows/System32/tar.exe", {"-a", "-cf", root + "/ffmpeg.zip", "-C", root + "/z", "ffmpeg-9.1"});
    p.waitForFinished();
    net.files["ffmpeg.zip"] = read(root + "/ffmpeg.zip");
    QDir().mkpath(root + "/z/second/lib");
    core::writeFile(fp(root + "/z/second/lib/second.dll"), "вторая");
    QProcess p2;
    p2.start("C:/Windows/System32/tar.exe", {"-a", "-cf", root + "/second.zip", "-C", root + "/z", "second"});
    CHECK(p2.waitForFinished(20000));
    net.files["second.zip"] = read(root + "/second.zip");
    CHECK(net.files["ffmpeg.zip"].size() > 600000);
    words();
    network(net, root);
    shortFile();
    engine::Engine engine;
    {
        Settings settings(root + "/set");
        MainWindow w(engine, settings, root + "/set/Data");
        std::vector<QString> notes;
        w.notifier().instead = [&](const QString &t, const QString &) { notes.push_back(t); };
        w.open();
        w.resize(1366, 768);
        w.workspace().edit(core::withFps(w.workspace().project(), 50, 1), "Проверка");
        QTest::qWait(200);
        windows(w);
        closing(w);
        ShowWindow(w.hwnd(), SW_MAXIMIZE);
        QTest::qWait(60);
        CHECK(w.maxButton()->accessibleName() == tx("window.restore") && !QApplication::windowIcon().isNull() == (FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_GROUP_ICON) != nullptr));
        w.showMinimized();
        QTest::qWait(50);
        w.tell(core::MessageKind::Done, "Скачано: LaMa.", {}, {}, false, true, 10);
        w.tell(core::MessageKind::Done, "Готово", {}, {}, false, false, 10);
        CHECK(notes.size() == 1 && notes[0] == "Скачано: LaMa.");
        settings.set("windowsNotify", false);
        w.tell(core::MessageKind::Error, "Ошибка", {}, {}, false, false, 10);
        CHECK(notes.size() == 1);
        w.showNormal();
        w.hide();
    }
    library(root, net, engine);
    std::printf("Окна задач: проверок %d, не прошло %d\n", total, failed);
    std::fflush(stdout);
    return failed != 0;
}
