// Перевод на этом компьютере: порядок, остановка, сбои. Нейросеть подставная.
#include "tongue.h"
#include "richtext.h"
#include <chrono>
#include <fstream>
#include <cstdio>

using namespace neuro;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

static core::ToTranslate cues(int n) {
    core::ToTranslate t;
    for (int i = 1; i <= n; ++i) { t.all.push_back("Line " + std::to_string(i)); t.cues.push_back({core::Id{1, std::uint64_t(i)}, i, {t.all.back(), {}}, "был"}); }
    return t;
}

// tongue_tests помощник --real модель.gguf реплики.txt [--cpu] — настоящий перевод: строка файла — реплика, теги <b>, <i> и другие понимаются
static int real(const char *model, const char *file, bool cpu) {
    core::ToTranslate t;
    std::ifstream in(file);
    for (std::string s; std::getline(in, s);) {
        if (!s.empty() && s.back() == '\r') s.pop_back();
        if (s.empty()) continue;
        const core::RichText from = core::fromMarkup(s, {});
        t.all.push_back(from.text);
        t.cues.push_back({core::Id{1, t.all.size()}, int(t.all.size()), from, {}});
    }
    Bench bench;
    bench.setCpuOnly(cpu);
    using Clock = std::chrono::steady_clock;
    const auto began = Clock::now();
    Clock::time_point second = began;
    const Interpreted r = interpret(bench, realTongue(model, Hunyuan::Small), t, {}, [&](const Interpreting &i) { if (i.now == 2) second = Clock::now(); });
    const double all = std::chrono::duration<double>(Clock::now() - began).count(), rest = std::chrono::duration<double>(Clock::now() - second).count();
    for (const core::Translated &x : r.got) std::printf("%s\n    %s\n", core::markupOf(t.cues[std::size_t(x.id.b - 1)].from, true).c_str(), core::markupOf(x.text, true).c_str());
    std::printf("реплик %zu из %zu, всего %.1f с, первая с загрузкой %.1f с, дальше %.0f мс на реплику, %s%s %s\n", r.got.size(), t.cues.size(), all, all - rest, rest * 1000 / double(std::max<std::size_t>(1, t.cues.size() - 1)),
                r.gpu ? "видеокарта " : "", r.cpu ? "процессор " : "", (r.trouble + r.card).c_str());
    return r.got.size() == t.cues.size() ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc > 1) Bench::setHelper(argv[1]);
    if (argc > 4 && std::string_view(argv[2]) == "--real") return real(argv[3], argv[4], argc > 5);
    CHECK(wrapped(Hunyuan::Small, "Q") == "<｜hy_begin▁of▁sentence｜><｜hy_User｜>Q<｜hy_Assistant｜>" && wrapped(Hunyuan::Middle, "Q") == "<|startoftext|>Q<|extra_0|>");
    CHECK(wrapped(Hunyuan::Large, "Q") == "<｜hy_begin▁of▁sentence｜><｜reasoning_mode｜>reasoning_effort:no_think<｜hy_User｜>Q<｜hy_Assistant｜><think></think>");
    Bench bench;
    bench.setCpuOnly(true);
    int asks = 0, breakAt = 0;
    std::stop_source stop;
    int stopAt = 0;
    Tongue t;
    t.loaded = [&](const Room &) { return asks > 0; };
    t.say = [&](Room &, const std::string &q, int most) {
        CHECK(most == 300);
        if (++asks == breakAt) throw std::runtime_error("сломалась");
        if (asks == stopAt) stop.request_stop();
        return "«RU " + q.substr(q.rfind('\n') + 1) + "»\n\n";
    };
    std::vector<Interpreting> seen;
    Interpreted r = interpret(bench, t, cues(6), {}, [&](const Interpreting &i) { seen.push_back(i); });
    CHECK(r.trouble.empty() && r.got.size() == 6 && r.got[0].text.text == "RU Line 1" && r.got[5].text.text == "RU Line 6" && r.got[5].was == "был" && r.cpu && !r.gpu && !r.stopped);
    CHECK(seen.size() == 6 && seen[0].loading && !seen[1].loading && seen[3].left == -1 && seen[4].left == 0 && seen[5].now == 6 && seen[5].of == 6);
    // Остановка и сбой: готовое остаётся
    asks = 0;
    stopAt = 3;
    r = interpret(bench, t, cues(6), stop.get_token());
    CHECK(r.stopped && r.trouble.empty() && r.got.size() == 3);
    asks = stopAt = 0;
    breakAt = 3;
    r = interpret(bench, t, cues(6), {});
    CHECK(!r.stopped && r.kind == Trouble::Failed && r.got.size() == 2);
    // Слишком длинная реплика пропускается; длинные соседи — отбрасываются
    asks = breakAt = 0;
    core::ToTranslate big = cues(2);
    big.all[0] = std::string(7000, 'a');
    big.cues[0].from.text = big.all[0];
    r = interpret(bench, t, big, {});
    CHECK(r.got.size() == 1 && r.got[0].text.text == "RU Line 2" && asks == 1);
    CHECK(interpret(bench, t, {}, {}).got.empty());
    std::printf("Перевод на этом компьютере: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
