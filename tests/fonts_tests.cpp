// Шрифты Windows и папки программы: список, порядок поиска, перемены на ходу.
#include "face.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using letters::Family;

int main(int argc, char **) {
    std::system("chcp 65001 >nul");
    const auto fonts = letters::systemFonts();
    const auto t = std::chrono::steady_clock::now();
    const std::vector<Family> all = fonts->families();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    if (argc > 1) for (const Family &f : all) std::printf("%s | %d | %s\n", f.name.c_str(), f.faces, f.russian ? "рус" : "");
    std::printf("Семейств %d, прочитаны за %.0f мс\n", int(all.size()), ms);
    const auto find = [](const std::vector<Family> &l, const std::string &n) { const auto i = std::find_if(l.begin(), l.end(), [&](const Family &f) { return f.name == n; }); return i == l.end() ? Family() : *i; };
    CHECK(all.size() > 20 && find(all, "Arial").russian && find(all, "Arial").faces >= 4 && !find(all, "Arial").ours);
    CHECK(find(all, "Segoe UI").faces >= 6 && !find(all, "Webdings").russian);
    CHECK(std::none_of(all.begin(), all.end(), [](const Family &f) { return f.name[0] == '@' || f.name[0] == '.'; }));
    CHECK(fonts->known("arial") && fonts->known("Segoe UI Semibold") && !fonts->known("Нет такого") && !fonts->known("Inter Проба"));
    const auto low = [](std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; };
    const auto file = [&](const char *family, bool bold = false) { const auto f = fonts->face({family, bold, false}); letters::FontFile r; if (f) r = f->file(); r.path = low(r.path); return r; };
    // Старое имя — своё начертание; жирный у семейства — настоящий
    CHECK(file("Segoe UI Semibold").path != file("Segoe UI").path && !file("Arial", true).boldened && file("Arial", true).path != file("Arial").path);

    const fs::path dir = fs::temp_directory_path() / ("las_fonts_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    const bool had = fonts->known("Inter");
    const int version = fonts->version();
    const std::string folder = low(dir.string());
    fonts->refresh(dir.string());
    CHECK(fonts->version() == version + 1 && fonts->families().size() == all.size());
    fs::copy_file(LAS_FONTS "/Inter-Regular.ttf", dir / "Inter-Regular.ttf");
    { std::ofstream(dir / "Битый.ttf") << "это не шрифт"; std::ofstream(dir / "Inter-Bold.ttf.part") << "недокачан"; }
    fonts->refresh();
    std::vector<Family> now = fonts->families();
    const Family inter = find(now, "Inter");
    CHECK(inter.ours && inter.russian && inter.files.size() == 1 && now.size() == all.size() + (had ? 0 : 1));
    CHECK(file("Inter").path.starts_with(folder));
    if (!had) CHECK(inter.faces == 1 && file("Inter", true).boldened);     // жирного файла нет — утолщаем сами
    fs::copy_file(LAS_FONTS "/Inter-Bold.ttf", dir / "Inter-Bold.ttf");
    fonts->refresh();
    CHECK(!file("Inter", true).boldened && file("Inter", true).path.ends_with("inter-bold.ttf") && find(fonts->families(), "Inter").faces >= 2);
    // Переменный шрифт: одна строка, жирность — по оси
    if (const fs::path bahn = "C:/Windows/Fonts/bahnschrift.ttf"; fs::exists(bahn)) {
        fs::copy_file(bahn, dir / "bahn.ttf");
        fonts->refresh();
        const auto thin = file("Bahnschrift"), bold = file("Bahnschrift", true);
        const auto weight = [](const letters::FontFile &f) { for (const auto &[tag, v] : f.axes) if (tag == 0x77676874) return v; return 0.f; };
        CHECK(thin.path.starts_with(folder) && bold.path == thin.path && weight(thin) == 400 && weight(bold) == 700 && !bold.boldened);
        CHECK(find(fonts->families(), "Bahnschrift").faces == find(all, "Bahnschrift").faces);
    }
    // Файл, которым рисовали, можно удалить: и он сразу пропадает
    const auto held = fonts->face({"Inter"});
    CHECK(held && held->outline(held->shape(U"Ж", 20).at(0).glyph)->kinds.size() > 3);
    std::error_code ec;
    for (const char *n : {"Inter-Regular.ttf", "Inter-Bold.ttf", "bahn.ttf"}) if (fs::exists(dir / n)) CHECK(fs::remove(dir / n, ec) && !ec);
    fonts->refresh();
    CHECK(fonts->known("Inter") == had && fonts->families().size() == all.size() && held->outline(held->shape(U"Щ", 20).at(0).glyph)->kinds.size() > 3);
    fonts->refresh("");
    fs::remove_all(dir, ec);
    CHECK(!fs::exists(dir));
    std::printf("Шрифты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
