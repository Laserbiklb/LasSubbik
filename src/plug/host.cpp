#include "host.h"
#include "base64.h"
#include "files.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "public.sdk/source/common/memorystream.h"
#include <algorithm>
#include <cmath>
#include <dwmapi.h>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace plug {
namespace {
class App final : public HostApplication {
public:
    tresult PLUGIN_API getName(String128 name) override { wcscpy_s(reinterpret_cast<wchar_t *>(name), 128, L"LasSubbik 2"); return kResultOk; }
};
std::string bytes(MemoryStream &s) { return s.getSize() > 0 ? std::string(s.getData(), std::size_t(s.getSize())) : std::string(); }
std::shared_ptr<VST3::Hosting::Module> open(const std::string &path) {
    static App app;
    PluginContextFactory::instance().setPluginContext(&app);
    std::string why;
    auto m = VST3::Hosting::Module::create(path, why);
    if (m) m->getFactory().setHostContext(&app);
    return m;
}
bool isEffect(const VST3::Hosting::ClassInfo &c) {
    if (c.category() != kVstAudioEffectClass) return false;
    const auto &k = c.subCategories();
    const auto has = [&](const char *n) { return std::find(k.begin(), k.end(), n) != k.end(); };
    return has("Fx") || !has("Instrument");            // играть на синтезаторе в программе нечем
}
}  // namespace

core::Json listEffects(const std::string &path) {
    core::Json r{core::Json::Object()};
    const auto m = open(path);
    if (!m) { r.set("why", "module"); return r; }
    core::Json::Array all;
    const std::string vendor = m->getFactory().info().vendor();
    for (const auto &c : m->getFactory().classInfos()) {
        if (!isEffect(c)) continue;
        core::Json x{core::Json::Object()};
        x.set("cid", c.ID().toString());
        x.set("name", c.name());
        x.set("vendor", c.vendor().empty() ? vendor : c.vendor());
        x.set("version", c.version());
        x.set("kind", c.subCategoriesString());
        all.push_back(std::move(x));
    }
    r.set("effects", core::Json(std::move(all)));
    return r;
}

Host::~Host() {
    closeWindow(false);
    if (m_controller) m_controller->setComponentHandler(nullptr);
    activate(false);
    m_data.unprepare();
    m_processor = nullptr;
    m_component = nullptr;
    m_controller = nullptr;
    m_provider.reset();
    m_module.reset();
}

tresult PLUGIN_API Host::queryInterface(const TUID iid, void **obj) {
    if (FUnknownPrivate::iidEqual(iid, IComponentHandler::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid)) *obj = static_cast<IComponentHandler *>(this);
    else if (FUnknownPrivate::iidEqual(iid, IComponentHandler2::iid)) *obj = static_cast<IComponentHandler2 *>(this);
    else if (FUnknownPrivate::iidEqual(iid, IPlugFrame::iid)) *obj = static_cast<IPlugFrame *>(this);
    else { *obj = nullptr; return kNoInterface; }
    return kResultOk;
}

std::string Host::load(const std::string &path, const std::string &cid, bool offline, const std::string &state, const std::string &view) {
    m_offline = offline;
    m_module = open(path);
    if (!m_module) return "module";
    const auto all = m_module->getFactory().classInfos();
    const auto c = std::find_if(all.begin(), all.end(), [&](const auto &x) { return x.category() == kVstAudioEffectClass && x.ID().toString() == cid; });
    if (c == all.end()) return "class";
    m_provider = std::make_unique<PlugProvider>(m_module->getFactory(), *c, true);
    if (!m_provider->initialize()) return "start";
    m_component = owned(m_provider->getComponent());
    m_controller = owned(m_provider->getController());
    if (!m_component) return "start";
    m_processor = FUnknownPtr<IAudioProcessor>(m_component);
    if (!m_processor || m_component->getBusCount(kAudio, kInput) < 1 || m_component->getBusCount(kAudio, kOutput) < 1) return "audio";
    if (m_controller) m_controller->setComponentHandler(static_cast<IComponentHandler *>(this));
    buses();
    ProcessSetup setup{offline ? kOffline : kRealtime, kSample32, kMax, double(kRate)};
    if (m_processor->setupProcessing(setup) == kResultFalse) return "audio";
    m_data.processMode = setup.processMode;
    if (!state.empty() || !view.empty()) setState(state, view);
    else if (m_controller) {                           // окно должно знать начальные числа обработки
        MemoryStream s;
        if (m_component->getState(&s) == kResultOk) { s.seek(0, IBStream::kIBSeekSet, nullptr); m_controller->setComponentState(&s); }
    }
    activate(true);
    if (m_controller && !offline)
        if (IPlugView *v = m_controller->createView(ViewType::kEditor)) { m_hasWindow = v->isPlatformTypeSupported(kPlatformTypeHWND) == kResultTrue; v->release(); }
    m_last = take();
    m_deaf = GetTickCount64() + 300;
    m_dirty = 0;
    return {};
}

// Звук у нас стерео. Плагин умеет только моно или ещё как-то — подстраиваемся под него
void Host::buses() {
    const auto arrangements = [&](SpeakerArrangement first) {
        std::vector<SpeakerArrangement> a[2];
        for (const int d : {kInput, kOutput})
            for (int i = 0; i < m_component->getBusCount(kAudio, d); ++i) {
                SpeakerArrangement x = SpeakerArr::kStereo;
                if (i) m_processor->getBusArrangement(d, i, x);
                a[d].push_back(i ? x : first);
            }
        return m_processor->setBusArrangements(a[kInput].data(), int32(a[kInput].size()), a[kOutput].data(), int32(a[kOutput].size())) == kResultTrue;
    };
    if (!arrangements(SpeakerArr::kStereo)) {
        SpeakerArrangement x = 0;
        m_processor->getBusArrangement(kOutput, 0, x);
        if (SpeakerArr::getChannelCount(x) != 2) arrangements(SpeakerArr::kMono);
    }
    for (const int d : {kInput, kOutput}) for (int i = 0; i < m_component->getBusCount(kAudio, d); ++i) m_component->activateBus(kAudio, d, i, i == 0);
}

void Host::activate(bool on) {
    std::lock_guard g(m_running);
    if (on == m_active || !m_component) return;
    if (on) {
        m_component->setActive(true);
        m_data.prepare(*m_component, kMax, kSample32);
        m_processor->setProcessing(true);
        m_delay = int(std::min<uint32>(m_processor->getLatencySamples(), kRate * 10));
    } else {
        m_processor->setProcessing(false);
        m_component->setActive(false);
    }
    m_active = on;
}
void Host::reset() { activate(false); activate(true); }

void Host::onRestart(int flags) {
    if (!m_component) return;
    if (flags & (kLatencyChanged | kIoChanged | kReloadComponent)) {
        const int was = m_delay;
        activate(false);
        if (flags & (kIoChanged | kReloadComponent)) buses();
        activate(true);
        if (m_delay != was) { core::Json j{core::Json::Object()}; j.set("delay", m_delay); tell(Say::Delay, std::move(j)); }
    }
    if (flags & (kParamValuesChanged | kReloadComponent)) touched(false);
}

// ---------------------------------------------------------------- настройки

std::pair<std::string, std::string> Host::take() {
    MemoryStream a, b;
    m_component->getState(&a);
    if (m_controller) m_controller->getState(&b);
    return {bytes(a), bytes(b)};
}
void Host::setState(const std::string &state, const std::string &view, std::int64_t number) {
    m_number = number;
    const auto stream = [](const std::string &s) { return owned(new MemoryStream(const_cast<char *>(s.data()), TSize(s.size()))); };
    if (!state.empty()) {
        m_component->setState(stream(state));
        if (m_controller) m_controller->setComponentState(stream(state));
    }
    if (m_controller && !view.empty()) m_controller->setState(stream(view));
    m_last = {state, view};
    // Многие плагины в ответ сами объявляют «настройки изменились»: это не человек
    m_deaf = GetTickCount64() + 300;
    m_dirty = 0;
}
void Host::touched(bool byHand) {
    const std::uint64_t now = GetTickCount64();
    if (!byHand && !m_holding && now < m_deaf) return;
    if (!m_dirty) m_firstDirty = now;
    m_dirty = now;
}
tresult PLUGIN_API Host::beginEdit(ParamID) { ++m_holding; return kResultOk; }
tresult PLUGIN_API Host::endEdit(ParamID) { m_holding = std::max(0, m_holding - 1); touched(true); return kResultOk; }
tresult PLUGIN_API Host::performEdit(ParamID id, ParamValue v) {
    { std::lock_guard g(m_paramLock); m_edits[id] = v; }
    touched(false);
    return kResultOk;
}
tresult PLUGIN_API Host::setDirty(TBool state) { if (state) touched(false); return kResultOk; }
tresult PLUGIN_API Host::restartComponent(int32 flags) { PostMessageW(m_messages, kRestart, WPARAM(flags), 0); return kResultOk; }

void Host::onTimer() {
    if (!m_component) return;
    if (m_window && m_controller) {                    // стрелки и огоньки в окне плагина
        std::map<ParamID, double> shown;
        { std::lock_guard g(m_paramLock); shown.swap(m_shown); }
        for (const auto &[id, v] : shown) m_controller->setParamNormalized(id, v);
    }
    const std::uint64_t now = GetTickCount64();
    if (!m_dirty || (now - m_dirty < 200 && now - m_firstDirty < 1000)) return;
    { std::lock_guard g(m_paramLock); if (!m_edits.empty()) return; }      // обработка ещё не знает
    m_dirty = 0;
    auto x = take();
    if (x == m_last) return;
    m_last = x;
    core::Json j{core::Json::Object()};
    j.set("number", m_number);
    j.set("state", core::toText64(x.first));
    j.set("view", core::toText64(x.second));
    tell(Say::Changed, std::move(j));
}

// ---------------------------------------------------------------- звук

void Host::run(int count, std::int64_t place) {
    m_in.clearQueue();
    m_out.clearQueue();
    m_events.clear();
    m_eventsOut.clear();
    {
        std::lock_guard g(m_paramLock);
        for (const auto &[id, v] : m_edits) { int32 i = 0; if (auto *q = m_in.addParameterData(id, i)) q->addPoint(0, v, i); }
        m_edits.clear();
    }
    m_context = {};
    m_context.state = ProcessContext::kPlaying | ProcessContext::kContTimeValid | ProcessContext::kTempoValid | ProcessContext::kTimeSigValid | ProcessContext::kProjectTimeMusicValid;
    m_context.sampleRate = kRate;
    m_context.projectTimeSamples = m_context.continousTimeSamples = place;
    m_context.tempo = 120;
    m_context.timeSigNumerator = m_context.timeSigDenominator = 4;
    m_context.projectTimeMusic = double(place) / kRate * 2;
    m_data.processContext = &m_context;
    m_data.inputParameterChanges = &m_in;
    m_data.outputParameterChanges = &m_out;
    m_data.inputEvents = &m_events;
    m_data.outputEvents = &m_eventsOut;
    m_data.numSamples = count;
    for (int i = 0; i < m_data.numOutputs; ++i) m_data.outputs[i].silenceFlags = 0;
    m_processor->process(m_data);
    std::lock_guard g(m_paramLock);
    for (int i = 0; i < m_out.getParameterCount(); ++i) {
        IParamValueQueue *q = m_out.getParameterData(i);
        int32 at = 0;
        ParamValue v = 0;
        if (q && q->getPointCount() > 0 && q->getPoint(q->getPointCount() - 1, at, v) == kResultOk) m_shown[q->getParameterId()] = v;
    }
}

void Host::process(const float *in, float *out, int count, std::int64_t place) {
    std::lock_guard g(m_running);
    std::fill_n(out, count * 2, 0.f);
    if (!m_active || m_data.numInputs < 1 || m_data.numOutputs < 1) return;
    for (int b = 0; b < m_data.numInputs; ++b) {
        AudioBusBuffers &x = m_data.inputs[b];
        x.silenceFlags = 0;
        for (int c = 0; c < x.numChannels; ++c) if (float *to = x.channelBuffers32[c]) {
            if (b || (c > 1)) std::fill_n(to, count, 0.f);
            else if (x.numChannels == 1) for (int i = 0; i < count; ++i) to[i] = (in[i * 2] + in[i * 2 + 1]) / 2;
            else for (int i = 0; i < count; ++i) to[i] = in[i * 2 + c];
        }
    }
    for (int b = 0; b < m_data.numOutputs; ++b)
        for (int c = 0; c < m_data.outputs[b].numChannels; ++c) if (float *to = m_data.outputs[b].channelBuffers32[c]) std::fill_n(to, count, 0.f);
    run(count, place);
    const AudioBusBuffers &y = m_data.outputs[0];
    if (y.numChannels < 1) return;
    for (int c = 0; c < 2; ++c) {
        const float *from = y.channelBuffers32[std::min(c, y.numChannels - 1)];
        // Испорченное число погубило бы весь звук после плагина
        if (from) for (int i = 0; i < count; ++i) out[i * 2 + c] = std::isfinite(from[i]) ? from[i] : 0.f;
    }
}

void Host::idle() {
    { std::lock_guard g(m_paramLock); if (m_edits.empty()) return; }
    std::lock_guard g(m_running);
    if (m_active) run(0, 0);
}

// ---------------------------------------------------------------- окно

namespace {
Host *g_host = nullptr;
constexpr wchar_t kClass[] = L"LasSubbik2Plugin";
}

RECT Host::outer(int w, int h) const {
    RECT r{0, 0, w, h};
    AdjustWindowRectExForDpi(&r, DWORD(GetWindowLongW(m_window, GWL_STYLE)), FALSE, DWORD(GetWindowLongW(m_window, GWL_EXSTYLE)), GetDpiForWindow(m_window));
    return r;
}

// Окно плагина — над программой, но не над чужими программами
void Host::lift() {
    if (!m_window) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    static const DWORD parent = [] { wchar_t s[16]; return GetEnvironmentVariableW(L"LASSUBBIK_PARENT", s, 16) ? DWORD(_wtoi(s)) : 0; }();
    const bool ours = pid == parent || pid == GetCurrentProcessId();
    const bool top = GetWindowLongW(m_window, GWL_EXSTYLE) & WS_EX_TOPMOST;
    if (ours != top) SetWindowPos(m_window, ours ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void Host::show(const std::wstring &title, const core::Json &place) {
    if (place["move"].toBool()) {                      // наша полоска над окном уехала — окно за ней
        if (m_window) SetWindowPos(m_window, nullptr, int(place["x"].toInt()), int(place["y"].toInt()), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    if (m_window) { SetWindowTextW(m_window, title.c_str()); ShowWindow(m_window, SW_RESTORE); SetForegroundWindow(m_window); return; }
    if (!m_controller || !m_hasWindow) return;
    IPlugView *made = m_controller->createView(ViewType::kEditor);
    if (!made) return;
    m_view = owned(made);
    if (!g_host) {
        WNDCLASSEXW c{sizeof c};
        c.lpfnWndProc = windowProc;
        c.hInstance = GetModuleHandleW(nullptr);
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1));
        c.hbrBackground = CreateSolidBrush(RGB(30, 30, 30));
        c.lpszClassName = kClass;
        RegisterClassExW(&c);
    }
    g_host = this;
    m_view->setFrame(this);
    const bool elastic = m_view->canResize() == kResultTrue;
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | (elastic ? WS_THICKFRAME : 0);
    // Сначала там, где окно будет: от монитора зависит масштаб
    const bool known = !place["x"].isNull();
    int x = int(place["x"].toInt()), y = int(place["y"].toInt());
    if (known && !MonitorFromPoint({x + 40, y + 10}, MONITOR_DEFAULTTONULL)) x = y = 100;
    m_window = CreateWindowExW(0, kClass, title.c_str(), style, x, y, 400, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!m_window) { m_view = nullptr; return; }
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(m_window, 20, &dark, sizeof dark);
    if (FUnknownPtr<IPlugViewContentScaleSupport> scale(m_view); scale) scale->setContentScaleFactor(float(GetDpiForWindow(m_window)) / 96.f);
    ViewRect r;
    m_sizing = true;
    if (m_view->getSize(&r) == kResultOk && r.getWidth() > 0) { const RECT o = outer(r.getWidth(), r.getHeight()); SetWindowPos(m_window, nullptr, 0, 0, o.right - o.left, o.bottom - o.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
    const bool attached = m_view->attached(m_window, kPlatformTypeHWND) == kResultOk;
    if (attached && m_view->getSize(&r) == kResultOk && r.getWidth() > 0) { const RECT o = outer(r.getWidth(), r.getHeight()); SetWindowPos(m_window, nullptr, 0, 0, o.right - o.left, o.bottom - o.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
    m_sizing = false;
    if (!attached) { m_view->setFrame(nullptr); m_view = nullptr; DestroyWindow(std::exchange(m_window, nullptr)); return; }
    if (!known) {                                      // первый раз — посередине окна программы
        RECT w{}, area{int(place["left"].toInt()), int(place["top"].toInt()), int(place["right"].toInt()), int(place["bottom"].toInt())};
        GetWindowRect(m_window, &w);
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST), &mi);
        if (area.right <= area.left) area = mi.rcWork;
        const int left = std::max(int(mi.rcWork.left), int(area.left + area.right - (w.right - w.left)) / 2), top = std::max(int(mi.rcWork.top), int(area.top + area.bottom - (w.bottom - w.top)) / 2);
        SetWindowPos(m_window, nullptr, left, top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(m_window, SW_SHOW);
    SetForegroundWindow(m_window);
    lift();
    static const HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, [](HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { if (g_host) g_host->lift(); }, 0, 0, WINEVENT_OUTOFCONTEXT);
    (void)hook;
}

void Host::hide() { closeWindow(false); }

void Host::closeWindow(bool byHand) {
    if (!m_window) return;
    RECT r{};
    GetWindowRect(m_window, &r);
    if (m_view) { m_view->setFrame(nullptr); m_view->removed(); m_view = nullptr; }
    DestroyWindow(std::exchange(m_window, nullptr));
    if (!tell) return;
    core::Json j{core::Json::Object()};
    j.set("x", int(r.left));
    j.set("y", int(r.top));
    j.set("hand", byHand);
    tell(Say::Closed, std::move(j));
}

tresult PLUGIN_API Host::resizeView(IPlugView *view, ViewRect *size) {
    if (!m_window || !size || view != m_view.get()) return kInvalidArgument;
    if (m_sizing) return kResultFalse;
    m_sizing = true;
    const RECT o = outer(size->getWidth(), size->getHeight());
    SetWindowPos(m_window, nullptr, 0, 0, o.right - o.left, o.bottom - o.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    m_sizing = false;
    ViewRect r(0, 0, size->getWidth(), size->getHeight());
    view->onSize(&r);
    return kResultOk;
}

LRESULT CALLBACK Host::windowProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Host *s = g_host && g_host->m_window == h ? g_host : nullptr;
    if (s) switch (m) {
    case WM_CLOSE: s->closeWindow(true); return 0;
    case WM_SETFOCUS: if (const HWND child = GetWindow(h, GW_CHILD)) SetFocus(child); return 0;
    case WM_SIZING: if (s->m_view) {                   // плагин соглашается не на любой размер
        RECT &r = *reinterpret_cast<RECT *>(l);
        const RECT edge = s->outer(0, 0);
        const int ew = edge.right - edge.left, eh = edge.bottom - edge.top;
        ViewRect v(0, 0, r.right - r.left - ew, r.bottom - r.top - eh);
        if (s->m_view->checkSizeConstraint(&v) == kResultOk) {
            if (w == WMSZ_LEFT || w == WMSZ_TOPLEFT || w == WMSZ_BOTTOMLEFT) r.left = r.right - v.getWidth() - ew; else r.right = r.left + v.getWidth() + ew;
            if (w == WMSZ_TOP || w == WMSZ_TOPLEFT || w == WMSZ_TOPRIGHT) r.top = r.bottom - v.getHeight() - eh; else r.bottom = r.top + v.getHeight() + eh;
        }
        return TRUE;
    } break;
    case WM_SIZE: if (s->m_view && !s->m_sizing && w != SIZE_MINIMIZED) { ViewRect v(0, 0, LOWORD(l), HIWORD(l)); s->m_view->onSize(&v); } return 0;
    case WM_DPICHANGED: if (s->m_view) {
        const RECT r = *reinterpret_cast<RECT *>(l);
        SetWindowPos(h, nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (FUnknownPtr<IPlugViewContentScaleSupport> scale(s->m_view); scale) scale->setContentScaleFactor(float(LOWORD(w)) / 96.f);
        return 0;
    } break;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace plug
