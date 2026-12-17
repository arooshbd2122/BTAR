#include "Fonts.h"

#include <algorithm>
#include <cwctype>
#include <vector>

using namespace Gdiplus;

namespace
{
    std::wstring Lower(std::wstring text)
    {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return text;
    }

    // GDI+ truncates family names to 31 characters, so a requested face such
    // as "Segoe UI Variable Display Semilight" comes back as "...Semil".
    // Treat either string being a prefix of the other as a match.
    bool SameFace(const std::wstring& a, const std::wstring& b)
    {
        if (a.empty() || b.empty()) return false;
        const size_t shorter = std::min(a.size(), b.size());
        if (shorter < 15) return false;
        return _wcsnicmp(a.c_str(), b.c_str(), shorter) == 0;
    }

    const std::vector<std::wstring>& Installed()
    {
        static const std::vector<std::wstring> names = []
        {
            std::vector<std::wstring> result;
            InstalledFontCollection collection;
            const INT count = collection.GetFamilyCount();
            std::vector<FontFamily> families(static_cast<size_t>(std::max(0, count)));
            INT found = 0;
            if (count > 0)
                collection.GetFamilies(count, families.data(), &found);
            result.reserve(static_cast<size_t>(found));
            for (INT i = 0; i < found; ++i)
            {
                WCHAR name[LF_FACESIZE]{};
                if (families[static_cast<size_t>(i)].GetFamilyName(name, 0) == Ok && name[0])
                    result.emplace_back(name);
            }
            return result;
        }();
        return names;
    }

    std::wstring Pick(std::initializer_list<const wchar_t*> candidates,
                      const wchar_t* fallback)
    {
        const auto& names = Installed();
        for (const wchar_t* candidate : candidates)
        {
            for (const auto& name : names)
            {
                if (SameFace(name, candidate))
                    return name;
            }
        }
        return fallback;
    }

    const Fonts::Family& Build()
    {
        static const Fonts::Family family = []
        {
            Fonts::Family f;
            f.text = Pick({ L"Segoe UI Variable Text", L"Segoe UI", L"Tahoma" }, L"Segoe UI");
            f.textSemibold = Pick({ L"Segoe UI Variable Text Semibold",
                                    L"Segoe UI Semibold",
                                    L"Segoe UI" }, L"Segoe UI");
            f.display = Pick({ L"Segoe UI Variable Display",
                               L"Segoe UI Variable Text Semibold",
                               L"Segoe UI" }, L"Segoe UI");
            f.displayLight = Pick({ L"Segoe UI Variable Display Light",
                                    L"Segoe UI Variable Display",
                                    L"Segoe UI Light",
                                    L"Segoe UI" }, L"Segoe UI");
            f.caption = Pick({ L"Segoe UI Variable Small",
                               L"Segoe UI Variable Text",
                               L"Segoe UI" }, L"Segoe UI");
            return f;
        }();
        return family;
    }
}

const Fonts::Family& Fonts::UI()
{
    return Build();
}
