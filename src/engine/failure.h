#pragma once
// Ошибка Direct3D и Direct2D: движок ловит её и создаёт всё заново.
#include <windows.h>
#include <d2d1_1.h>
#include <dxgi1_6.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace engine {

struct Failure : std::runtime_error {
    HRESULT hr;
    Failure(const std::string &text, HRESULT h) : std::runtime_error(text), hr(h) {}
    bool lost() const {
        return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
               hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR || hr == D2DERR_RECREATE_TARGET;
    }
};

inline void check(const char *what, HRESULT hr) {
    if (SUCCEEDED(hr)) return;
    char s[160];
    std::snprintf(s, sizeof s, "%s: 0x%08lX", what, static_cast<unsigned long>(hr));
    throw Failure(s, hr);
}

}  // namespace engine
