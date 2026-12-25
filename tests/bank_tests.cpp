// Кэш собранных кадров: сжатие, склад на диске, коды кадров и куски таймлайна.
#include "bank.h"
#include "framepack.h"
#include "join.h"
#include "picturecode.h"
#include "storage.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static const std::int64_t f = kFlicks / 30;
static fs::path dir;
template <class F> static bool until(F x, int ms = 10000) {
    for (int i = 0; i < ms; ++i) { if (x()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    return false;
}
static int off(const std::vector<std::uint32_t> &a, const std::vector<std::uint32_t> &b) {
    int most = a.size() == b.size() ? 0 : 9999;
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) for (const int c : {0, 10, 20}) most = std::max(most, std::abs(int(a[i] >> c & 1023) - int(b[i] >> c & 1023)));
    return most;
}

static void packing() {
    std::mt19937 r(1);
    int bad = 0;
    for (int k = 0; k < 600; ++k) {
        const int w = 1 + int(r() % 400), h = 1 + int(r() % 20);
        std::vector<std::uint32_t> s(std::size_t(w) * std::size_t(h)), d(s.size());
        for (auto &x : s) x = 3u << 30 | (k % 3 == 0 ? r() >> 2 : k % 3 == 1 ? (r() & 1 ? 0x3FFFFFFFu : 0u) : (512 + r() % 9) | (512 + r() % 9) << 10 | (300 + r() % 5) << 20);
        std::string o;
        packFrame(s.data(), std::size_t(w) * 4, w, h, o);
        if (!unpackFrame(o, w, h, d.data(), std::size_t(w) * 4) || off(s, d) > 1) ++bad;
        for (const auto x : d) if (x >> 30 != 3) { ++bad; break; }
        // Испорченное не роняет программу и не принимается за целое
        if (unpackFrame(std::string_view(o).substr(0, o.size() - 1), w, h, d.data(), std::size_t(w) * 4)) ++bad;
        for (int i = 0; i < 4; ++i) o[r() % o.size()] = char(r());
        unpackFrame(o, w, h, d.data(), std::size_t(w) * 4);
    }
    CHECK(bad == 0);
    // Ошибка вниз по кадру не копится
    std::vector<std::uint32_t> s(64 * 4000), d(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) { const std::uint32_t v = std::uint32_t(i / 64 * 1023 / 4000); s[i] = v | v << 10 | v << 20 | 3u << 30; }
    std::string o;
    packFrame(s.data(), 256, 64, 4000, o);
    CHECK(unpackFrame(o, 64, 4000, d.data(), 256) && off(s, d) <= 1);
}

static std::string codeOf(int n) { return quickHash("кадр " + std::to_string(n)); }
static std::vector<std::uint32_t> picture(int n, int w, int h) {
    std::mt19937 r{unsigned(n)};
    std::vector<std::uint32_t> s(std::size_t(w) * std::size_t(h));
    for (auto &x : s) x = r() >> 2 | 3u << 30;
    return s;
}

static void bank() {
    const int w = 640, h = 360;                            // шум: около мегабайта на кадр
    std::atomic<int> made = 0, came = 0;
    const fs::path at = dir / fromUtf8("склад");
    const auto put = [&](Bank &b, int n) { const auto s = picture(n, w, h); return b.put(codeOf(n), w, h, s.data(), std::size_t(w) * 4); };
    std::uint64_t one = 0;
    {
        Bank b([&] { ++came; });
        b.reserve = 1 << 20;                               // в облаке свободного места мало
        CHECK(!put(b, 1) && !b.has(codeOf(1)));            // папки нет — кэша нет
        b.setFolder(at, [&] { ++made; }, 1ull << 30);
        CHECK(until([&] { return !b.loading(); }) && b.count() == 0 && made == 0 && !fs::exists(at));   // пустая папка не заводится
        for (int i = 0; i < 20; ++i) CHECK(put(b, i));
        CHECK(made == 1 && b.count() == 20);
        one = b.size() / 20;
        const int before = came;
        b.want({codeOf(3), codeOf(19), codeOf(777)});
        CHECK(until([&] { return b.take(codeOf(3)) && b.take(codeOf(19)); }) && came > before && !b.take(codeOf(777)));
        const auto p = b.take(codeOf(3));
        CHECK(p->w == w && p->h == h && off(p->data, picture(3, w, h)) <= 1);
        b.want({codeOf(4)});
        CHECK(until([&] { return bool(b.take(codeOf(4))); }) && !b.take(codeOf(3)));
        CHECK(off(p->data, picture(3, w, h)) <= 1);        // взятый кадр остаётся цел, пока его держат
        const auto has = b.which({codeOf(1), codeOf(100), codeOf(2)});
        CHECK(has[0] && !has[1] && has[2]);
    }
    // Недописанный хвост и мусор после сбоя не мешают
    fs::path file;
    for (const auto &e : fs::directory_iterator(at)) file = e.path();
    fs::resize_file(file, fs::file_size(file) - 1000);
    { std::ofstream(at / "00000099.kadr", std::ios::binary) << "мусор мусор мусор мусор мусор мусор мусор мусор мусор мусор мусор мусор"; }
    {
        Bank b;
        b.reserve = 1 << 20;
        b.setFolder(at, {}, 1ull << 30);
        CHECK(until([&] { return !b.loading(); }) && b.count() == 19 && !b.has(codeOf(19)));
        CHECK(put(b, 19));
        b.want({codeOf(0), codeOf(19)});
        CHECK(until([&] { return b.take(codeOf(0)) && b.take(codeOf(19)); }) && off(b.take(codeOf(19))->data, picture(19, w, h)) <= 1);
        // Испорченный внутри кадр не показывается и забывается
        { std::fstream x(file, std::ios::in | std::ios::out | std::ios::binary); x.seekp(std::streamoff(one * 5 + one / 2)); x << "порча"; }
        b.want({codeOf(5)});
        CHECK(until([&] { return !b.has(codeOf(5)); }) && !b.take(codeOf(5)));
        // Папку почистили под рукой: файлы не заняты, кадров просто нет
        std::error_code ec;
        fs::remove_all(at, ec);
        CHECK(!ec && !fs::exists(at));
        b.want({codeOf(7)});
        CHECK(until([&] { return !b.has(codeOf(7)); }));
        CHECK(put(b, 7));
        b.want({codeOf(7), codeOf(8)});
        CHECK(until([&] { return bool(b.take(codeOf(7))); }));
        b.setFolder({}, {}, 0);
        CHECK(b.count() == 0 && !b.take(codeOf(7)) && b.size() == 0);
    }
    // Предел: уходит самое старое, больше предела не занято
    Bank b;
    b.reserve = 1 << 20;
    const fs::path little = dir / "small";
    const std::uint64_t limit = 300ull << 20;
    b.setFolder(little, {}, limit);
    CHECK(until([&] { return !b.loading(); }));
    const int many = int(limit / one) + 200;
    int no = 0;
    for (int i = 0; i < many; ++i) no += !put(b, i);
    b.reserve = 1ull << 60;                                // на диске мало места — кэш не растёт
    CHECK(!put(b, many));
    CHECK(no == 0 && b.size() <= limit && folderSize(little) <= limit && !b.has(codeOf(0)) && b.has(codeOf(many - 1)));
}

static void codes() {
    Project p;
    Track t;
    t.id = {1, 1};
    p.put(t);
    Media m;
    m.id = {2, 1};
    m.path = "a.mp4";
    m.duration = 100 * kFlicks;
    p.put(m);
    const auto clip = [&](int n, std::int64_t from, std::int64_t count, std::int64_t in) {
        Clip c;
        c.id = {3, std::uint64_t(n)};
        c.track = t.id;
        c.media = m.id;
        c.start = from * f;
        c.length = count * f;
        c.in = in * f;
        p.put(c);
    };
    clip(1, 0, 100, 300);
    clip(2, 100, 100, 900);
    const Grid g(p);
    std::string date = "1";
    const Stamp stamp = [&](const std::string &path) { return path == "нет" ? std::string() : path + date; };
    const auto all = [&] { std::vector<std::string> r; for (int i = 0; i < 220; ++i) r.push_back(pictureCode(p, i, g, stamp)); return r; };
    const auto differ = [&](const std::vector<std::string> &a, const std::vector<std::string> &b) { std::pair<int, int> r{-1, -1}; for (int i = 0; i < 220; ++i) if (a[std::size_t(i)] != b[std::size_t(i)]) { if (r.first < 0) r.first = i; r.second = i; } return r; };
    const auto change = [&](int n, auto how) { Clip c = *p.get<Clip>({3, std::uint64_t(n)}); how(c); p.put(c); };
    const auto a = all();
    CHECK(a[0].size() == 32 && a[0] != a[1] && a == all() && a[205].empty());
    using Two = std::pair<int, int>;
    const Project was = p;
    // Правка меняет только то, что затронула
    change(2, [](Clip &c) { c.size = 1.5; });
    CHECK(differ(a, all()) == Two(100, 199));
    p = was;
    change(1, [](Clip &c) { addEffect(c, EffectType::Blur); });
    CHECK(differ(a, all()) == Two(0, 99));
    change(1, [](Clip &c) { c.effects[0].on = false; });
    CHECK(all() == a);                                     // выключили — картинка прежняя
    p = was;
    change(1, [](Clip &c) { c.volume = .3; c.keepPitch = false; });
    CHECK(all() == a);                                     // звук картинку не меняет
    { Cue q; q.id = {5, 1}; q.end = 50 * f; q.text = "а"; p.put(q); Marker k; k.id = {6, 1}; p.put(k); }
    CHECK(all() == a);
    p = was;
    change(2, [](Clip &c) { c.start += 10 * f; });         // сдвинутый кусок остаётся готовым
    const auto moved = all();
    bool same = true;
    for (std::size_t i = 100; i < 200; ++i) same = same && moved[i + 10] == a[i];
    CHECK(same && moved[105].empty());
    p = was;
    change(1, [&](Clip &c) { Row r; r.keys = {{50 * f, {{1}, {}}}, {80 * f, {{0}, {}}}}; c.keys.set("opacity", r); });
    CHECK(differ(a, all()) == Two(51, 99));
    p = was;
    change(1, [](Clip &c) { c.reversed = true; });
    CHECK(differ(a, all()) == Two(0, 99));
    p = was;
    change(1, [](Clip &c) { addEffect(c, EffectType::Grain); });
    const auto grain = all();
    change(1, [](Clip &c) { c.effects[0].seed ^= 1; });
    CHECK(differ(grain, all()) == Two(0, 99));             // другой рисунок шума
    p = was;
    CHECK(setJoin(p, {3, 1}, JoinType::Dissolve, 20 * f));
    CHECK(differ(a, all()) == Two(90, 109));
    const auto st = stretches(p);
    CHECK(st.size() == 3 && st[0].from == 0 && st[0].to == 90 && st[1].to == 110 && st[1].clips.size() == 2 && st[2].to == 200 && st[2].clips.size() == 1 && st[2].clips[0] == Id{3, 2});
    p = was;
    { ProjectSettings s = *p.settings(); s.width = 1280; p.put(s); }
    CHECK(differ(a, all()) == Two(0, 199));
    p = was;
    date = "2";                                            // файл заменили
    CHECK(differ(a, all()) == Two(0, 199));
    { Media x = m; x.path = "нет"; p.put(x); }
    CHECK(all()[0].empty());
    p = was;
    clip(4, 230, 10, 0);
    const auto gap = stretches(p);
    CHECK(gap.size() == 3 && gap[2].from == 230 && gap[2].to == 240);
    // Быстрый счёт участков обязан совпасть с простым, где на каждый стык перебирается весь проект
    p = was;
    std::uint32_t dice = 7;
    const auto roll = [&](int n) { dice = dice * 1664525u + 1013904223u; return std::int64_t(dice >> 8) % n; };
    for (int i = 0; i < 300; ++i) clip(100 + i, 300 + i * 12, 12, 0);
    for (int i = 0; i < 300; i += 3) setJoin(p, {3, std::uint64_t(100 + i)}, JoinType::Dissolve, 5 * f);
    // Часть клипов без переходов сдвинута меньше чем на кадр: края не попадают на сетку
    for (int i = 2; i < 300; i += 3) if (roll(2)) { Clip x = *p.get<Clip>({3, std::uint64_t(100 + i)}); x.start += roll(int(f)); x.length -= 2 * f; p.put(x); }
    const auto fast = stretches(p);
    const Grid grid(p);
    bool right = fast.size() > 300;
    std::size_t joined = 0;
    for (const Stretch &x : fast) {
        std::vector<Id> ids;
        for (const Layer &l : layersAt(p, grid.time(x.from))) ids.push_back(l.clip->id);
        right = right && ids == x.clips;
        joined += x.clips.size() > 1;
    }
    CHECK(right);
    CHECK(joined == 100);
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    dir = fs::temp_directory_path() / ("lassubbik-bank-" + std::to_string(nowMs()));
    fs::create_directories(dir);
    packing();
    bank();
    codes();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Кэш кадров: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
