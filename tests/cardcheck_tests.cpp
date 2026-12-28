// «Проверить мою видеокарту»: одинаковое сходится, сдвиг и другой цвет находятся; все видеокарты этого компьютера.
#include "cardcheck.h"
#include <cstdio>

using namespace render;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const auto dir = std::filesystem::temp_directory_path() / ("lassubbik-card-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(dir);
    const auto picture = dir / "p.bmp";
    CHECK(cardPicture(picture));
    const Shot empty = cardShot(cardScene(CardPart::Write, picture), nullptr, dir, {});
    for (const CardPart part : {CardPart::Picture, CardPart::Letters, CardPart::Masks}) {
        const Shot a = cardShot(cardScene(part, picture), nullptr, dir, {}), b = cardShot(cardScene(part, picture), nullptr, dir, {});
        CHECK(a && b && compare(part, a, b).says == CardSays::Same && compare(part, a, b).off == 0);
        if (!a) continue;
        CHECK(compare(part, a, empty).off > 2);                 // на кадре правда есть что сравнивать
        Shot moved = a, tinted = a, holed = a;
        for (std::size_t y = 0; y < std::size_t(a.h); ++y) for (std::size_t x = 1; x < std::size_t(a.w); ++x) for (std::size_t k = 0; k < 4; ++k) moved.dots[(y * std::size_t(a.w) + x) * 4 + k] = a.dots[(y * std::size_t(a.w) + x - 1) * 4 + k];
        for (std::size_t i = 0; i < tinted.dots.size(); i += 4) tinted.dots[i] = tinted.dots[i] * .95f;
        for (std::size_t y = 100; y < 200; ++y) for (std::size_t x = 100; x < 200; ++x) holed.dots[(y * std::size_t(a.w) + x) * 4 + 1] = 0;
        CHECK(compare(part, moved, a).says == CardSays::Differs);
        CHECK(compare(part, tinted, a).says == CardSays::Differs);
        CHECK(compare(part, holed, a).says == CardSays::Differs);
        CHECK(compare(part, {}, a).says == CardSays::Differs);
    }
    double last = 0;
    bool grows = true;
    const auto t = GetTickCount64();
    const auto all = checkCards(dir / "проба", [&](double p) { grows = grows && p > last && p <= 1.0001; last = p; }, {});
    std::printf("  видеокарт %zu, %.1f с\n", all.size(), double(GetTickCount64() - t) / 1000);
    static const char *const names[] = {"картинка", "надписи", "маски", "запись", "чтение"};
    for (const CardResult &r : all) {
        std::printf("  %s\n", r.card.c_str());
        for (const auto &p : r.parts) std::printf("    %-9s %s, отличие %.2f, далёких точек %.3f %% %s\n", names[int(p.part)], p.says == CardSays::Same ? "сходится" : p.says == CardSays::Cannot ? "не умеет" : "ОТЛИЧИЕ", p.off, p.far_, p.why.c_str());
        CHECK(r.good() && r.parts.size() == std::size_t(kCardParts));
    }
    CHECK(grows && (all.empty() || last > .999));
    CHECK(!std::filesystem::exists(dir / "проба" / "proba.mp4") && !std::filesystem::exists(dir / "проба" / "proba.bmp"));
    std::stop_source s;
    s.request_stop();
    CHECK(checkCards(dir, {}, s.get_token()).empty());
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::printf("Проверка видеокарты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
