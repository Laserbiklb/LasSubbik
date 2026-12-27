#include "tongue.h"
#include "spoken.h"
#include <algorithm>

namespace neuro {
namespace {
constexpr int kTalk = 4096;                        // меток на вопрос и ответ
constexpr std::size_t kLongest = 6000;             // байт в вопросе: дальше ответу не хватит места
}  // namespace

// Из chat_template моделей, без размышлений вслух
std::string wrapped(Hunyuan size, const std::string &q) {
    if (size == Hunyuan::Middle) return "<|startoftext|>" + q + "<|extra_0|>";
    const std::string begin = "<｜hy_begin▁of▁sentence｜>", talk = "<｜hy_User｜>" + q + "<｜hy_Assistant｜>";
    return size == Hunyuan::Small ? begin + talk : begin + "<｜reasoning_mode｜>reasoning_effort:no_think" + talk + "<think></think>";
}

Tongue realTongue(const std::filesystem::path &model, Hunyuan size) {
    Tongue t;
    t.say = [model, size](Room &r, const std::string &q, int most) { return unloop(r.talk(model, {}, kTalk)->answer(wrapped(size, q), {}, most)); };
    t.loaded = [model](const Room &r) { return r.has(model); };
    return t;
}

Interpreted interpret(Bench &bench, const Tongue &tongue, const core::ToTranslate &what, std::stop_token stop, const std::function<void(const Interpreting &)> &progress) {
    using Clock = std::chrono::steady_clock;
    Interpreted r;
    const int count = int(what.cues.size());
    std::size_t next = 0;
    if (count) try {
        const auto done = bench.work(stop, [&](Room &room) {
            // Видеокарта не справилась — сюда приходят ещё раз, переведённое остаётся
            const bool gpu = room.card() >= 0;
            int said = 0;
            Clock::time_point began;
            for (; next < what.cues.size(); ++next) {
                room.check();
                const core::CueToTranslate &c = what.cues[next];
                const bool ready = said || !tongue.loaded || tongue.loaded(room);
                Interpreting now{!ready, gpu, int(next) + 1, count, -1};
                // Первая реплика ждёт загрузки: по ней время не считается
                if (said >= 4) now.left = int(std::chrono::duration<double>(Clock::now() - began).count() / (said - 1) * double(what.cues.size() - next));
                if (progress) progress(now);
                std::string q = core::questionFor(what, c);
                if (q.size() > kLongest) q = core::questionFor(what, c, false);
                if (q.size() > kLongest) continue;                         // такая реплика остаётся как была
                const int most = std::clamp(int(c.from.text.size()), 300, 1500);
                std::string a = tongue.say(room, q, most);
                // Соседи сбили — ещё раз без них. И так чужое — остаётся то, что короче
                if (const std::string alone = core::questionFor(what, c, false); core::strayed(a, c.from) && alone != q) {
                    room.check();
                    if (std::string b = tongue.say(room, alone, most); !core::strayed(b, c.from) || b.size() < a.size()) a = std::move(b);
                }
                core::RichText t = core::readAnswer(a, c.from);
                (gpu ? r.gpu : r.cpu) = true;
                if (!said++) began = Clock::now();
                if (!t.text.empty()) r.got.push_back({c.id, c.was, std::move(t)});
            }
        }, Bench::Use::Heavy);
        r.fellBack = done.fellBack;
        r.card = done.why;
    } catch (const Stopped &) {
    } catch (const Trouble &t) {
        r.trouble = t.what();
        r.kind = t.kind;
    } catch (const std::exception &e) {
        r.trouble = e.what();
        r.kind = Trouble::Failed;
    }
    r.stopped = stop.stop_requested();
    return r;
}

}  // namespace neuro
