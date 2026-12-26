#include "computer.h"
#include "theme.h"
#include <QDir>
#include <QSettings>
#include <QStringList>
#include <dxgi1_6.h>
#include <shellscalingapi.h>
#include <windows.h>
#include <wrl/client.h>

namespace {
QString gb(quint64 b) { return tx("size.gb").arg(QString::number(double(b) / (1ull << 30), 'f', b < (10ull << 30) ? 1 : 0).replace(u'.', u',')); }
}  // namespace

QString computerText(const QString &display, const QString &data) {
    QStringList l;
    const QSettings v(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"), QSettings::NativeFormat);
    const int build = v.value(QStringLiteral("CurrentBuildNumber")).toInt();
    l << QStringLiteral("LasSubbik ") + QStringLiteral(LAS_VERSION);
    // Windows 11 в этой записи тоже называет себя десяткой
    l << tx("computer.windows").arg(build >= 22000 ? 11 : 10).arg(v.value(QStringLiteral("DisplayVersion")).toString()).arg(build).arg(v.value(QStringLiteral("UBR")).toInt());
    const QSettings cpu(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"), QSettings::NativeFormat);
    l << tx("computer.cpu").arg(cpu.value(QStringLiteral("ProcessorNameString")).toString().simplified()).arg(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    MEMORYSTATUSEX m{sizeof m};
    GlobalMemoryStatusEx(&m);
    l << tx("computer.memory").arg(gb(m.ullTotalPhys), gb(m.ullAvailPhys));

    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> f;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) {
        ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; SUCCEEDED(f->EnumAdapters1(i, &a)); ++i) {
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            LARGE_INTEGER n{};
            a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &n);
            const auto q = quint64(n.QuadPart);
            l << tx("computer.gpu").arg(QString::fromWCharArray(d.Description).simplified(), QStringLiteral("%1.%2.%3.%4").arg(q >> 48).arg(q >> 32 & 0xFFFF).arg(q >> 16 & 0xFFFF).arg(q & 0xFFFF),
                                        gb(d.DedicatedVideoMemory ? d.DedicatedVideoMemory : d.SharedSystemMemory));
        }
    }
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR h, HDC, RECT *, LPARAM p) -> BOOL {
        MONITORINFOEXW i{};
        i.cbSize = sizeof i;
        GetMonitorInfoW(h, &i);
        DEVMODEW d{};
        d.dmSize = sizeof d;
        EnumDisplaySettingsW(i.szDevice, ENUM_CURRENT_SETTINGS, &d);
        UINT x = 96, y = 96;
        GetDpiForMonitor(h, MDT_EFFECTIVE_DPI, &x, &y);
        *reinterpret_cast<QStringList *>(p) << tx("computer.monitor").arg(d.dmPelsWidth).arg(d.dmPelsHeight).arg(d.dmDisplayFrequency).arg(x * 100 / 96);
        return TRUE;
    }, LPARAM(&l));
    if (!display.isEmpty()) l << tx("computer.display").arg(display);
    ULARGE_INTEGER free{}, total{};
    if (GetDiskFreeSpaceExW(QDir::toNativeSeparators(data).left(3).toStdWString().c_str(), &free, &total, nullptr))
        l << tx("computer.disk").arg(data.left(2), gb(free.QuadPart), gb(total.QuadPart));
    return l.join(u'\n') + u'\n';
}

quint64 videoMemory() {
    static const quint64 most = [] {
        using Microsoft::WRL::ComPtr;
        quint64 r = 0;
        ComPtr<IDXGIFactory1> f;
        ComPtr<IDXGIAdapter1> a;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) for (UINT i = 0; SUCCEEDED(f->EnumAdapters1(i, &a)); ++i) {
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) r = qMax(r, quint64(d.DedicatedVideoMemory));
        }
        return r;
    }();
    return most;
}
