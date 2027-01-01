#pragma once
// На что уходит время окна: стек главного потока каждую миллисекунду, потом — сколько времени прошло внутри каждой функции программы
#include "watch.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <set>

class Profile {
public:
    Profile() {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
        GetCurrentThreadStackLimits(&m_low, &m_high);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        m_thread = std::jthread([this](std::stop_token s) {
            while (!s.stop_requested()) {
                Sleep(1);
                if (!m_on) continue;
                auto at = walk();
                const std::lock_guard g(m_lock);
                if (m_on) m_stacks.push_back(std::move(at));
            }
        });
    }
    ~Profile() { m_thread = {}; CloseHandle(m_main); }
    void start() { const std::lock_guard g(m_lock); m_stacks.clear(); m_on = true; }
    void pause() { m_on = false; }
    void go() { m_on = true; }
    // Печатает функции, внутри которых прошло не меньше part всего времени
    void tell(double part = .05, int most = 22) {
        m_on = false;
        const std::lock_guard g(m_lock);
        std::map<DWORD64, std::string> names;
        std::map<std::string, int> inside;
        for (const auto &s : m_stacks) {
            std::set<std::string> here;
            for (const DWORD64 a : s) {
                auto [i, fresh] = names.try_emplace(a);
                if (fresh) { i->second = Watch::name(a); if (const auto c = i->second.rfind(':'); c != std::string::npos) i->second.resize(c); }
                if (!i->second.empty()) here.insert(i->second);
            }
            for (const auto &n : here) ++inside[n];
        }
        std::vector<std::pair<int, std::string>> all;
        // Чужое — Qt, Windows, запуск — только мешает читать
        const auto ours = [](const std::string &n) { for (const char *x : {"Q", "q", "Nt", "Zw", "Rtl", "PostM", "std::", "main", "busyPart", "__scrt", "BaseThread", "App::", "steps", "SetEvent", "operator"}) if (n.starts_with(x)) return false; return true; };
        for (const auto &[n, k] : inside) if (ours(n) && (k >= double(m_stacks.size()) * part && k < double(m_stacks.size()) * .97)) all.emplace_back(k, n);
        std::sort(all.rbegin(), all.rend());
        for (int i = 0; i < int(all.size()) && i < most; ++i) std::printf("        %3.0f %%  %s\n", 100. * all[std::size_t(i)].first / double(m_stacks.size()), all[std::size_t(i)].second.c_str());
    }

private:
    // Пока поток стоит, только копируется его стек: он мог остановиться с замком памяти в руках, и любая наша просьба о памяти ждала бы его вечно
    static inline thread_local std::vector<BYTE> t_copy;
    static inline thread_local DWORD64 t_from = 0, t_size = 0;
    static BOOL CALLBACK read(HANDLE process, DWORD64 at, PVOID to, DWORD n, LPDWORD got) {
        if (at >= t_from && at + n <= t_from + t_size) { memcpy(to, t_copy.data() + (at - t_from), n); *got = n; return TRUE; }
        SIZE_T done = 0;
        const BOOL ok = ReadProcessMemory(process, reinterpret_cast<const void *>(at), to, n, &done);
        *got = DWORD(done);
        return ok;
    }
    std::vector<DWORD64> walk() {
        t_copy.resize(256 * 1024);
        std::vector<DWORD64> at;
        at.reserve(100);
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        if (SuspendThread(m_main) == DWORD(-1)) return at;
        const bool ok = GetThreadContext(m_main, &c) && c.Rsp >= m_low && c.Rsp < m_high;
        if (ok) { t_from = c.Rsp; t_size = std::min<DWORD64>(t_copy.size(), m_high - c.Rsp); memcpy(t_copy.data(), reinterpret_cast<const void *>(c.Rsp), t_size); }
        ResumeThread(m_main);
        if (!ok) return at;
        STACKFRAME64 f{};
        f.AddrPC = {c.Rip, 0, AddrModeFlat}; f.AddrStack = {c.Rsp, 0, AddrModeFlat}; f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
        for (int n = 0; n < 100 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), m_main, &f, &c, read, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; ++n) at.push_back(f.AddrPC.Offset);
        return at;
    }
    ULONG_PTR m_low = 0, m_high = 0;
    HANDLE m_main = nullptr;
    std::atomic<bool> m_on{false};
    std::mutex m_lock;
    std::vector<std::vector<DWORD64>> m_stacks;
    std::jthread m_thread;
};
