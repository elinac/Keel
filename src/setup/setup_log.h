#pragma once
// Append-only UTF-8 setup log (%TEMP%\Keel-Setup-<timestamp>.log by default).

#include <string>

namespace keel::setup {

void LogOpen(const std::wstring& path);
const std::wstring& LogPath();
void Log(const std::wstring& line);

}  // namespace keel::setup
