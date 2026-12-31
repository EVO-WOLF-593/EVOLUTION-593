#pragma once
// EVOLUTION-593: the installer's two languages
#include <windows.h>

namespace Ren
{
inline bool spanish = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH;
inline const wchar_t* T(const wchar_t* es, const wchar_t* en) { return spanish ? es : en; }
inline const char* T(const char* es, const char* en) { return spanish ? es : en; } // UTF-8
} // namespace Ren
