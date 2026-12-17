#pragma once
#include <windows.h>
#include <objidl.h> // IStream, needed by the GDI+ headers under WIN32_LEAN_AND_MEAN
#include <gdiplus.h>
#include <string>

// Resolves the best available UI faces once so the app and the HUD stay on
// the same typography. Prefers Segoe UI Variable (the modern Windows 11
// design face) and falls back to the classic Segoe UI family.
namespace Fonts
{
    struct Family
    {
        std::wstring text;          // regular body text
        std::wstring textSemibold;  // labels, titles, buttons
        std::wstring display;       // headings
        std::wstring displayLight;  // airy large numerals
        std::wstring caption;       // hints and captions
    };

    const Family& UI();
}
