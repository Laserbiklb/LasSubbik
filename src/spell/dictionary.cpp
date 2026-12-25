#include "dictionary.h"
#include "files.h"
#include <hunspell.hxx>

namespace spell {
namespace fs = std::filesystem;
struct Dictionary::Impl {
    fs::path folder;
    struct One { bool asked = false; std::unique_ptr<Hunspell> h; } all[2];
    static std::string name(const fs::path &p) {
#ifdef _WIN32
        return "\\\\?\\" + core::toUtf8(fs::absolute(p).make_preferred());         // так Hunspell понимает имена в UTF-8
#else
        return p.string();
#endif
    }
    Hunspell *of(bool russian) {
        One &o = all[russian];
        if (!o.asked) {
            o.asked = true;
            const fs::path base = folder / (russian ? "ru_RU" : "en_US");
            fs::path aff = base, dic = base;
            aff += ".aff";
            dic += ".dic";
            std::error_code ec;
            if (fs::exists(aff, ec) && fs::exists(dic, ec)) o.h = std::make_unique<Hunspell>(name(aff).c_str(), name(dic).c_str());
        }
        return o.h.get();
    }
    static bool knows(Hunspell &h, const std::string &w) {
        if (h.spell(w)) return true;
        // «ё» в словаре есть не у всех слов, а с «е» верно всегда
        std::string e = w;
        for (std::size_t i; (i = e.find("ё")) != std::string::npos;) e.replace(i, 2, "е");
        return e != w && h.spell(e);
    }
};

Dictionary::Dictionary(fs::path folder) : m(std::make_unique<Impl>()) { m->folder = std::move(folder); }
Dictionary::~Dictionary() = default;
bool Dictionary::works() const { std::error_code ec; return fs::exists(m->folder / "ru_RU.dic", ec) && fs::exists(m->folder / "en_US.dic", ec); }

namespace {
std::string plain(std::string w) { for (std::size_t i; (i = w.find("’")) != std::string::npos;) w.replace(i, 3, "'"); return w; }
}  // namespace

bool Dictionary::knows(const std::string &word) {
    const std::string w = plain(word);
    Hunspell *h = m->of(core::russianText(w));
    if (!h || Impl::knows(*h, w)) return true;
    // Через дефис: верное, если верны все части
    if (w.find('-') == std::string::npos) return false;
    for (std::size_t i = 0; i <= w.size();) {
        const std::size_t j = std::min(w.find('-', i), w.size());
        const std::string part = w.substr(i, j - i);
        Hunspell *x = part.empty() ? nullptr : m->of(core::russianText(part));
        if (x && !Impl::knows(*x, part)) return false;
        i = j + 1;
    }
    return true;
}
std::vector<std::string> Dictionary::options(const std::string &word) {
    const std::string w = plain(word);
    Hunspell *h = m->of(core::russianText(w));
    return h ? h->suggest(w) : std::vector<std::string>();
}

}  // namespace spell
