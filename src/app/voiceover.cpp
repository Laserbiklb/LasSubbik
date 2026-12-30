#include "voiceover.h"
#include "app.h"
#include "log.h"
#include "player.h"
#include "report.h"
#include "settings.h"
#include "toasts.h"
#include "workspace.h"
#include <QJsonObject>

std::function<std::unique_ptr<sound::Input>()> VoiceOver::makeInput = [] { return sound::deviceInput(); };

namespace {
constexpr std::int64_t kSample = sound::kSample;
}

VoiceOver::VoiceOver(QWidget *window, Player &player, Workspace &workspace, Messages &messages, Settings &settings)
    : QObject(window), m_window(window), m_player(player), m_workspace(workspace), m_messages(messages), m_settings(settings) {
    m_draw.setTimerType(Qt::PreciseTimer);
    connect(&m_draw, &QTimer::timeout, this, [this] {
        if (m_state != State::Rolling || !m_recorder) { m_draw.stop(); return; }
        // Место громкости — по записанному, а не по часам окна: опоздали — повторяем последнюю
        const std::size_t want = std::size_t(double(m_recorder->frames()) / 48000 / kPeak);
        if (want <= m_peaks->size()) return;
        auto next = std::make_shared<std::vector<float>>(*m_peaks);        // прежний ещё может рисоваться
        next->resize(want, m_recorder->peak());
        m_peaks = std::move(next);
        emit heard();
    });
    m_tick.setInterval(100);
    connect(&m_tick, &QTimer::timeout, this, &VoiceOver::changed);
    m_look.setInterval(500);
    connect(&m_look, &QTimer::timeout, this, [this] { if (canStart() != std::exchange(m_could, canStart())) emit changed(); });
    m_look.start();
    connect(&m_player, &Player::recordRefused, this, [this] { refuse(); });
    connect(&m_player, &Player::recordStop, this, [this] { stop(); });
}
VoiceOver::~VoiceOver() { ++m_turn; if (m_recorder) m_recorder->finish(); }

bool VoiceOver::canStart() const { return !(blocked && blocked()) && m_player.transport().output().alive(); }
double VoiceOver::seconds() const { return m_state == State::Rolling ? std::max(0., double(m_player.place() - m_player.recordFrom()) / double(core::kFlicks)) : 0; }
void VoiceOver::set(State s) { m_state = s; if (s == State::Rolling) m_tick.start(); else m_tick.stop(); emit changed(); }
void VoiceOver::tell(const char *title, const QString &detail) { m_messages.show(core::MessageKind::Error, detail.isEmpty() ? tx(title) : tx(title).arg(detail)); }

bool VoiceOver::refuse() {
    if (!active()) return false;
    m_messages.show(core::MessageKind::Info, tx("record.busy"));
    return true;
}

void VoiceOver::later(std::function<void()> f) { if (active()) m_later.push_back(std::move(f)); else f(); }

void VoiceOver::toggle() {
    if (m_state == State::Idle) return begin();
    stop();
}

void VoiceOver::begin() {
    if (!canStart() || !m_workspace.hasProject()) return;
    // Проект как раз пишется: его папка может переезжать
    if (m_workspace.session().saving()) { m_workspace.whenIdle([this] { if (m_state == State::Idle) begin(); }); return; }
    const core::fs::path data = m_workspace.session().dataFolder(), folder = core::recordingsFolder(data);
    std::error_code ec;
    core::fs::create_directories(folder, ec);
    if (!m_workspace.session().file().empty()) core::markDataFolder(data, m_workspace.session().id());
    const std::int64_t at = m_player.playing() ? m_player.place() : m_player.cursor();
    m_place = core::recordPlace(m_workspace.project(), at, current ? current() : core::Id{}, m_last, tx("record.track").toStdString());
    sound::Recorder::Plan plan;
    plan.file = folder / core::fromUtf8(core::recordingName(core::nowMs(), folder));
    plan.device = m_settings.value(QStringLiteral("audioIn")).toObject()[QStringLiteral("id")].toString().toStdWString();
    plan.limit = m_place.limit == INT64_MAX ? INT64_MAX : m_place.limit / kSample;
    plan.note = core::Json(core::Json::Object());
    plan.note.set("track", m_place.track.text());
    plan.note.set("name", m_place.name);
    // Программа упадёт — запись вернётся вместе с проектом
    m_workspace.session().guard();
    m_recorder = std::make_shared<sound::Recorder>(m_player.transport(), makeInput());
    const int turn = ++m_turn;
    m_recorder->onReady = [this, turn](sound::Input::Trouble t, const std::string &why) { QMetaObject::invokeMethod(this, [this, turn, t, why] { if (turn == m_turn) opened(t, why); }, Qt::QueuedConnection); };
    m_recorder->onEnd = [this, turn](sound::Recorder::End e) { QMetaObject::invokeMethod(this, [this, turn, e] { if (turn == m_turn) ended(e); }, Qt::QueuedConnection); };
    set(State::Opening);
    m_recorder->open(std::move(plan));
}

void VoiceOver::opened(sound::Input::Trouble t, const std::string &why) {
    if (m_state != State::Opening) return;         // уже передумали
    using T = sound::Input::Trouble;
    if (t == T::None) {
        m_player.record();
        m_recorder->roll(core::scaled(m_player.recordFrom(), 1, kSample));
        m_peaks = std::make_shared<std::vector<float>>();
        m_recorder->peak();                    // что было до начала — не нужно
        m_draw.start(20);
        set(State::Rolling);
        if (onStart) onStart();
        return;
    }
    core::warn("record.open", {{"trouble", int(t)}});
    stop();
    if (t == T::Denied) {
        m_question = new Question(m_window, tx("record.denied"), tx("record.denied.text"), {{tx("cancel"), {}}, {tx("record.settings"), [this](bool) { if (openUrl) openUrl(QStringLiteral("ms-settings:privacy-microphone")); }}});
        m_question->ask();
    } else if (t == T::NotFound) tell("record.none");
    else if (why == "disk") tell("record.nospace");
    else tell("record.broken", why == "file" ? tx("record.file") : QString::fromStdString(why));
}

void VoiceOver::ended(sound::Recorder::End e) {
    using E = sound::Recorder::End;
    if (m_state != State::Rolling) return;
    static const char *const words[] = {nullptr, "record.reached", "record.lost", "record.failed", "record.disk", "record.nooutput"};
    if (e != E::Asked && e != E::Reached) core::warn("record.end", {{"why", int(e)}});
    if (e == E::Reached) m_messages.show(core::MessageKind::Info, tx(words[int(e)]));
    else if (words[int(e)]) tell(words[int(e)]);
    stop();
}

void VoiceOver::stop(std::function<void()> then) {
    if (m_state == State::Idle) { if (then) then(); return; }
    if (then) m_then.push_back(std::move(then));
    if (m_state == State::Closing) return;
    const bool rolling = m_state == State::Rolling;
    set(State::Closing);
    if (rolling) m_player.recordEnd();
    // Длинная запись дописывается и выравнивается в стороне
    auto got = std::make_shared<std::optional<sound::Recording>>();
    auto recorder = std::exchange(m_recorder, nullptr);
    report::background(this, [recorder, got] { *got = recorder->finish(); }, [this, got, recorder, place = m_place] { ++m_turn; finished(std::move(*got), place); });
}

void VoiceOver::finished(std::optional<sound::Recording> r, const core::RecordPlace &place) {
    set(State::Idle);
    if (r) {
        put(*r, place);
        std::error_code ec;
        m_workspace.session().drain(1500);         // шаг уже в журнале — записка больше не нужна
        core::fs::remove(sound::Recorder::notePath(r->file), ec);
    }
    for (auto &f : std::exchange(m_later, {})) f();
    for (auto &f : std::exchange(m_then, {})) f();
}

bool VoiceOver::put(const sound::Recording &r, const core::RecordPlace &place) {
    core::Media m;
    std::error_code ec;
    m.path = core::dataName("audio/recordings/" + core::toUtf8(r.file.filename()));
    m.size = std::int64_t(core::fs::file_size(r.file, ec));
    m.print = core::quickPrint(r.file);
    m.duration = core::scaled(r.frames, core::kFlicks, r.rate);
    const std::int64_t start = std::max<std::int64_t>(0, r.at) * kSample;
    // Последние миллисекунды уже за началом следующего клипа — не дальше него
    const std::int64_t length = place.limit == INT64_MAX ? m.duration : std::min(m.duration, place.limit - start);
    if (length <= 0) return false;
    const core::Voiced v = core::withRecording(m_workspace.project(), place, m, start, length);
    m_last = v.track;
    core::note("record.done", {{"ms", std::int64_t(m.duration / (core::kFlicks / 1000))}, {"clock", int(r.drift)}});
    if (!m_workspace.edit(v.project, tx("step.record"))) return false;
    if (onPut) onPut(v.clip, v.track);
    return true;
}

void VoiceOver::rescue() {
    const core::fs::path data = m_workspace.session().dataFolder(), folder = core::recordingsFolder(data);
    struct Found { sound::Recording r; core::RecordPlace place; };
    auto found = std::make_shared<std::vector<Found>>();
    report::background(this, [found, folder] {
        std::error_code ec;
        std::vector<core::fs::path> files;
        for (core::fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == L".wav") files.push_back(it->path());
        for (const auto &f : files) {
            if (!core::fs::exists(sound::Recorder::notePath(f), ec)) continue;
            core::Json note;
            if (auto r = sound::Recorder::rescue(f, note)) found->push_back({*r, {core::Id::parse(note["track"].toString()), note["name"].toString()}});
        }
    }, [this, found, id = m_workspace.session().opened()] {
        if (found->empty() || m_workspace.session().opened() != id || m_workspace.session().readOnly()) return;
        later([this, found] {
            const auto known = core::recordingsIn(m_workspace.session().doc.state());
            for (const Found &x : *found) {
                // Клип успел встать, а записка осталась
                if (!known.contains(core::dataName("audio/recordings/" + core::toUtf8(x.r.file.filename())))) put(x.r, x.place);
                std::error_code ec;
                m_workspace.session().drain(1500);
                core::fs::remove(sound::Recorder::notePath(x.r.file), ec);
            }
        });
    });
}

void VoiceOver::forget(const core::fs::path &data) {
    std::error_code ec;
    std::vector<core::fs::path> notes;
    for (core::fs::directory_iterator it(core::recordingsFolder(data), ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == L".json") notes.push_back(it->path());
    for (const auto &n : notes) { core::fs::remove(core::fs::path(n).replace_extension(), ec); core::fs::remove(n, ec); }
}
