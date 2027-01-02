#ifndef PRETTYTEXT_MARKDOWN_SETTINGS_H
#define PRETTYTEXT_MARKDOWN_SETTINGS_H

#include <string>

// Stage 1 stub: the custom-theme loader in themes.cpp only needs the config
// directory. Returning an empty path disables themes.ini loading so the
// built-in THEMES array is the only source.
std::wstring tintaConfigDir();

#endif // PRETTYTEXT_MARKDOWN_SETTINGS_H
