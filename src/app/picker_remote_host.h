#pragma once
#include <windows.h>
#include <string>
namespace keel::app {
int RunPickerRemoteHost(const std::wstring& pipe, DWORD parent_pid);
}
