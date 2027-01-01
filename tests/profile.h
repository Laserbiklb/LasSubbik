#pragma once
// На что уходит время окна: стек главного потока каждую миллисекунду, потом — сколько времени прошло внутри каждой функции программы
#include "watch.h"
#include <algorithm>
#include <map>
#include <mutex>
#include <set>

class Profile {
public:
    Profile() {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        m_thread = std::jthread([this](std::stop_token s) {
            while (!s.stop_requested()) {
                Sleep(1);
                if (!m_on) continue;
                auto at = Watch::walk(m_main);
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
        for (const auto &[n, k] : inside) if (k >= double(m_stacks.size()) * part && k < double(m_stacks.size()) * .97) all.emplace_back(k, n);
        std::sort(all.rbegin(), all.rend());
        for (int i = 0; i < int(all.size()) && i < most; ++i) std::printf("        %3.0f %%  %s\n", 100. * all[std::size_t(i)].first / double(m_stacks.size()), all[std::size_t(i)].second.c_str());
    }

private:
    HANDLE m_main = nullptr;
    std::atomic<bool> m_on{false};
    std::mutex m_lock;
    std::vector<std::vector<DWORD64>> m_stacks;
    std::jthread m_thread;
};
