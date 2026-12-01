// sf_i18n.h -- tiny runtime localization for the Win32 GUI.
//
// The source language is Simplified Chinese: every user-visible string is
// written in Chinese at the call site and passed through tr()/trf().  Missing
// translations fall back to Chinese, so adding a language never breaks the UI.
#pragma once

#include <initializer_list>
#include <string>

namespace sf {
namespace i18n {

enum class Language { ZhCN, En, Ja, Ko, ZhTW };

Language current();
void setLanguage(Language lang);
Language fromCode(const std::string& code);
const char* code(Language lang);
const wchar_t* nativeName(Language lang);

// Exact-string translation; returns the Chinese source if the key is missing.
const char* tr(const char* zh);
std::string trf(const char* zh, std::initializer_list<std::string> args);

std::wstring trw(const char* zh);
std::wstring trfw(const char* zh, std::initializer_list<std::string> args);

}  // namespace i18n
}  // namespace sf
