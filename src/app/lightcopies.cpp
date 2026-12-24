#include "lightcopies.h"
#include "baker.h"
#include "download.h"
#include "files.h"
#include "lightcopy.h"
#include "library.h"
#include "report.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <dxgi.h>

namespace fs = std::filesystem;

namespace {
constexpr std::uint64_t kReserve = 10000000000ull;         // столько на диске остаётся всегда
QString shortName(const std::string &path) { return QFileInfo(QString::fromStdString(path)).fileName(); }
QString driveName(const fs::path &p) { return QString::fromStdWString(p.root_name().wstring()); }
// Встроенной видеокарте и 1080p бывает тяжело: ей копия мельче
int sizeFor(ID3D11Device *device) {
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC d{};
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&d))) return 720;
    return d.DedicatedVideoMemory >> 30 ? 1080 : 720;
}
}  // namespace

fs::path LightCopies::nameOf(const fs::path &file) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec) return {};
    const auto time = fs::last_write_time(file, ec);
    if (ec) return {};
    return core::quickHash(core::toUtf8(fs::absolute(file, ec)) + " " + std::to_string(size) + " " + std::to_string(time.time_since_epoch().count())) + ".light.mp4";
}

LightCopies::LightCopies(QObject *parent, Tasks &tasks, player::Stage &stage) : QObject(parent), m_tasks(tasks), m_stage(stage) {
    m_watch.setInterval(100);
    connect(&m_watch, &QTimer::timeout, this, [this] { *m_wait = playing && playing(); });
    freeSpace = [](const fs::path &p) { return core::freeSpace(p); };
}

void LightCopies::setPlace(const fs::path &folder, std::function<void()> make) {
    if (folder != m_folder) m_asked.clear();
    m_folder = folder;
    m_make = std::move(make);
    look();
}

void LightCopies::setProject(const core::Project &p) {
    m_project = p;
    QStringList files;
    p.each<core::Media>([&](const core::Media &m) { if (m.type == 0) files << QString::fromStdString(m.path); });
    files.sort();
    if (files == m_files) return;
    m_files = files;
    look();
}

void LightCopies::look() {
    if (m_looking) { m_again = true; return; }
    if (m_folder.empty() || m_files.isEmpty()) { m_ready = 0; return m_stage.setLights({}); }
    m_looking = true;
    auto found = std::make_shared<player::Stage::Lights>();
    report::background(this, [found, files = m_files, folder = m_folder] {
        std::error_code ec;
        for (const QString &f : files) {
            const std::string path = f.toStdString();
            const fs::path name = nameOf(core::fromUtf8(path));
            if (!name.empty() && fs::is_regular_file(folder / name, ec)) (*found)[path] = folder / name;
        }
    }, [this, found] {
        m_looking = false;
        if (std::exchange(m_again, false)) return look();
        m_ready = int(found->size());
        m_stage.setLights(std::move(*found));
    });
}

void LightCopies::offer(const core::Id &id, bool memory) {
    const auto m = m_project.get<core::Media>(id);
    if (!m || m_folder.empty() || !tell) return;
    const QString key = QString::fromStdString(m->path);
    if (m_asked.contains(key) || m_tasksOf.contains(key)) return;
    m_asked.insert(key);
    auto may = std::make_shared<bool>(false);
    // Копия займёт примерно 1,5 МБ на секунду; не влезает в предел кэша — не предлагаем
    const std::uint64_t need = std::uint64_t(double(std::max<std::int64_t>(0, m->duration)) / double(core::kFlicks) * 1.5e6), most = limit ? limit() : ~0ull;
    report::background(this, [may, need, most, folder = m_folder, make = m_make, path = m->path] {
        const fs::path name = nameOf(core::fromUtf8(path));
        if (name.empty() || need > most) return;
        fs::path mark = folder / name;
        mark += L".asked";
        std::error_code ec;
        if (fs::exists(mark, ec) || fs::exists(folder / name, ec)) return;
        // Отметка переживает закрытие программы: второй раз не спросим
        if (make) make();
        core::writeFile(mark, "");
        *may = true;
    }, [this, may, memory, path = m->path, folder = m_folder] {
        if (!*may || folder != m_folder) return;
        tell(core::MessageKind::Info, tx(memory ? "light.memory" : "light.offer").arg(shortName(path)), tx(memory ? "light.memory.text" : "light.offer.text"),
             {{tx("light.make"), [this, path] { start(path); }, [this, folder] { return folder == m_folder; }}}, true, 0);
    });
}

void LightCopies::start(const std::string &path) {
    const QString key = QString::fromStdString(path);
    if (m_folder.empty() || m_tasksOf.contains(key)) return;
    struct Out { media::LightResult r; bool noSpace = false; std::uint64_t need = 0, free = 0; };
    auto out = std::make_shared<Out>();
    std::int64_t length = 0;
    m_project.each<core::Media>([&](const core::Media &m) { if (m.path == path) length = m.duration; });
    const std::uint64_t need = std::uint64_t(double(std::max<std::int64_t>(0, length)) / double(core::kFlicks) * 1.5e6) + kReserve;
    const QString name = shortName(path);
    QElapsedTimer t;
    t.start();
    TaskSpec s;
    s.group = core::TaskGroup::Background;
    s.kind = "light";
    s.window = false;
    s.text.name = tx("light.task").arg(name);
    s.text.note = tx("light.note");
    s.text.stopTitle = tx("light.stop");
    s.text.stopText = tx("light.stop.text");
    s.text.busyTitle = tx("light.busy");
    s.text.busyText = tx("light.busy.text");
    s.work = [out, path, need, held = m_stage.baker() ? m_stage.baker()->held() : nullptr, folder = m_folder, make = m_make, space = freeSpace, card = m_stage.baker() ? m_stage.baker()->card() : std::nullopt, wait = m_wait](TaskControl &c) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        // Кэш собранных кадров на это время уступает: вместе они делались в несколько раз дольше
        struct Hold {
            std::shared_ptr<std::atomic<int>> n;
            explicit Hold(std::shared_ptr<std::atomic<int>> x) : n(std::move(x)) { if (n) ++*n; }
            ~Hold() { if (n) --*n; }
        } hold(held);
        const fs::path file = core::fromUtf8(path), name = nameOf(file);
        out->r.fail = media::Fail::NotFound;
        if (name.empty()) return;
        if (out->free = space(folder); out->free < need) { out->noSpace = true; out->need = need; return; }
        out->r.fail = media::Fail::Broken;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        if (!card || !player::quietDevice(*card, device, context)) return;
        if (make) make();
        // Согласились: прервётся — в другой раз можно спросить снова
        std::error_code ec;
        fs::path mark = folder / name;
        mark += L".asked";
        fs::remove(mark, ec);
        auto index = std::make_shared<core::FrameIndex>();
        if (out->r.fail = media::indexFile(file, *index, c.stop()); out->r.fail != media::Fail::None) return;
        media::LightJob j;
        j.from = file;
        j.to = folder / name;
        j.index = index;
        j.device = device.Get();
        j.context = context.Get();
        j.less = sizeFor(device.Get());
        j.progress = [&c](double p) { c.part(p); };
        j.wait = [wait] { return wait->load(); };
        out->r = media::makeLight(j, c.stop());
        if (out->r.full) { out->noSpace = true; out->need = need; out->free = space(folder); }
    };
    s.done = [this, key, path, name, out, t, folder = m_folder](bool stopped) {
        m_tasksOf.remove(key);
        if (m_tasksOf.isEmpty()) m_watch.stop();
        if (stopped) return;
        core::note("light.done", {{"fail", int(out->r.fail)}, {"ms", t.elapsed()}, {"w", out->r.w}, {"h", out->r.h}});
        if (folder == m_folder) look();
        if (!tell) return;
        const auto again = MessageAction{tx("light.again"), [this, path] { start(path); }, [this, folder] { return folder == m_folder; }};
        if (out->noSpace) tell(core::MessageKind::Error, tx("disk.nospace").arg(driveName(folder), sizeText(out->need), sizeText(out->free)), {}, {again}, false, t.elapsed());
        else if (out->r.fail != media::Fail::None) tell(core::MessageKind::Error, tx("light.failed").arg(name), tx("light.failed.text"), {again}, false, t.elapsed());
        else tell(core::MessageKind::Done, tx("light.done"), tx("light.done.text").arg(name), {}, false, t.elapsed());
    };
    *m_wait = playing && playing();
    m_watch.start();
    m_tasksOf.insert(key, m_tasks.start(std::move(s)));
}
