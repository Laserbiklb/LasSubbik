#include "taskbar.h"
#include <windows.h>
#include <shobjidl.h>

Taskbar::~Taskbar() { if (m_list) m_list->Release(); }

void Taskbar::set(State s, double part) {
    const int percent = s == Waits && part <= 0 ? 100 : s == Going || s == Waits ? qBound(0, int(part * 100), 100) : s == Failed ? 100 : 0;
    if (s == m_state && percent == m_percent) return;
    m_state = s;
    m_percent = percent;
    if (!m_tried) {
        m_tried = true;
        if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_list)))) m_list = nullptr;
        if (m_list && FAILED(m_list->HrInit())) { m_list->Release(); m_list = nullptr; }
    }
    if (!m_list) return;
    const HWND h = HWND(m_window->winId());
    m_list->SetProgressState(h, s == None ? TBPF_NOPROGRESS : s == Unknown ? TBPF_INDETERMINATE : s == Waits ? TBPF_PAUSED : s == Failed ? TBPF_ERROR : TBPF_NORMAL);
    if (s == Going || s == Waits || s == Failed) m_list->SetProgressValue(h, ULONGLONG(percent), 100);
}
