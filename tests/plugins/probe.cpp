// Пробные плагины для проверок: обычный, с задержкой, медленный, зависающий, падающий и другие.
// LAS_BAD: 1 — файл падает при загрузке, 2 — зависает при загрузке.
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/base/ibstream.h"
#include <windows.h>
#include <algorithm>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

bool InitModule() {
#if LAS_BAD == 1
    *static_cast<volatile int *>(nullptr) = 1;
#elif LAS_BAD == 2
    Sleep(INFINITE);
#endif
    return true;
}
bool DeinitModule() { return true; }

namespace {
enum Mode { Plain, Late, Slow, Hangs, Crashes, CrashesAtStart, Refuses, Mono, Synth, Echo, Shifty, Count };

// Ручка 1 — громкость 0…2. Ручка 2: у Slow — задумчивость 0…100 мс, у Hangs и Crashes — больше половины: беда случается,
// у Shifty — задержка 0…4800 отсчётов
class Probe : public SingleComponentEffect {
public:
    explicit Probe(Mode m) : m_mode(m) {}
    static FUnknown *make(void *mode) { return static_cast<IAudioProcessor *>(new Probe(Mode(reinterpret_cast<std::intptr_t>(mode)))); }

    tresult PLUGIN_API initialize(FUnknown *context) override {
        if (m_mode == CrashesAtStart) *static_cast<volatile int *>(nullptr) = 1;
        if (m_mode == Refuses) return kResultFalse;
        const tresult r = SingleComponentEffect::initialize(context);
        const auto a = m_mode == Mono ? SpeakerArr::kMono : SpeakerArr::kStereo;
        addAudioInput(STR16("In"), a);
        addAudioOutput(STR16("Out"), a);
        parameters.addParameter(STR16("Volume"), nullptr, 0, .5, ParameterInfo::kCanAutomate, 1);
        parameters.addParameter(STR16("Trouble"), nullptr, 0, 0, ParameterInfo::kCanAutomate, 2);
        return r;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement *in, int32 ni, SpeakerArrangement *out, int32 no) override {
        const auto a = m_mode == Mono ? SpeakerArr::kMono : SpeakerArr::kStereo;
        return ni == 1 && no == 1 && in[0] == a && out[0] == a ? kResultTrue : kResultFalse;
    }
    uint32 PLUGIN_API getLatencySamples() override { return uint32(lag()); }
    tresult PLUGIN_API setActive(TBool on) override { if (on) { m_line.assign(std::size_t(lag()) * 2, 0.f); m_echo.assign(48000, 0.f); m_at = 0; } return kResultOk; }
    tresult PLUGIN_API process(ProcessData &d) override {
        if (d.inputParameterChanges) for (int32 i = 0; i < d.inputParameterChanges->getParameterCount(); ++i) {
            IParamValueQueue *q = d.inputParameterChanges->getParameterData(i);
            int32 at; ParamValue v;
            if (q->getPoint(q->getPointCount() - 1, at, v) == kResultOk) (q->getParameterId() == 1 ? m_volume : m_trouble) = v;
        }
        if (!d.numSamples) return kResultOk;
        if (m_mode == Slow) { LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); do QueryPerformanceCounter(&b); while (double(b.QuadPart - a.QuadPart) / double(f.QuadPart) < m_trouble * .1); }     // считает, а не спит
        if (m_mode == Hangs && m_trouble > .5) Sleep(INFINITE);
        if (m_mode == Crashes && m_trouble > .5) *static_cast<volatile int *>(nullptr) = 1;
        const int ch = d.outputs[0].numChannels;
        for (int32 i = 0; i < d.numSamples; ++i) for (int c = 0; c < ch; ++c) {
            float x = d.inputs[0].channelBuffers32[c][i] * float(m_volume * 2);
            if (!m_line.empty()) { std::swap(x, m_line[(m_at * 2 + std::size_t(c)) % m_line.size()]); }
            if (m_mode == Echo) { float &e = m_echo[(m_at * 2 + std::size_t(c)) % m_echo.size()]; x += e * .6f; e = x; }     // полсекунды
            d.outputs[0].channelBuffers32[c][i] = x;
            if (c == ch - 1) ++m_at;
        }
        return kResultOk;
    }
    tresult PLUGIN_API setComponentState(IBStream *s) override { double v[2]; int32 n = 0; if (s->read(v, sizeof v, &n) == kResultOk && n == sizeof v) { setParamNormalized(1, v[0]); setParamNormalized(2, v[1]); } return kResultOk; }
    tresult PLUGIN_API setState(IBStream *s) override {
        double v[2]; int32 n = 0;
        if (s->read(v, sizeof v, &n) != kResultOk || n != sizeof v) return kResultFalse;
        m_volume = v[0];
        const bool moved = m_mode == Shifty && v[1] != m_trouble;
        m_trouble = v[1];
        setParamNormalized(1, m_volume);
        setParamNormalized(2, m_trouble);
        if (moved && componentHandler) componentHandler->restartComponent(kLatencyChanged);
        if (componentHandler) componentHandler->restartComponent(kParamValuesChanged);       // так делают многие: программа не должна принять это за человека
        return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream *s) override { double v[2]{getParamNormalized(1), getParamNormalized(2)}; int32 n = 0; return s->write(v, sizeof v, &n); }

    IPlugView *PLUGIN_API createView(FIDString name) override;
    void turn(double v) { setParamNormalized(1, v); beginEdit(1); performEdit(1, v); endEdit(1); }

private:
    int lag() const { return m_mode == Late ? 1000 : m_mode == Shifty ? int(m_trouble * 4800 + .5) : 0; }
    Mode m_mode;
    double m_volume = .5, m_trouble = 0;
    std::vector<float> m_line, m_echo;
    std::size_t m_at = 0;
};

// Окно: щелчок ставит громкость по месту щелчка
class View : public EditorView {
public:
    explicit View(Probe *p) : EditorView(p), m_probe(p) { rect = ViewRect(0, 0, 320, 200); }
    tresult PLUGIN_API isPlatformTypeSupported(FIDString t) override { return FIDStringsEqual(t, kPlatformTypeHWND) ? kResultTrue : kResultFalse; }
    tresult PLUGIN_API canResize() override { return kResultTrue; }
    tresult PLUGIN_API checkSizeConstraint(ViewRect *r) override { r->right = r->left + std::max<int32>(200, r->getWidth()); r->bottom = r->top + std::max<int32>(100, r->getHeight()); return kResultOk; }
    void attachedToParent() override {
        WNDCLASSW c{};
        c.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            const auto v = reinterpret_cast<View *>(GetWindowLongPtrW(h, GWLP_USERDATA));
            if (v && m == WM_LBUTTONDOWN) { v->m_probe->turn(double(LOWORD(l)) / v->rect.getWidth()); return 0; }
            if (v && m == WM_RBUTTONDOWN && v->plugFrame) { ViewRect r(0, 0, 400, 260); v->plugFrame->resizeView(v, &r); return 0; }
            return DefWindowProcW(h, m, w, l);
        };
        c.lpszClassName = L"LasProbeView";
        c.hbrBackground = CreateSolidBrush(RGB(90, 60, 30));
        c.hInstance = GetModuleHandleW(nullptr);
        RegisterClassW(&c);
        m_h = CreateWindowW(c.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 0, 0, rect.getWidth(), rect.getHeight(), HWND(systemWindow), nullptr, c.hInstance, nullptr);
        SetWindowLongPtrW(m_h, GWLP_USERDATA, LONG_PTR(this));
    }
    void removedFromParent() override { if (m_h) DestroyWindow(m_h); m_h = nullptr; }
    tresult PLUGIN_API onSize(ViewRect *r) override { rect = *r; if (m_h) SetWindowPos(m_h, nullptr, 0, 0, r->getWidth(), r->getHeight(), SWP_NOZORDER | SWP_NOACTIVATE); return kResultOk; }
private:
    Probe *m_probe;
    HWND m_h = nullptr;
};
IPlugView *PLUGIN_API Probe::createView(FIDString name) { return FIDStringsEqual(name, ViewType::kEditor) && m_mode != Mono ? new View(this) : nullptr; }
}  // namespace

#define PROBE(mode, title, kind) { const TUID id = INLINE_UID(0x4C617350, 0x726F6265, 0x00000000, mode); static PClassInfo2 c(id, PClassInfo::kManyInstances, kVstAudioEffectClass, title, 0, kind, nullptr, "1.0", kVstVersionString); gPluginFactory->registerClass(&c, Probe::make, reinterpret_cast<void *>(std::intptr_t(mode))); }

SMTG_EXPORT_SYMBOL IPluginFactory *PLUGIN_API GetPluginFactory() {
    if (!gPluginFactory) {
        static PFactoryInfo info("Laserbik", "", "", Vst::kDefaultFactoryFlags);
        gPluginFactory = new CPluginFactory(info);
        PROBE(Plain, "Probe Plain", "Fx") PROBE(Late, "Probe Late", "Fx|Delay") PROBE(Slow, "Probe Slow", "Fx") PROBE(Hangs, "Probe Hangs", "Fx") PROBE(Crashes, "Probe Crashes", "Fx")
        PROBE(CrashesAtStart, "Probe CrashesAtStart", "Fx") PROBE(Refuses, "Probe Refuses", "Fx") PROBE(Mono, "Probe Mono", "Fx") PROBE(Synth, "Probe Synth", "Instrument|Synth") PROBE(Echo, "Probe Echo", "Fx") PROBE(Shifty, "Probe Shifty", "Fx")
    } else gPluginFactory->addRef();
    return gPluginFactory;
}
