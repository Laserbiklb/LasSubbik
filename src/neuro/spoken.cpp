#include "spoken.h"
#include "mel.h"
#include <algorithm>
#include <cmath>

namespace neuro {
namespace {
constexpr int kBlock = 256;                        // столько меток подаётся разом: память не растёт с квадратом длины
constexpr int kWindow = 8, kWindowTokens = kWindow * hear::kChunkTokens;       // звук слышен окнами по 8 секунд, друг от друга они не зависят
constexpr int kTurn = kWindow * 2 * hear::kChunk;  // за раз — 16 секунд: весь отрывок в видеопамять не помещается
constexpr int kLongest = 1024;                     // меток в ответе на один отрывок

Tensor empty(Type t, int heads, int size) {
    Tensor e;
    e.type = t;
    e.dims = {1, heads, 0, size};
    return e;
}
Tensor made(Type t, std::vector<std::int64_t> dims, const std::vector<float> &v) {
    if (t != Type::Half) return Tensor(std::move(dims), v);
    std::vector<std::uint16_t> h(v.size());
    std::transform(v.begin(), v.end(), h.begin(), toHalf);
    return Tensor(Type::Half, std::move(dims), h.data());
}
std::vector<float> floats(const Tensor &t) {
    std::vector<float> r(t.count());
    if (t.type == Type::Half) std::transform(t.as<std::uint16_t>(), t.as<std::uint16_t>() + r.size(), r.begin(), fromHalf);
    else if (t.type == Type::Float) std::copy_n(t.as<float>(), r.size(), r.begin());
    else throw std::runtime_error("нейросеть ответила не теми числами");
    return r;
}
const Model::Slot &slot(const std::vector<Model::Slot> &all, const std::string &name) {
    for (const auto &s : all) if (s.name == name) return s;
    throw std::runtime_error("у нейросети нет входа " + name);
}

// Текстовая часть: помнит прочитанное и читает дальше кусками
class Reading {
public:
    // most — сколько меток будет самое большее: модели, которая дописывает память на месте, она отводится сразу
    Reading(std::shared_ptr<Model> m, std::size_t most) : m_model(std::move(m)) {
        for (const auto &s : m_model->ins) m_inPlace |= s.name == "seqlens_k";
        const auto room = std::int64_t((most + 255) / 256 * 256);
        for (const auto &s : m_model->ins) {
            if (!s.name.starts_with("past_key_values.")) continue;
            if (s.dims.size() != 4 || s.dims[1] < 1 || s.dims[3] < 1) throw std::runtime_error("память нейросети непонятной формы");
            m_names.push_back(s.name);
            m_empty.push_back(empty(s.type, int(s.dims[1]), int(s.dims[3])));
        }
        m_kept.resize(m_names.size());
        if (m_inPlace) for (std::size_t i = 0; i < m_kept.size(); ++i) m_kept[i] = m_model->make(m_empty[i].type, {1, m_empty[i].dims[1], room, m_empty[i].dims[3]});
    }
    std::vector<Got> read(const std::vector<float> &rows, int width, std::vector<Input> more, const std::vector<std::string> &answers) {
        const std::int64_t n = std::int64_t(rows.size()) / width;
        const Tensor e = made(slot(m_model->ins, "inputs_embeds").type, {1, n, width}, rows);
        std::vector<std::int64_t> at(static_cast<std::size_t>(n)), seen(std::size_t(m_read + n), 1);
        for (std::int64_t i = 0; i < n; ++i) at[std::size_t(i)] = m_read + i;
        const Tensor place({1, n}, at), mask({1, m_read + n}, seen);
        more.emplace_back("inputs_embeds", e);
        more.emplace_back("position_ids", place);
        for (const auto &s : m_model->ins) if (s.name == "attention_mask") more.emplace_back(s.name, mask);
        const std::int32_t last = std::int32_t(m_read + n - 1), all = last + 1;
        const Tensor lastOne(Type::Int32, {1, 1}, &last), total(Type::Int32, {1}, &all);
        if (m_inPlace) { more.emplace_back("seqlens_k", lastOne); more.emplace_back("total_sequence_length", total); }
        std::vector<Want> want;
        for (const auto &a : answers) want.push_back({a});
        for (std::size_t i = 0; i < m_names.size(); ++i) {
            if (m_kept[i]) more.emplace_back(m_names[i], m_kept[i]);
            else more.emplace_back(m_names[i], m_empty[i]);
            want.push_back({"present" + m_names[i].substr(15), true, m_inPlace ? m_kept[i] : nullptr});
        }
        auto got = m_model->run(more, want);
        for (std::size_t i = 0; i < m_names.size(); ++i) m_kept[i] = std::move(got[answers.size() + i].kept);
        got.resize(answers.size());
        m_read += n;
        return got;
    }
    bool inPlace() const { return m_inPlace; }

private:
    const std::shared_ptr<Model> m_model;
    std::vector<std::string> m_names;
    std::vector<Tensor> m_empty;
    std::vector<KeptPtr> m_kept;
    std::int64_t m_read = 0;
    bool m_inPlace = false;
};

// Строки таблицы для меток; на месте звука — ответ звуковой части
std::vector<float> rowsFor(const Rows &table, const std::vector<std::int64_t> &ids, std::int64_t pad, const std::vector<float> &sound) {
    const auto w = std::size_t(table.width());
    if (std::size_t(std::count(ids.begin(), ids.end(), pad)) * w != sound.size()) throw std::runtime_error("нейросеть услышала звук другой длины");
    std::vector<float> r(ids.size() * w);
    std::size_t used = 0;
    for (std::size_t i = 0; i < ids.size(); ++i)
        if (ids[i] == pad) { std::copy_n(sound.data() + used, w, r.data() + i * w); used += w; }
        else table.copy(ids[i], r.data() + i * w);
    return r;
}
std::vector<float> part(const std::vector<float> &all, int width, std::size_t from, std::size_t n) {
    const auto a = all.begin() + std::ptrdiff_t(from * std::size_t(width));
    return {a, a + std::ptrdiff_t(n * std::size_t(width))};
}
void add(std::vector<std::int64_t> &to, const std::vector<std::int64_t> &more) { to.insert(to.end(), more.begin(), more.end()); }
// Слабой видеокарте звуковая часть больше не нужна — место для текстовой
void makeRoom(Room &r, const std::filesystem::path &audio) {
    if (r.card() >= 0) { const Card *c = bestCard(r.cards()); if (c && levelOf(*c) == Level::Strong) return; }
    r.unload(audio);
}
}  // namespace

std::string unloop(const std::string &s) {
    constexpr std::size_t many = 20, longest = 40;         // длина повтора — в байтах: до двадцати русских букв
    std::string r;
    for (std::size_t i = 0; i < s.size();) {
        bool found = false;
        for (std::size_t k = 1; k <= longest && i + k * many < s.size() + 1; ++k) {
            if ((static_cast<unsigned char>(s[i]) & 0xC0) == 0x80 || (i + k < s.size() && (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80)) continue;
            std::size_t n = 1;
            while (i + (n + 1) * k <= s.size() && !s.compare(i + n * k, k, s, i, k)) ++n;
            if (n <= many) continue;
            r.append(s, i, k);
            i += n * k;
            found = true;
            break;
        }
        if (!found) r += s[i++];
    }
    return r;
}

Listener::Listener(SpokenFiles f) : m_files(std::move(f)), m_tokens(m_files.tokens), m_rows(m_files.words) {}

std::vector<float> Listener::hear(Room &r, const std::vector<float> &sound) const {
    const auto mel = hear::melOf(sound.data(), sound.size());
    const auto m = r.load((r.card() < 0 ? m_files.cpu : m_files.card).audio);
    std::vector<float> all;
    for (int from = 0; from < mel.frames; from += kTurn) {
        const int n = std::min(kTurn, mel.frames - from), wide = (n + hear::kChunk - 1) / hear::kChunk * hear::kChunk;
        std::vector<float> padded(std::size_t(hear::kBands) * std::size_t(wide));
        std::vector<std::int64_t> real(static_cast<std::size_t>(wide));
        for (int b = 0; b < hear::kBands; ++b) std::copy_n(mel.data.data() + std::ptrdiff_t(b) * mel.frames + from, n, padded.data() + std::ptrdiff_t(b) * wide);
        std::fill_n(real.begin(), n, 1);
        const Tensor x({1, hear::kBands, wide}, padded), mask({1, wide}, real);
        const auto got = floats(m->run({{"input_features", x}, {"input_features_mask", mask}}, {{"audio_embeds"}})[0].value);
        all.insert(all.end(), got.begin(), got.end());
    }
    return all;
}

std::string Listener::text(Room &r, const std::vector<float> &heard, const std::string &hint, const std::function<void(double)> &progress) const {
    const auto &files = r.card() < 0 ? m_files.cpu : m_files.card;
    makeRoom(r, files.audio);
    const auto pad = m_tokens.special("<|audio_pad|>"), begin = m_tokens.special("<|im_start|>"), end = m_tokens.special("<|im_end|>"), over = m_tokens.special("<|endoftext|>");
    std::vector<std::int64_t> ids{begin};
    add(ids, m_tokens.encode("system\n" + hint));
    ids.push_back(end);
    add(ids, m_tokens.encode("\n"));
    ids.push_back(begin);
    add(ids, m_tokens.encode("user\n"));
    ids.push_back(m_tokens.special("<|audio_start|>"));
    ids.insert(ids.end(), heard.size() / std::size_t(m_rows.width()), pad);
    ids.push_back(m_tokens.special("<|audio_end|>"));
    ids.push_back(end);
    add(ids, m_tokens.encode("\n"));
    ids.push_back(begin);
    add(ids, m_tokens.encode("assistant\nlanguage English"));
    ids.push_back(m_tokens.special("<asr_text>"));
    const auto rows = rowsFor(m_rows, ids, pad, heard);

    Reading reading(r.load(files.text), ids.size() + kLongest);
    // Последняя метка идёт отдельно: оценки всех слов нужны только после неё.
    // Память на месте — весь запрос сразу: второй кусок DirectML считает неверно, и вместо текста выходит одна точка
    const std::size_t block = reading.inPlace() ? ids.size() : kBlock;
    for (std::size_t i = 0; i + 1 < ids.size();) {
        const std::size_t n = std::min(block, ids.size() - 1 - i);
        reading.read(part(rows, m_rows.width(), i, n), m_rows.width(), {}, {});
        i += n;
        if (progress) progress(.2 * double(i) / double(ids.size()));
    }
    std::vector<float> row = part(rows, m_rows.width(), ids.size() - 1, 1);
    std::vector<std::int64_t> said;
    const double expected = std::max(8., double(heard.size()) / m_rows.width() / hear::kChunkTokens * 4);       // меток в секунду живой речи — около четырёх
    while (said.size() < kLongest) {
        const auto scores = floats(reading.read(row, m_rows.width(), {}, {"logits"})[0].value);
        const auto id = std::int64_t(std::max_element(scores.begin(), scores.end()) - scores.begin());
        if (id == end || id == over) break;
        said.push_back(id);
        m_rows.copy(id, row.data());
        if (progress) progress(.2 + .8 * std::min(.99, double(said.size()) / expected));
    }
    std::string text = unloop(m_tokens.decode(said));
    const auto from = text.find_first_not_of(" \n\t"), to = text.find_last_not_of(" \n\t");
    if (progress) progress(1);
    return from == std::string::npos ? std::string() : text.substr(from, to - from + 1);
}

Timer::Timer(SpokenFiles f) : m_files(std::move(f)), m_tokens(m_files.tokens), m_rows(m_files.words) {}

std::vector<float> Timer::hear(Room &r, const std::vector<float> &sound) const {
    const auto mel = hear::melOf(sound.data(), sound.size());
    const auto m = r.load((r.card() < 0 ? m_files.cpu : m_files.card).audio);
    std::vector<float> all;
    for (int from = 0; from < mel.frames; from += kTurn) {
        const int n = std::min(kTurn, mel.frames - from), windows = (n + kWindow * hear::kChunk - 1) / (kWindow * hear::kChunk), chunks = windows * kWindow, tokens = hear::tokensOf(n);
        std::vector<float> x(std::size_t(chunks) * hear::kBands * hear::kChunk), valid(std::size_t(windows) * kWindowTokens);
        for (int f = 0; f < n; ++f) for (int b = 0; b < hear::kBands; ++b) x[std::size_t((f / hear::kChunk * hear::kBands + b) * hear::kChunk + f % hear::kChunk)] = mel.at(b, from + f);
        std::fill_n(valid.begin(), tokens, 1.f);
        const Tensor a({chunks, 1, hear::kBands, hear::kChunk}, x), v({windows, kWindowTokens}, valid);
        const auto got = floats(m->run({{"mel", a}, {"valid", v}}, {{"audio_embeds"}})[0].value);
        const std::size_t need = std::size_t(tokens) * std::size_t(m_rows.width());
        if (got.size() < need) throw std::runtime_error("нейросеть ответила не теми числами");
        all.insert(all.end(), got.begin(), got.begin() + std::ptrdiff_t(need));
    }
    return all;
}

std::vector<hear::Times> Timer::times(Room &r, const std::vector<float> &heard, const std::vector<float> &sound, const std::vector<std::string> &words) const {
    const auto &files = r.card() < 0 ? m_files.cpu : m_files.card;
    std::vector<std::size_t> which;                // у каких слов есть что искать
    std::vector<std::vector<std::int64_t>> pieces;
    for (std::size_t i = 0; i < words.size(); ++i)
        if (const auto w = hear::bare(words[i]); !w.empty()) { which.push_back(i); pieces.push_back(m_tokens.encode(w)); }
    if (which.empty() || sound.empty()) return std::vector<hear::Times>(words.size());

    makeRoom(r, files.audio);
    const std::size_t tokens = heard.size() / std::size_t(m_rows.width());
    const auto pad = m_tokens.special("<|audio_pad|>"), mark = m_tokens.special("<timestamp>");
    std::vector<std::int64_t> ids{m_tokens.special("<|audio_start|>")};
    ids.insert(ids.end(), tokens, pad);
    ids.push_back(m_tokens.special("<|audio_end|>"));
    std::vector<std::size_t> marks;
    for (const auto &p : pieces) { add(ids, p); for (int k = 0; k < 2; ++k) { marks.push_back(ids.size()); ids.push_back(mark); } }
    const auto rows = rowsFor(m_rows, ids, pad, heard);

    const double duration = double(sound.size()) * 1000 / hear::kRate;
    const Tensor limit({1}, std::vector<std::int64_t>{std::min<std::int64_t>(5000, std::int64_t(duration / hear::kStepMs) + 1)});
    const auto w = std::size_t(m_rows.width());
    std::vector<int> ms;
    std::vector<float> state;                      // что нейросеть думает о каждой отметке
    {
        Reading reading(r.load(files.text), ids.size());
        std::size_t next = 0;
        for (std::size_t i = 0; i < ids.size();) {
            const std::size_t n = std::min<std::size_t>(kBlock, ids.size() - i);
            const bool any = next < marks.size() && marks[next] < i + n;
            const auto got = reading.read(part(rows, m_rows.width(), i, n), m_rows.width(), {{"limit", limit}}, any ? std::vector<std::string>{"classes", "hidden"} : std::vector<std::string>{});
            if (any) {
                if (got[0].value.type != Type::Int64 || got[0].value.count() != n) throw std::runtime_error("нейросеть ответила не теми числами");
                const auto h = floats(got[1].value);
                if (h.size() != n * w) throw std::runtime_error("нейросеть ответила не теми числами");
                for (; next < marks.size() && marks[next] < i + n; ++next) {
                    ms.push_back(int(got[0].value.as<std::int64_t>()[marks[next] - i]) * hear::kStepMs);
                    state.insert(state.end(), h.begin() + std::ptrdiff_t((marks[next] - i) * w), h.begin() + std::ptrdiff_t((marks[next] - i + 1) * w));
                }
            }
            i += n;
        }
    }
    ms = hear::inOrder(ms);
    // Уточнение: сама отметка, своё слово, соседние слова
    const std::size_t n = ms.size(), count = n / 2;
    std::vector<float> mean(count * w), around(n * 4 * w), known(n * 4, 1.f);
    std::vector<std::int64_t> endpoint(n);
    for (std::size_t i = 0; i < count; ++i) for (std::size_t k = 0; k < w; ++k) mean[i * w + k] = (state[i * 2 * w + k] + state[(i * 2 + 1) * w + k]) / 2;
    for (std::size_t i = 0; i < n; ++i) {
        float *to = around.data() + i * 4 * w;
        const std::size_t word = i / 2;
        std::copy_n(state.data() + i * w, w, to);
        std::copy_n(mean.data() + word * w, w, to + w);
        if (word) std::copy_n(mean.data() + (word - 1) * w, w, to + 2 * w); else known[i * 4 + 2] = 0;
        if (word + 1 < count) std::copy_n(mean.data() + (word + 1) * w, w, to + 3 * w); else known[i * 4 + 3] = 0;
        endpoint[i] = std::int64_t(i % 2);
    }
    const auto many = std::int64_t(n);
    const Tensor look({many, hear::kLookFrames, hear::kLookParts}, hear::lookAround(sound.data(), sound.size(), ms)), context({many, 4, m_rows.width()}, around), mask({many, 4}, known), side({many}, endpoint);
    const auto scores = floats(r.load(m_files.shift, true)->run({{"features", look}, {"context", context}, {"context_mask", mask}, {"endpoint", side}}, {{"scores"}})[0].value);
    if (scores.size() != n * hear::kShifts) throw std::runtime_error("нейросеть ответила не теми числами");
    std::vector<double> shift(n);
    for (std::size_t i = 0; i < n; ++i) shift[i] = hear::shiftOf(scores.data() + i * hear::kShifts);
    const auto exact = hear::settle(ms, shift, duration);

    std::vector<hear::Times> all(words.size());
    std::size_t next = 0;
    double at = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i] = next < which.size() && which[next] == i ? exact[next++] : hear::Times{at, at};
        at = all[i].to;
    }
    return all;
}

}  // namespace neuro
