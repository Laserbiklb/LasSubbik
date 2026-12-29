#pragma once
// Проверка упала — в журнале видно где
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#include <cstdio>
#include <exception>

// Отказ внутри Qt или стандартной библиотеки завершает программу мимо ловли исключений: превращаем его в исключение
inline void abortHere(int) { RaiseException(0xE0000001, 0, 0, nullptr); }

inline void traceCrashes() {
    std::signal(SIGABRT, abortHere);
    std::set_terminate([] { abortHere(0); });
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS *e) -> LONG {
        const HANDLE me = GetCurrentProcess();
        SymInitialize(me, nullptr, TRUE);
        std::printf("[НЕТ] падение %08lx\n", e->ExceptionRecord->ExceptionCode);
        CONTEXT c = *e->ContextRecord;
        STACKFRAME64 f{};
        f.AddrPC = {c.Rip, 0, AddrModeFlat};
        f.AddrStack = {c.Rsp, 0, AddrModeFlat};
        f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
        for (int n = 0; n < 25 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, me, GetCurrentThread(), &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++n) {
            alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]{};
            auto *s = reinterpret_cast<SYMBOL_INFO *>(buf);
            s->SizeOfStruct = sizeof(SYMBOL_INFO);
            s->MaxNameLen = 255;
            IMAGEHLP_LINE64 l{sizeof l};
            DWORD d = 0;
            if (SymFromAddr(me, f.AddrPC.Offset, nullptr, s)) std::printf("   %s:%lu\n", s->Name, SymGetLineFromAddr64(me, f.AddrPC.Offset, &d, &l) ? l.LineNumber : 0);
        }
        return EXCEPTION_EXECUTE_HANDLER;
    });
}
