#pragma once
// Распознанное по отрывкам: хранение в папке данных проекта и перевод на таймлайн. Общее для распознавания на компьютере и в интернете.
#include "dictation.h"
#include "files.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <sstream>

namespace neuro::shelf {
namespace fs = std::filesystem;
constexpr std::int64_t kUnit = core::kFlicks / sound::kHeardRate, kMs = core::kFlicks / 1000;
constexpr double kLeastWord = 60;                  // мс

struct Piece {                                     // отрывок; место — отсчёты 16 кГц от нуля файла
    std::int64_t from = 0, to = 0;
    std::string text;
    std::vector<hear::Times> times;
    std::vector<std::string> who;                  // метки говорящих от сервиса, по слову; пусто — не заказывались
    bool said = false, timed = false;
};
inline std::vector<std::string> split(const std::string &s) { std::istringstream in(s); return {std::istream_iterator<std::string>(in), {}}; }

// Распознанное одного файла
class Shelf {
public:
    Shelf(const Keep &keep, std::string file) : m_keep(keep), m_file(std::move(file)) {
        std::string s;
        core::Json all;
        if (const fs::path f = path(); f.empty() || core::readFile(f, s) != core::Error::None || !core::Json::parse(s, all)) return;
        for (const core::Json &j : all["pieces"].array()) {
            Piece p;
            p.from = j["from"].toInt();
            p.to = j["to"].toInt();
            p.text = j["text"].toString();
            p.said = true;
            for (const core::Json &t : j["times"].array()) if (t.array().size() == 2) p.times.push_back({t.array()[0].toDouble(), t.array()[1].toDouble()});
            for (const core::Json &t : j["who"].array()) p.who.push_back(t.toString());
            if (p.who.size() != p.times.size()) p.who.clear();
            p.timed = j["timed"].toBool() && p.times.size() == split(p.text).size();
            if (p.from >= 0 && p.to > p.from) m_all.push_back(std::move(p));
        }
    }
    void take(Piece &p) const { for (const Piece &x : m_all) if (x.from == p.from && x.to == p.to) { p = x; return; } }
    void put(const Piece &p) {
        std::erase_if(m_all, [&](const Piece &x) { return x.from == p.from && x.to == p.to; });
        m_all.push_back(p);
        const fs::path f = path();
        if (f.empty()) return;
        core::Json::Array list;
        for (const Piece &x : m_all) {
            core::Json::Array times;
            for (const hear::Times &t : x.times) times.push_back(core::Json::Array{t.from, t.to});
            core::Json::Object one{{"from", x.from}, {"to", x.to}, {"text", x.text}, {"timed", x.timed}, {"times", std::move(times)}};
            if (!x.who.empty()) one.push_back({"who", core::Json::Array(x.who.begin(), x.who.end())});
            list.push_back(std::move(one));
        }
        if (m_keep.ready) m_keep.ready();
        std::error_code ec;
        fs::create_directories(f.parent_path(), ec);
        core::writeFile(f, core::Json(core::Json::Object{{"pieces", std::move(list)}}).dump());        // не записалось — распознается снова
    }

private:
    fs::path path() const { const fs::path d = m_keep.folder ? m_keep.folder() : fs::path(); return d.empty() ? d : d / "speech" / (m_file + ".json"); }
    const Keep &m_keep;
    const std::string m_file;
    std::vector<Piece> m_all;
};

struct Work {                                      // клип и его отрывки
    const core::HeardClip *clip = nullptr;
    std::shared_ptr<Shelf> shelf;
    std::vector<Piece> pieces;
    std::int64_t from = 0, to = 0;                 // отсчёты файла
    bool read = false;
};
inline std::string fileKey(const core::Media &m, const std::string &model) { return core::quickHash((m.print.empty() ? m.path : m.print) + '\n' + std::to_string(m.size) + '\n' + model); }

// Слова законченных отрывков — на таймлайн
inline void place(Heard &r, const std::vector<Work> &all) {
    std::map<std::pair<const Piece *, std::string>, int> voices;           // метки разных заданий между собой не связаны
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Work &w = all[i];
        const core::HeardClip &c = *w.clip;
        bool whole = w.read;
        std::int64_t part = 0;
        for (const Piece &p : w.pieces) {
            if (!p.timed) { whole = false; continue; }
            part += c.outside(p.to * kUnit) - c.outside(p.from * kUnit);
            const auto words = split(p.text);
            for (std::size_t k = 0; k < words.size(); ++k) {
                const double a = p.times[k].from, b = std::max(p.times[k].to, a + kLeastWord);
                r.words[i].push_back({c.outside(p.from * kUnit + std::llround(a * double(kMs))), c.outside(p.from * kUnit + std::llround(b * double(kMs))), words[k]});
                if (k < p.who.size() && !p.who[k].empty()) r.words[i].back().who = voices.emplace(std::pair(&p, p.who[k]), int(voices.size())).first->second;
            }
        }
        r.done += whole ? c.to - c.from : std::min(part, c.to - c.from);
    }
}
}  // namespace neuro::shelf
