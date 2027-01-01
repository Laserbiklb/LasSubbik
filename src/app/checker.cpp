#include "checker.h"
#include "dictionary.h"
#include "report.h"
#include "settingspages.h"
#include "theme.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <condition_variable>
#include <map>
#include <algorithm>
#include <utility>
#include <mutex>
#include <windows.h>
#include <winhttp.h>

int utf16(const std::string &s, std::size_t byte) { return int(QString::fromUtf8(s.data(), qsizetype(std::min(byte, s.size()))).size()); }

namespace {
// Ждёт, но «Остановить» будит сразу
void rest(int ms, std::stop_token stop) {
    std::mutex m;
    std::condition_variable_any c;
    std::unique_lock l(m);
    c.wait_for(l, stop, std::chrono::milliseconds(ms), [] { return false; });
}

class LanguageTool : public SpellNet {
public:
    LanguageTool() : m_session(WinHttpOpen(L"SubtitleEditor/2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)) { if (m_session) WinHttpSetTimeouts(m_session, 10000, 10000, 30000, 30000); }
    ~LanguageTool() override { if (m_session) WinHttpCloseHandle(m_session); }
    Reply post(const std::string &form, std::stop_token stop) override {
        Reply a;
        const HINTERNET c = m_session ? WinHttpConnect(m_session, L"api.languagetool.org", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
        HINTERNET r = c ? WinHttpOpenRequest(c, L"POST", L"/v2/check", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
        if (r) {
            std::mutex m;
            const auto close = [&] { std::lock_guard l(m); if (r) WinHttpCloseHandle(std::exchange(r, nullptr)); };
            const HINTERNET q = r;
            {
                const std::stop_callback on(stop, close);
                const wchar_t *head = L"Content-Type: application/x-www-form-urlencoded\r\nAccept: application/json";
                if (WinHttpSendRequest(q, head, DWORD(-1), const_cast<char *>(form.data()), DWORD(form.size()), DWORD(form.size()), 0) && WinHttpReceiveResponse(q, nullptr)) {
                    DWORD code = 0, n = sizeof code;
                    WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr);
                    std::vector<char> buf(1 << 16);
                    bool whole = false;
                    while (a.body.size() < (32u << 20)) {
                        DWORD k = 0;
                        if (!WinHttpReadData(q, buf.data(), DWORD(buf.size()), &k)) break;
                        if (!k) { whole = true; break; }
                        a.body.append(buf.data(), k);
                    }
                    if (whole) a.code = int(code);
                }
            }
            close();
        }
        if (c) WinHttpCloseHandle(c);
        return a;
    }

private:
    HINTERNET m_session;
};
}  // namespace

std::shared_ptr<SpellNet> languageTool() { return std::make_shared<LanguageTool>(); }

// Словарь один на всех, поэтому под замком; слова помнятся, варианты считаются один раз
struct TextCheck::Tools : core::Speller {
    explicit Tools(const QString &folder) : dictionary(core::fromUtf8(folder.toStdString())) {}
    bool knows(const std::string &w) override {
        if (const auto i = good.find(w); i != good.end()) return i->second;
        if (good.size() > 100000) good.clear();
        return good[w] = dictionary.knows(w);
    }
    std::vector<std::string> options(const std::string &w) override {
        if (const auto i = advice.find(w); i != advice.end()) return i->second;
        if (advice.size() > 20000) advice.clear();
        return advice[w] = dictionary.options(w);
    }
    std::vector<core::Slip> words(const std::string &text) { std::lock_guard l(lock); return core::checkWords(text, *this); }

    TextChecked check(std::vector<std::string> texts, std::stop_token stop, const Doing &doing) {
        TextChecked r;
        r.found.resize(texts.size());
        r.online.assign(texts.size(), 0);
        std::shared_ptr<SpellNet> to;
        { std::lock_guard l(lock); to = net; }
        if (to) {
            const auto all = core::spellBatches(texts);
            std::vector<char> asked(texts.size(), 0);
            for (const auto &b : all) for (const std::size_t i : b.lines) asked[i] = 1;
            for (std::size_t k = 0; k < all.size() && !stop.stop_requested(); ++k) {
                if (k) rest(to->pauseMs, stop);
                if (doing) doing(int(k) + 1, int(all.size()));
                SpellNet::Reply a;
                for (int tries = 0; tries < 3 && !stop.stop_requested(); ++tries) {
                    if (tries) rest(to->busyMs, stop);
                    if (!stop.stop_requested()) a = to->post(core::spellForm(all[k]), stop);
                    if (a.code != 429) break;
                }
                if (a.code != 200 || !core::readAnswer(all[k], a.body, texts, r.found)) break;
                for (const std::size_t i : all[k].lines) r.online[i] = 1;
            }
            for (std::size_t i = 0; i < texts.size(); ++i) if (!asked[i]) r.online[i] = 1;      // без букв проверять нечего
        }
        // Чего не проверил LanguageTool, проверяет словарь
        for (std::size_t i = 0, told = 0; i < texts.size() && !stop.stop_requested(); ++i) {
            if (r.online[i]) continue;
            if (doing && !told++) doing(0, 0);
            r.found[i] = words(texts[i]);
        }
        r.stopped = stop.stop_requested();
        r.texts = std::move(texts);
        return r;
    }

    std::mutex lock;
    std::shared_ptr<SpellNet> net;
    spell::Dictionary dictionary;
    std::map<std::string, bool> good;
    std::map<std::string, std::vector<std::string>> advice;
};

TextCheck::TextCheck(Settings &settings, const QString &dictionaries, QObject *parent) : QObject(parent), m_settings(settings), m_tools(std::make_shared<Tools>(dictionaries)) {
    m_quiet.setSingleShot(true);
    m_quiet.setInterval(kQuiet);
    m_again.setSingleShot(true);
    connect(&m_quiet, &QTimer::timeout, this, [this] { live(); });
    connect(&m_again, &QTimer::timeout, this, [this] { live(); });
    connect(&settings, &Settings::changed, this, [this](const QString &key) { if (key.isEmpty() || key == u"dictionary") { own(); recount(); emit changed(); } });
    own();
}
TextCheck::~TextCheck() { m_stop.request_stop(); }

double TextCheck::now() const { static const auto began = std::chrono::steady_clock::now(); return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); }
void TextCheck::goOnline(std::shared_ptr<SpellNet> net) { { std::lock_guard l(m_tools->lock); m_tools->net = std::move(net); } m_quiet.start(); }

void TextCheck::own() {
    std::set<std::string> s;
    for (const QString &w : WordsPage::words(m_settings)) s.insert(core::lowered(w.toStdString()));
    m_book.setOwn(std::move(s));
}

void TextCheck::setLines(std::vector<Line> lines) {
    // Двигали, красили или меняли персонажа: тексты те же, считать нечего
    if (std::equal(lines.begin(), lines.end(), m_lines.begin(), m_lines.end(), [](const Line &a, const Line &b) { return a.id == b.id && a.text == b.text; })) return void(emit changed());
    // Реплики те же, у нескольких другой текст — счёт меняется только на них
    const auto many = [this](const Line &l) { return int(slips(l.id, l.text).size()); };
    if (lines.size() == m_lines.size() && std::equal(lines.begin(), lines.end(), m_lines.begin(), [](const Line &a, const Line &b) { return a.id == b.id; })) {
        for (std::size_t i = 0; i < lines.size(); ++i) if (lines[i].text != m_lines[i].text) m_count += many(lines[i]) - many(m_lines[i]);
        m_lines = std::move(lines);
    } else {
        m_lines = std::move(lines);
        recount();
    }
    m_stale = true;                                        // какие тексты ещё не проверены, посмотрим, когда перестанут править
    m_quiet.start();
    emit changed();
}

std::vector<core::Slip> TextCheck::slips(const core::Id &id, const std::string &text) const {
    auto r = m_book.slips(text);
    if (!m_skipped.empty()) std::erase_if(r, [&](const core::Slip &s) { return m_skipped.contains({id, text.substr(s.from, s.to - s.from), int(s.kind)}); });
    return r;
}
void TextCheck::recount() { m_count = 0; for (const Line &l : m_lines) m_count += int(slips(l.id, l.text).size()); }

std::vector<std::string> TextCheck::unchecked(bool all) const {
    std::set<std::string> r;
    for (const Line &l : m_lines) if (!l.text.empty() && (all || !m_book.online(l.text))) r.insert(l.text);
    return {r.begin(), r.end()};
}
bool TextCheck::allOnline() const { return unchecked(false).empty(); }

void TextCheck::renew() {
    if (!std::exchange(m_stale, false)) return;
    std::vector<std::string> all;
    all.reserve(m_lines.size());
    for (const Line &l : m_lines) all.push_back(l.text);
    m_book.want(std::move(all));
}
void TextCheck::live() {
    if (m_busy) return;                                    // закончит — посмотрит снова
    renew();
    const auto todo = m_book.todo(now());
    if (todo.empty()) return;
    m_busy = true;
    auto out = std::make_shared<TextChecked>();
    report::background(this, [out, todo, run = job(), stop = m_stop.get_token()] { *out = run(todo, stop, {}); }, [this, out] {
        m_busy = false;
        take(std::move(*out));
        if (!m_quiet.isActive() && !m_book.todo(now()).empty()) m_quiet.start();
    });
}

std::function<TextChecked(std::vector<std::string>, std::stop_token, TextCheck::Doing)> TextCheck::job() const {
    return [t = m_tools](std::vector<std::string> texts, std::stop_token stop, Doing doing) { return t->check(std::move(texts), stop, doing); };
}

void TextCheck::take(TextChecked r) {
    if (r.stopped) return;
    renew();
    for (const bool online : {true, false}) {
        std::vector<std::string> t;
        std::vector<std::vector<core::Slip>> f;
        for (std::size_t i = 0; i < r.texts.size(); ++i) if (bool(r.online[i]) == online) { t.push_back(std::move(r.texts[i])); f.push_back(std::move(r.found[i])); }
        if (!t.empty()) m_book.put(t, std::move(f), online, now());
    }
    if (const double at = m_book.retryAt(); at > 0) m_again.start(int(std::max(1., at - now() + 1) * 1000));
    recount();
    emit changed();
}

void TextCheck::ask(QObject *owner, const std::string &text, std::function<void(std::vector<core::Slip>)> done) {
    if (m_book.known(text)) return done(m_book.slips(text));
    auto out = std::make_shared<std::vector<core::Slip>>();
    report::background(owner, [out, text, t = m_tools] { *out = t->words(text); }, [this, me = QPointer<TextCheck>(this), out, text, done = std::move(done)] { if (me) done(m_book.without(text, std::move(*out))); });
}

bool TextCheck::remember(const QString &word) {
    QStringList all = WordsPage::words(m_settings);
    const QStringList fresh = WordsPage::clean({word});
    if (fresh.isEmpty() || all.contains(fresh[0])) return true;
    if (all.size() >= WordsPage::kMax) return false;
    m_settings.set(QStringLiteral("dictionary"), QJsonArray::fromStringList(WordsPage::clean(all << fresh)));
    return true;
}
void TextCheck::skip(const core::Id &id, const std::string &piece, core::Flaw kind) { m_skipped.insert({id, piece, int(kind)}); recount(); emit changed(); }
void TextCheck::clearSkipped() { if (m_skipped.empty()) return; m_skipped.clear(); recount(); emit changed(); }

QString TextCheck::kindName(const core::Slip &s) {
    static constexpr const char *names[] = {"spell.word", "spell.comma", "spell.punct", "spell.grammar", "spell.style", "spell.repeat", "spell.spaces", "spell.same", "spell.other"};
    return s.kind == core::Flaw::Other && !s.category.empty() ? QString::fromStdString(s.category) : tx(names[int(s.kind)]);
}
QString TextCheck::why(const core::Slip &s) { return s.message.empty() ? tx("spell.maybe") : QString::fromStdString(s.message).simplified(); }
