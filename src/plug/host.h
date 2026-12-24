#pragma once
// Плагин внутри помощника. Всё, кроме process, — в потоке окна.
#include "link.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include <functional>
#include <map>
#include <memory>
#include <mutex>

namespace plug {

core::Json listEffects(const std::string &path);       // {"effects": […]} или {"why": …}

class Host final : public Steinberg::Vst::IComponentHandler, public Steinberg::Vst::IComponentHandler2, public Steinberg::IPlugFrame {
public:
    explicit Host(HWND messages) : m_messages(messages) {}
    ~Host();
    // Пусто — получилось; иначе причина: module, class, start, audio
    std::string load(const std::string &path, const std::string &cid, bool offline, const std::string &state, const std::string &view);
    void setState(const std::string &state, const std::string &view, std::int64_t number = 0);     // number — какая это посылка программы
    int delay() const { return m_delay; }
    bool hasWindow() const { return m_hasWindow; }
    void show(const std::wstring &title, const core::Json &place);
    void hide();
    void onTimer();                                    // раз в 30 мс
    void onRestart(int flags);
    void reset();                                      // забыть прежний звук
    // Поток звука
    void process(const float *in, float *out, int count, std::int64_t place);
    void idle();                                       // звука нет, а ручки крутят

    std::function<void(Say, core::Json)> tell;

    static constexpr UINT kRestart = WM_APP + 1, kReset = WM_APP + 2, kMessage = WM_APP + 3;

    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid, void **obj) override;
    Steinberg::uint32 PLUGIN_API addRef() override { return 100; }
    Steinberg::uint32 PLUGIN_API release() override { return 100; }

private:
    Steinberg::tresult PLUGIN_API beginEdit(Steinberg::Vst::ParamID id) override;
    Steinberg::tresult PLUGIN_API performEdit(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue v) override;
    Steinberg::tresult PLUGIN_API endEdit(Steinberg::Vst::ParamID id) override;
    Steinberg::tresult PLUGIN_API restartComponent(Steinberg::int32 flags) override;
    Steinberg::tresult PLUGIN_API setDirty(Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API requestOpenEditor(Steinberg::FIDString) override { return Steinberg::kNotImplemented; }
    Steinberg::tresult PLUGIN_API startGroupEdit() override { return Steinberg::kResultOk; }
    Steinberg::tresult PLUGIN_API finishGroupEdit() override { return Steinberg::kResultOk; }
    Steinberg::tresult PLUGIN_API resizeView(Steinberg::IPlugView *view, Steinberg::ViewRect *size) override;

    void buses();
    void activate(bool on);
    void touched(bool byHand);
    void run(int count, std::int64_t place);
    std::pair<std::string, std::string> take();        // нынешние настройки
    static LRESULT CALLBACK windowProc(HWND h, UINT m, WPARAM w, LPARAM l);
    void closeWindow(bool byHand);
    RECT outer(int w, int h) const;
    void lift();

    HWND m_messages, m_window = nullptr;
    std::shared_ptr<VST3::Hosting::Module> m_module;
    std::unique_ptr<Steinberg::Vst::PlugProvider> m_provider;
    Steinberg::IPtr<Steinberg::Vst::IComponent> m_component;
    Steinberg::IPtr<Steinberg::Vst::IAudioProcessor> m_processor;
    Steinberg::IPtr<Steinberg::Vst::IEditController> m_controller;
    Steinberg::IPtr<Steinberg::IPlugView> m_view;
    bool m_offline = false, m_hasWindow = false, m_active = false, m_sizing = false;
    int m_delay = 0;

    std::mutex m_running;                              // обработка и её остановка не пересекаются
    Steinberg::Vst::HostProcessData m_data;
    Steinberg::Vst::ParameterChanges m_in, m_out;
    Steinberg::Vst::EventList m_events, m_eventsOut;
    Steinberg::Vst::ProcessContext m_context{};
    std::mutex m_paramLock;
    std::map<Steinberg::Vst::ParamID, double> m_edits, m_shown;

    std::pair<std::string, std::string> m_last;        // что программа уже знает
    std::uint64_t m_dirty = 0, m_firstDirty = 0, m_deaf = 0;
    int m_holding = 0;
    std::int64_t m_number = 0;
};

}  // namespace plug
