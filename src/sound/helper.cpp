#include "helper.h"
#include <mutex>

namespace sound {
namespace {
// Программа закрылась как угодно — помощники закрываются вместе с ней
HANDLE family() {
    static const HANDLE job = [] {
        const HANDLE j = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION x{};
        x.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(j, JobObjectExtendedLimitInformation, &x, sizeof x);
        return j;
    }();
    return job;
}
}  // namespace

std::wstring hex(HANDLE h) { wchar_t s[24]; swprintf_s(s, L"%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(h))); return s; }

Handle launch(const std::wstring &exe, const std::wstring &args, std::vector<HANDLE> give, DWORD *pid, DWORD flags, bool io) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
    std::vector<char> room(size);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_FORCEOFFFEEDBACK;
    if (io && give.size() >= 3) {
        si.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = give[0];
        si.StartupInfo.hStdOutput = give[1];
        si.StartupInfo.hStdError = give[2];
    }
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 2, 0, &size)) return {};
    HANDLE job = family();
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give.data(), give.size() * sizeof(HANDLE), nullptr, nullptr);
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof job, nullptr, nullptr);
    static const bool named = [] { return SetEnvironmentVariableW(L"LASSUBBIK_PARENT", std::to_wstring(GetCurrentProcessId()).c_str()) != 0; }();
    (void)named;
    // Наследуются только на этот миг: чужие процессы программы не должны держать наши трубы открытыми
    static std::mutex one;
    std::lock_guard g(one);
    for (const HANDLE h : give) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    std::wstring line = L"\"" + exe + L"\" " + args;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | flags, nullptr, nullptr, &si.StartupInfo, &pi);
    for (const HANDLE h : give) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (!ok) return {};
    CloseHandle(pi.hThread);
    if (pid) *pid = pi.dwProcessId;
    return Handle(pi.hProcess);
}

}  // namespace sound
