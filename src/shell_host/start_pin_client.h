#pragma once
#include <windows.h>
#include <string>
namespace keel::start_pin {
HRESULT Invoke(const std::wstring& path, bool pin);
}
