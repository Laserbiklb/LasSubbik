#pragma once
// Сторож проверок: чем занято окно, когда оно не отвечает
#include "engine.h"
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

// Окно занято дольше 60 мс — печатает, чем: стек главного потока в этот миг
class Watch {
public:
    std::atomic<double> since{0};
    explicit Watch(double most = 60) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        m_thread = std::jthread([this, most](std::stop_token s) { double told = 0; while (!s.stop_requested()) { Sleep(5); const double a = since; if (a > 0 && a != told && engine::nowMs() - a > most) { told = a; stack(); } } });
    }
    ~Watch() { m_thread = {}; CloseHandle(m_main); }

private:
    // Стек потока. Печатать — только когда он снова идёт: у него может быть замок печати
    static std::vector<DWORD64> walk(HANDLE thread) {
        std::vector<DWORD64> at;
        if (SuspendThread(thread) == DWORD(-1)) return at;
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        GetThreadContext(thread, &c);
        STACKFRAME64 f{};
        f.AddrPC = {c.Rip, 0, AddrModeFlat}; f.AddrStack = {c.Rsp, 0, AddrModeFlat}; f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
        for (int n = 0; n < 60 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), thread, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++n) at.push_back(f.AddrPC.Offset);
        ResumeThread(thread);
        return at;
    }
    static std::string name(DWORD64 a) {
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]{};
        auto *s = reinterpret_cast<SYMBOL_INFO *>(buf);
        s->SizeOfStruct = sizeof(SYMBOL_INFO);
        s->MaxNameLen = 255;
        IMAGEHLP_LINE64 l{sizeof l};
        DWORD d = 0;
        return SymFromAddr(GetCurrentProcess(), a, nullptr, s) ? std::string(s->Name) + ":" + std::to_string(SymGetLineFromAddr64(GetCurrentProcess(), a, &d, &l) ? l.LineNumber : 0) : std::string();
    }
    void stack() {
        for (const DWORD64 a : walk(m_main)) if (const std::string n = name(a); !n.empty()) std::printf("      занято: %s\n", n.c_str());
        // Чем в этот миг заняты остальные потоки программы; спящие пропускаются
        const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 e{sizeof e};
        for (BOOL ok = Thread32First(all, &e); ok; ok = Thread32Next(all, &e)) {
            if (e.th32OwnerProcessID != GetCurrentProcessId() || e.th32ThreadID == GetCurrentThreadId() || e.th32ThreadID == GetThreadId(m_main)) continue;
            const HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, e.th32ThreadID);
            if (!t) continue;
            std::string line;
            int n = 0;
            bool asleep = false;
            for (const DWORD64 a : walk(t)) {
                const std::string x = name(a);
                if (x.empty()) continue;
                if (!n && (x.starts_with("NtWaitForAlert") || x.starts_with("NtWaitForWork") || x.starts_with("NtDelay") || x.starts_with("ZwWaitForAlert") || x.starts_with("ZwWaitForWork") || x.starts_with("ZwDelay"))) { asleep = true; break; }
                if (n++ < 14) line += (line.empty() ? "" : " < ") + x;
            }
            CloseHandle(t);
            if (!asleep && !line.empty()) std::printf("      поток: %s\n", line.c_str());
        }
        CloseHandle(all);
    }
    HANDLE m_main = nullptr;
    std::jthread m_thread;
};
