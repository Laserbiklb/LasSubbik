#pragma once
// Разговор с уже открытой программой: показать окно и открыть файл. Общее у программы и запускающего файла, без Qt.
#include <string>
#include <windows.h>

namespace handoff {

inline constexpr ULONG_PTR kMagic = 0x4C533246;       // «LS2F» у WM_COPYDATA
enum Answer : LRESULT { kTaken = 1, kClosing = 2 };   // что отвечает окно
enum class Reply { None, Taken, Silent };             // None — программа не запущена, Silent — не отвечает

std::wstring instanceName(std::wstring folder);        // имя по папке настроек
bool running(const std::wstring &name);
// Передать файл (пустой — только показать окно). Закрывающуюся программу ждёт до конца, молчащую — silentMs
Reply call(const std::wstring &name, const std::wstring &file, DWORD silentMs = 10000);

}  // namespace handoff
