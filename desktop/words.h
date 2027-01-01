// Windows' letters and ours
#pragma once
#include <string>
std::wstring wide(const std::string &s);
std::string narrow(const wchar_t *w);
