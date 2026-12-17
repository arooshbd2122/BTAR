#include "MixerHud.h"

#include "Fonts.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

using namespace Gdiplus;

namespace
{
    constexpr float kShadow = 12.0f;
    constexpr float kCardW = 320.0f;
    constexpr float kCardH = 142.0f;
    constexpr float kCardRadius = 16.0f;
    constexpr UINT_PTR kAnimTimerId = 101; // must not collide with App timer ids
    constexpr float kFadeSeconds = 0.14f;

    MixerHud* s_instance = nullptr;

    Color Fade(const Color& c, float alpha)
    {
        const float a = std::clamp(alpha, 0.0f, 1.0f) * (c.GetA() / 255.0f);
        return Color(static_cast<BYTE>(std::lround(a * 255.0f)), c.GetR(), c.GetG(), c.GetB());
    }

    Color Hex(DWORD rgb, BYTE a = 255)
    {
        return Color(a, static_cast<BYTE>((rgb >> 16) & 0xFF),
                        static_cast<BYTE>((rgb >> 8) & 0xFF),
                        static_cast<BYTE>(rgb & 0xFF));
    }

    float EaseInOut(float t)
    {
        t = std::clamp(t, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    // Keys that must keep flowing while the mixer is modal so modifier state
    // never sticks and the hold shortcut itself can still be released.
    bool IsPassThroughKey(DWORD vk)
    {
        switch (vk)
        {
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
        case VK_CAPITAL:
        case VK_NUMLOCK:
            return true;
        default:
            return false;
        }
    }

    std::unique_ptr<GraphicsPath> RoundRectPath(const RectF& r, float radius)
    {
        auto path = std::make_unique<GraphicsPath>();
        float d = radius * 2.0f;
        if (d > r.Width) d = r.Width;
        if (d > r.Height) d = r.Height;
        path->AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
        path->AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
        path->AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
        path->AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
        path->CloseFigure();
        return path;
    }

    void FillRound(Graphics& g, const RectF& r, float radius, const Color& color)
    {
        auto path = RoundRectPath(r, radius);
        SolidBrush brush(color);
        g.FillPath(&brush, path.get());
    }

    void StrokeRound(Graphics& g, const RectF& r, float radius, const Color& color, float width = 1.0f)
    {
        auto path = RoundRectPath(r, radius);
        Pen pen(color, width);
        g.DrawPath(&pen, path.get());
    }

    void DrawStr(Graphics& g, const std::wstring& text, const RectF& rect, const Font* font,
                 const Color& color, StringAlignment h = StringAlignmentNear,
                 StringAlignment v = StringAlignmentCenter)
    {
        if (text.empty() || !font) return;
        StringFormat fmt;
        fmt.SetAlignment(h);
        fmt.SetLineAlignment(v);
        fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush brush(color);
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), font, rect, &fmt, &brush);
    }
}

MixerHud::~MixerHud()
{
    Destroy();
}

bool MixerHud::Create(HINSTANCE hInstance)
{
    if (m_hwnd) return true;
    m_hinst = hInstance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MixerHud::WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = nullptr; // the pointer is hidden while the mixer is up
    wc.lpszClassName = ClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                             ClassName, L"Bluetooth Audio Receiver Mixer", WS_POPUP,
                             0, 0, 10, 10, nullptr, nullptr, hInstance, this);
    if (!m_hwnd) return false;

    s_instance = this;
    m_dpi = GetDpiForWindow(m_hwnd);
    if (!m_dpi) m_dpi = GetDpiForSystem();
    if (!m_dpi) m_dpi = 96;

    CreateFonts();
    Layout();
    PrepareSurface();
    return true;
}

void MixerHud::Destroy()
{
    RemoveHooks();
    StopTimer();
    ShowPointer();
    ClearBlockedKeys();

    if (m_hwnd)
    {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    s_instance = (s_instance == this) ? nullptr : s_instance;

    m_visible = false;
    m_hiding = false;
    m_alpha = 0.0f;
    m_frameDirty = false;
    m_pointerParked = false;

    ReleaseSurface();
    m_fontName.reset();
    m_fontPercent.reset();
    m_fontHint.reset();
}

void MixerHud::SetTargets(std::vector<HudTarget> targets)
{
    std::wstring keep;
    if (const HudTarget* active = ActiveTarget()) keep = active->id;

    m_targets = std::move(targets);
    if (m_targets.empty())
        m_targets.push_back(HudTarget{ L"", L"Global volume", 100 });

    int index = 0;
    for (size_t i = 0; i < m_targets.size(); ++i)
    {
        if (m_targets[i].id == keep)
        {
            index = static_cast<int>(i);
            break;
        }
    }
    m_index = ClampIndex(index);
    if (const HudTarget* active = ActiveTarget())
        m_displayPercent = static_cast<float>(std::clamp(active->percent, 0, 100));

    if (m_hwnd && (m_visible || m_hiding))
    {
        ResetSwipe();
        m_frameDirty = true;
        EnsureTimer();
    }
}

void MixerHud::SetCorner(int corner)
{
    m_corner = std::clamp(corner, 0, 3);
    if (m_hwnd && (m_visible || m_hiding))
    {
        PositionWindow();
        m_frameDirty = true;
        EnsureTimer();
    }
}

void MixerHud::SetInverted(bool inverted)
{
    m_inverted = inverted;
}

void MixerHud::SetDark(bool dark)
{
    if (m_dark == dark) return;
    m_dark = dark;
    if (m_bgReady) PrepareBackground();
    if (m_hwnd && (m_visible || m_hiding))
    {
        m_frameDirty = true;
        EnsureTimer();
    }
}

void MixerHud::SetProfilesEnabled(bool enabled)
{
    if (m_profilesEnabled == enabled) return;
    m_profilesEnabled = enabled;
    if (m_hwnd && (m_visible || m_hiding)) { m_frameDirty = true; EnsureTimer(); }
}

void MixerHud::SetProfiles(const std::vector<std::wstring>& names, int activeIndex)
{
    m_profiles = names;
    m_profileIndex = (names.empty() ? -1 : std::clamp(activeIndex, -1, static_cast<int>(names.size()) - 1));
    if (m_hwnd && (m_visible || m_hiding)) { m_frameDirty = true; EnsureTimer(); }
}

void MixerHud::SetActiveProfile(int index)
{
    const int next = (m_profiles.empty() ? -1 : std::clamp(index, -1, static_cast<int>(m_profiles.size()) - 1));
    if (m_profileIndex == next) return;
    m_profileIndex = next;
    if (m_hwnd && (m_visible || m_hiding)) { m_frameDirty = true; EnsureTimer(); }
}

void MixerHud::Show()
{
    if (!m_hwnd) return;

    if (m_targets.empty())
        m_targets.push_back(HudTarget{ L"", L"Global volume", 100 });
    m_index = ClampIndex(m_index);

    m_visible = true;
    m_hiding = false;
    if (m_onVisibility) m_onVisibility(true);

    PositionWindow();
    Layout();
    PrepareSurface();
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ClearBlockedKeys();
    InstallHooks();

    // While held the mixer is modal, so the pointer can be hijacked: hide it,
    // remember where it was, and park it on the card. Every move then becomes
    // relative swipe distance, with no drag and no screen edge to hit.
    POINT cursor{};
    if (GetCursorPos(&cursor)) m_restorePoint = cursor;
    HidePointer();
    ParkPointer();

    if (m_alpha <= 0.01f)
    {
        if (const HudTarget* active = ActiveTarget())
            m_displayPercent = static_cast<float>(std::clamp(active->percent, 0, 100));
    }
    ResetSwipe();

    m_lastTick = GetTickCount64();
    m_frameDirty = true;
    EnsureTimer();
    Render();
}

void MixerHud::Hide()
{
    if (!m_hwnd) return;
    if (!m_visible && !m_hiding) return;

    m_visible = false;
    m_hiding = true;
    if (m_onVisibility) m_onVisibility(false);
    RemoveHooks();

    // Give the pointer back immediately; only the fade is still running.
    ShowPointer();
    RestorePointer();
    ClearBlockedKeys();
    m_lastTick = GetTickCount64();
    EnsureTimer();
}

void MixerHud::PrepareSurface()
{
    const int w = std::max(1, static_cast<int>(std::lround(Px(kCardW + kShadow * 2.0f))));
    const int h = std::max(1, static_cast<int>(std::lround(Px(kCardH + kShadow * 2.0f))));
    if (m_memDC && w == m_bmpW && h == m_bmpH) return;

    ReleaseSurface();

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(nullptr);
    m_memDC = CreateCompatibleDC(screen);
    m_memBmp = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
    ReleaseDC(nullptr, screen);

    if (!m_memDC || !m_memBmp || !m_bits)
    {
        ReleaseSurface();
        return;
    }

    m_memOld = reinterpret_cast<HBITMAP>(SelectObject(m_memDC, m_memBmp));
    m_bmpW = w;
    m_bmpH = h;

    PrepareBackground();
}

void MixerHud::ReleaseSurface()
{
    ReleaseBackground();
    if (m_memDC && m_memOld)
        SelectObject(m_memDC, m_memOld);
    if (m_memBmp)
        DeleteObject(m_memBmp);
    if (m_memDC)
        DeleteDC(m_memDC);
    m_memDC = nullptr;
    m_memBmp = nullptr;
    m_memOld = nullptr;
    m_bits = nullptr;
    m_bmpW = 0;
    m_bmpH = 0;
}

void MixerHud::PrepareBackground()
{
    ReleaseBackground();
    if (!m_memDC || m_bmpW <= 0 || m_bmpH <= 0) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = m_bmpW;
    bmi.bmiHeader.biHeight = -m_bmpH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(nullptr);
    m_bgDC = CreateCompatibleDC(screen);
    void* bits = nullptr;
    m_bgBmp = CreateDIBSection(m_bgDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!m_bgDC || !m_bgBmp || !bits)
    {
        ReleaseBackground();
        return;
    }
    m_bgOld = reinterpret_cast<HBITMAP>(SelectObject(m_bgDC, m_bgBmp));

    Graphics g(m_bgDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetCompositingMode(CompositingModeSourceCopy);
    g.Clear(Color(0, 0, 0, 0));
    g.SetCompositingMode(CompositingModeSourceOver);

    const RectF card(Px(kShadow), Px(kShadow), Px(kCardW), Px(kCardH));
    const float radius = Px(kCardRadius);

    // Soft, layered drop shadow. Each pass is very faint so the stack reads as
    // one smooth halo instead of visible rings. Rendered once, not per frame.
    const BYTE shadowAlpha = m_dark ? 10 : 6;
    for (int i = 7; i >= 1; --i)
    {
        const float spread = Px(static_cast<float>(i) * 1.5f);
        RectF shadow(card.X - spread, card.Y - spread + Px(3.0f),
                     card.Width + spread * 2.0f, card.Height + spread * 2.0f);
        FillRound(g, shadow, radius + spread, Color(shadowAlpha, 0, 0, 0));
    }

    auto cardPath = RoundRectPath(card, radius);
    const Color surfaceTop = m_dark ? Color(246, 0x22, 0x22, 0x22) : Color(252, 0xFF, 0xFF, 0xFF);
    const Color surfaceBottom = m_dark ? Color(238, 0x0D, 0x0D, 0x0D) : Color(248, 0xF0, 0xF0, 0xF0);
    LinearGradientBrush surface(PointF(card.X, card.Y), PointF(card.X, card.GetBottom()),
                                surfaceTop, surfaceBottom);
    g.FillPath(&surface, cardPath.get());
    StrokeRound(g, card, radius,
                m_dark ? Color(96, 0x4A, 0x4A, 0x4A) : Color(140, 0xC8, 0xC8, 0xC8), 1.0f);

    Pen shine(m_dark ? Color(24, 255, 255, 255) : Color(120, 255, 255, 255), 1.0f);
    g.DrawLine(&shine, card.X + Px(18.0f), card.Y + 1.0f,
               card.GetRight() - Px(18.0f), card.Y + 1.0f);

    m_bgReady = true;
}

void MixerHud::ReleaseBackground()
{
    if (m_bgDC && m_bgOld)
        SelectObject(m_bgDC, m_bgOld);
    if (m_bgBmp)
        DeleteObject(m_bgBmp);
    if (m_bgDC)
        DeleteDC(m_bgDC);
    m_bgDC = nullptr;
    m_bgBmp = nullptr;
    m_bgOld = nullptr;
    m_bgReady = false;
}

void MixerHud::CreateFonts()
{
    const float s = Scale();
    const Fonts::Family& family = Fonts::UI();
    auto make = [s](const std::wstring& familyName, float size, INT style)
    {
        return std::make_unique<Font>(familyName.c_str(), size * s, style, UnitPixel);
    };

    // Airy display numerals with a semibold name and a small caption give the
    // card a quieter, more minimal hierarchy than the old all-semibold look.
    m_fontName = make(family.textSemibold, 14.5f, FontStyleRegular);
    m_fontPercent = make(family.displayLight, 32.0f, FontStyleRegular);
    m_fontHint = make(family.caption, 10.5f, FontStyleRegular);
}

void MixerHud::Layout()
{
    const float x = kShadow;
    const float y = kShadow;

    m_nameRect = RectF(x + 20.0f, y + 12.0f, 186.0f, 22.0f);
    m_indexRect = RectF(x + kCardW - 118.0f, y + 14.0f, 98.0f, 18.0f);
    m_percentRect = RectF(x + 20.0f, y + 34.0f, 94.0f, 46.0f);
    m_trackRect = RectF(x + 118.0f, y + 55.0f, 182.0f, 6.0f);
    m_hintRect = RectF(x + 20.0f, y + 94.0f, kCardW - 40.0f, 16.0f);
}

void MixerHud::Render()
{
    if (!m_memDC || !m_bits) return;
    if (!m_bgReady) PrepareBackground();
    if (!m_bgReady) return;

    // The card artwork is a cached bitmap; a frame only copies it and draws
    // the moving parts. Fading uses one constant alpha for the whole window,
    // so the expensive shadow/gradient never has to be re-rendered.
    BitBlt(m_memDC, 0, 0, m_bmpW, m_bmpH, m_bgDC, 0, 0, SRCCOPY);

    Graphics g(m_memDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);

    const RectF card(Px(kShadow), Px(kShadow), Px(kCardW), Px(kCardH));

    auto R = [this](const RectF& r)
    {
        return RectF(Px(r.X), Px(r.Y), Px(r.Width), Px(r.Height));
    };

    const Color fg = m_dark ? Hex(0xF2F2F2) : Hex(0x141414);
    const Color dim = m_dark ? Hex(0x9A9A9A) : Hex(0x5A5A5A);
    const Color trackColor = m_dark ? Hex(0x3A3A3A) : Hex(0xD8D8D8);

    const HudTarget* active = ActiveTarget();
    if (!active) return;

    DrawStr(g, active->name, R(m_nameRect), m_fontName.get(), fg, StringAlignmentNear);
    DrawStr(g, std::to_wstring(m_index + 1) + L" / " + std::to_wstring(m_targets.size()),
            R(m_indexRect), m_fontHint.get(), dim, StringAlignmentFar);

    const int shown = static_cast<int>(std::lround(std::clamp(m_displayPercent, 0.0f, 100.0f)));
    DrawStr(g, std::to_wstring(shown) + L"%", R(m_percentRect), m_fontPercent.get(),
            fg, StringAlignmentNear);

    const RectF track = R(m_trackRect);
    FillRound(g, track, track.Height * 0.5f, trackColor);
    const float fillW = track.Width * (std::clamp(m_displayPercent, 0.0f, 100.0f) / 100.0f);
    if (fillW > 0.5f)
        FillRound(g, RectF(track.X, track.Y, fillW, track.Height), track.Height * 0.5f, fg);

    const float kx = track.X + fillW;
    const float ky = track.Y + track.Height * 0.5f;
    const float kr = Px(6.0f);
    SolidBrush knobShadow(Color(m_dark ? 78 : 26, 0, 0, 0));
    g.FillEllipse(&knobShadow, kx - kr, ky - kr + 1.5f, kr * 2.0f, kr * 2.0f);
    SolidBrush knob(fg);
    g.FillEllipse(&knob, kx - kr, ky - kr, kr * 2.0f, kr * 2.0f);

    // Page dots: one per mixer target.
    const int dotCount = static_cast<int>(m_targets.size());
    if (dotCount > 1 && dotCount <= 12)
    {
        for (int i = 0; i < dotCount; ++i)
        {
            const float cx = card.X + Px(20.0f) + static_cast<float>(i) * Px(14.0f);
            const float cy = card.Y + Px(120.0f);
            const bool on = (i == m_index);
            const float r = on ? Px(3.2f) : Px(2.2f);
            SolidBrush dot(on ? fg : Fade(dim, 0.75f));
            g.FillEllipse(&dot, cx - r, cy - r, r * 2.0f, r * 2.0f);
        }
    }

    const bool many = m_targets.size() > 1;
    if (m_profilesEnabled)
    {
        std::wstring profileLabel = L"Profile: ";
        if (m_profiles.empty() || m_profileIndex < 0 || m_profileIndex >= static_cast<int>(m_profiles.size()))
            profileLabel += L"Custom";
        else
            profileLabel += m_profiles[static_cast<size_t>(m_profileIndex)];
        // Show profile on the hint line's top area; controls on the hint line.
        DrawStr(g, profileLabel,
                R(RectF(m_hintRect.X, m_hintRect.Y - 16.0f, m_hintRect.Width, 14.0f)),
                m_fontHint.get(), dim, StringAlignmentNear);
        const wchar_t* hint = m_profiles.empty()
            ? (many ? L"Swipe to adjust  \u2022  Scroll/arrows: device" : L"Swipe to adjust")
            : (many ? L"Swipe adjust  \u2022  Scroll: device  \u2022  Click/Shift: profile"
                    : L"Swipe to adjust  \u2022  Click/Shift: profile");
        DrawStr(g, hint, R(m_hintRect), m_fontHint.get(), dim, StringAlignmentNear);
    }
    else
    {
        DrawStr(g, many ? L"Swipe to adjust  \u2022  Scroll or arrows to switch" : L"Swipe to adjust",
                R(m_hintRect), m_fontHint.get(), dim, StringAlignmentNear);
    }

    RECT wr{};
    GetWindowRect(m_hwnd, &wr);
    POINT dst{ wr.left, wr.top };
    SIZE size{ m_bmpW, m_bmpH };
    POINT src{ 0, 0 };
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = static_cast<BYTE>(std::lround(
        std::clamp(EaseInOut(m_alpha), 0.0f, 1.0f) * 255.0f));
    blend.AlphaFormat = AC_SRC_ALPHA;
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(m_hwnd, screen, &dst, &size, m_memDC, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

void MixerHud::PositionWindow()
{
    if (!m_hwnd) return;

    const UINT dpi = GetDpiForWindow(m_hwnd);
    if (dpi && dpi != m_dpi)
    {
        m_dpi = dpi;
        CreateFonts();
        Layout();
        PrepareSurface();
    }

    int w = std::max(1, static_cast<int>(std::lround(Px(kCardW + kShadow * 2.0f))));
    int h = std::max(1, static_cast<int>(std::lround(Px(kCardH + kShadow * 2.0f))));
    POINT pos = CornerPosition();
    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE);

    // Moving between monitors with different scaling changes the DPI; resize
    // once more so the card keeps its logical size.
    const UINT movedDpi = GetDpiForWindow(m_hwnd);
    if (movedDpi && movedDpi != m_dpi)
    {
        m_dpi = movedDpi;
        CreateFonts();
        Layout();
        PrepareSurface();
        w = std::max(1, static_cast<int>(std::lround(Px(kCardW + kShadow * 2.0f))));
        h = std::max(1, static_cast<int>(std::lround(Px(kCardH + kShadow * 2.0f))));
        pos = CornerPosition();
        SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE);
    }

    if (m_visible) ParkPointer();
}

POINT MixerHud::CornerPosition() const
{
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);

    const int w = std::max(1, static_cast<int>(std::lround(Px(kCardW + kShadow * 2.0f))));
    const int h = std::max(1, static_cast<int>(std::lround(Px(kCardH + kShadow * 2.0f))));
    const int gap = static_cast<int>(std::lround(Px(12.0f)));

    int x = info.rcWork.left + gap;
    int y = info.rcWork.top + gap;
    switch (m_corner)
    {
    case 1: x = info.rcWork.right - gap - w; y = info.rcWork.top + gap; break;
    case 2: x = info.rcWork.left + gap; y = info.rcWork.bottom - gap - h; break;
    case 3: x = info.rcWork.right - gap - w; y = info.rcWork.bottom - gap - h; break;
    default: break;
    }
    return POINT{ x, y };
}

void MixerHud::InstallHooks()
{
    s_instance = this;
    if (!m_keyboardHook)
        m_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, &MixerHud::KeyboardProc,
                                           GetModuleHandleW(nullptr), 0);
    if (!m_mouseHook)
        m_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, &MixerHud::MouseProc,
                                        GetModuleHandleW(nullptr), 0);
}

void MixerHud::RemoveHooks()
{
    if (m_keyboardHook)
    {
        UnhookWindowsHookEx(m_keyboardHook);
        m_keyboardHook = nullptr;
    }
    if (m_mouseHook)
    {
        UnhookWindowsHookEx(m_mouseHook);
        m_mouseHook = nullptr;
    }
}

void MixerHud::HidePointer()
{
    if (m_pointerHidden) return;
    int guard = 0;
    while (ShowCursor(FALSE) >= 0 && ++guard < 32) {}
    m_pointerHidden = true;
}

void MixerHud::ShowPointer()
{
    if (!m_pointerHidden) return;
    int guard = 0;
    while (ShowCursor(TRUE) < 0 && ++guard < 32) {}
    m_pointerHidden = false;
}

void MixerHud::ParkPointer()
{
    if (!m_hwnd) return;
    RECT wr{};
    if (!GetWindowRect(m_hwnd, &wr)) return;
    m_parkPoint = POINT{ (wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2 };
    SetCursorPos(m_parkPoint.x, m_parkPoint.y);
    m_pointerParked = true;
}

void MixerHud::RestorePointer()
{
    if (!m_pointerParked) return;
    m_pointerParked = false;
    SetCursorPos(m_restorePoint.x, m_restorePoint.y);
}

void MixerHud::ClearBlockedKeys()
{
    ZeroMemory(m_blockedKeys, sizeof(m_blockedKeys));
}

void MixerHud::EnsureTimer()
{
    if (!m_hwnd || m_timerRunning) return;
    m_lastTick = GetTickCount64();
    if (SetTimer(m_hwnd, kAnimTimerId, 16, nullptr))
        m_timerRunning = true;
}

void MixerHud::StopTimer()
{
    if (m_hwnd && m_timerRunning)
        KillTimer(m_hwnd, kAnimTimerId);
    m_timerRunning = false;
}

void MixerHud::OnAnimTick()
{
    if (!m_hwnd) return;

    const ULONGLONG now = GetTickCount64();
    float dt = static_cast<float>(now - m_lastTick) / 1000.0f;
    m_lastTick = now;
    dt = std::clamp(dt, 0.0f, 0.1f);

    const float target = m_hiding ? 0.0f : 1.0f;
    const float step = dt / kFadeSeconds;
    if (m_alpha < target) m_alpha = std::min(target, m_alpha + step);
    else if (m_alpha > target) m_alpha = std::max(target, m_alpha - step);

    const bool fading = std::fabs(m_alpha - target) > 0.001f;
    if (fading || m_frameDirty)
    {
        Render();
        m_frameDirty = false;
    }

    if (m_hiding && m_alpha <= 0.001f)
    {
        FinalizeHide();
        return;
    }

    if (!m_hiding && !fading && !m_frameDirty)
        StopTimer();
}

void MixerHud::FinalizeHide()
{
    StopTimer();
    ShowPointer();
    RestorePointer();
    ClearBlockedKeys();
    if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE);
    m_alpha = 0.0f;
    m_hiding = false;
    m_visible = false;
    m_frameDirty = false;
    if (const HudTarget* active = ActiveTarget())
        m_displayPercent = static_cast<float>(std::clamp(active->percent, 0, 100));
    ResetSwipe();
}

void MixerHud::ResetSwipe()
{
    if (const HudTarget* active = ActiveTarget())
        m_swipeStart = static_cast<float>(std::clamp(active->percent, 0, 100));
    else
        m_swipeStart = 100.0f;
    m_swipeAccum = 0.0f;
}

void MixerHud::SelectIndex(int index)
{
    if (m_targets.empty()) return;
    m_index = ClampIndex(index);
    if (const HudTarget* active = ActiveTarget())
        m_displayPercent = static_cast<float>(std::clamp(active->percent, 0, 100));
    ResetSwipe();
    m_frameDirty = true;
    EnsureTimer();
}

void MixerHud::CycleTarget(int delta)
{
    if (m_targets.size() < 2) return;
    SelectIndex(m_index + delta);
}

void MixerHud::AdjustVolume(int delta)
{
    const HudTarget* active = ActiveTarget();
    if (!active) return;
    SetActiveVolume(active->percent + delta);
}

void MixerHud::SetActiveVolume(int percent)
{
    if (m_targets.empty()) return;
    const int value = std::clamp(percent, 0, 100);
    HudTarget& active = m_targets[static_cast<size_t>(m_index)];
    if (active.percent == value)
    {
        m_frameDirty = true;
        EnsureTimer();
        return;
    }

    active.percent = value;
    // Track the finger exactly: no easing here, so the thumb never trails the
    // input. The fade still eases; the slider itself stays 1:1.
    m_displayPercent = static_cast<float>(value);
    const std::wstring id = active.id;
    m_frameDirty = true;
    EnsureTimer();
    if (m_onVolume) m_onVolume(id, value);
}

bool MixerHud::HandleKey(WPARAM vk)
{
    switch (vk)
    {
    case VK_UP:    AdjustVolume(m_inverted ? -4 : 4); return true;
    case VK_DOWN:  AdjustVolume(m_inverted ? 4 : -4); return true;
    case VK_LEFT:  CycleTarget(m_inverted ? 1 : -1); return true;
    case VK_RIGHT: CycleTarget(m_inverted ? -1 : 1); return true;
    case VK_ESCAPE: Hide(); return true;
    default: return false;
    }
}

bool MixerHud::HandleMouse(UINT msg, const MSLLHOOKSTRUCT& info)
{
    if (!m_visible) return false;

    switch (msg)
    {
    case WM_MOUSEMOVE:
        SwipeTo(info.pt.x);
        if (m_pointerParked)
            SetCursorPos(m_parkPoint.x, m_parkPoint.y);
        return true;

    case WM_LBUTTONDOWN:
        if (m_profilesEnabled && !m_profiles.empty() && m_onProfileCycle)
            m_onProfileCycle(-1);
        return true;

    case WM_RBUTTONDOWN:
        if (m_profilesEnabled && !m_profiles.empty() && m_onProfileCycle)
            m_onProfileCycle(1);
        else
            Hide();
        return true;

    case WM_MOUSEWHEEL:
    {
        const short delta = static_cast<short>(HIWORD(info.mouseData));
        CycleTarget(delta > 0 ? -1 : 1);
        return true;
    }

    case WM_MOUSEHWHEEL:
    {
        const short delta = static_cast<short>(HIWORD(info.mouseData));
        CycleTarget(delta > 0 ? 1 : -1);
        return true;
    }

    default:
        // Modal: every button event is swallowed while the mixer is up.
        return true;
    }
}

void MixerHud::SwipeTo(int screenX)
{
    if (!m_pointerParked || m_targets.empty()) return;
    const float trackPx = Px(m_trackRect.Width);
    if (trackPx <= 1.0f) return;

    const float dx = static_cast<float>(screenX - m_parkPoint.x);
    if (dx == 0.0f) return;

    const float pxPerPercent = trackPx / 100.0f;
    m_swipeAccum += dx;
    m_swipeAccum = std::clamp(m_swipeAccum,
                              -m_swipeStart * pxPerPercent,
                              (100.0f - m_swipeStart) * pxPerPercent);

    const int value = static_cast<int>(std::lround(m_swipeStart + m_swipeAccum / pxPerPercent));
    SetActiveVolume(value);
}

const HudTarget* MixerHud::ActiveTarget() const
{
    if (m_targets.empty()) return nullptr;
    return &m_targets[static_cast<size_t>(ClampIndex(m_index))];
}

int MixerHud::ClampIndex(int index) const
{
    const int count = static_cast<int>(m_targets.size());
    if (count <= 0) return 0;
    index %= count;
    if (index < 0) index += count;
    return index;
}

float MixerHud::Scale() const { return static_cast<float>(m_dpi) / 96.0f; }
float MixerHud::Px(float logical) const { return logical * Scale(); }

LRESULT CALLBACK MixerHud::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    MixerHud* self = reinterpret_cast<MixerHud*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
    {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MixerHud*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg)
    {
    case WM_TIMER:
        if (wParam == kAnimTimerId)
        {
            self->OnAnimTick();
            return 0;
        }
        break;
    case WM_SETCURSOR:
        if (self->m_visible)
        {
            SetCursor(nullptr);
            return TRUE;
        }
        break;
    case WM_DPICHANGED:
    {
        self->m_dpi = HIWORD(wParam);
        if (!self->m_dpi) self->m_dpi = 96;
        self->CreateFonts();
        self->PositionWindow();
        self->Layout();
        self->PrepareSurface();
        self->m_frameDirty = true;
        self->EnsureTimer();
        self->Render();
        return 0;
    }
    case WM_DESTROY:
        self->RemoveHooks();
        self->StopTimer();
        self->ShowPointer();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK MixerHud::KeyboardProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && s_instance && s_instance->m_visible)
    {
        MixerHud* self = s_instance;
        const auto* info = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        const DWORD vk = info->vkCode;
        const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);

        // The hold shortcut and modifier keys always flow through: the user
        // must be able to release the shortcut, and swallowing a modifier
        // would leave it stuck for every other app afterwards.
        if (vk == self->m_holdVk || IsPassThroughKey(vk))
        {
            // Shift cycles to next profile (HUD-only convenience). Pass the key
            // through so modifier state never sticks in other apps.
            static bool s_shiftConsumed = false;
            if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT)
            {
                if (!isDown) s_shiftConsumed = false;
                else if (!s_shiftConsumed &&
                         self->m_profilesEnabled && !self->m_profiles.empty() && self->m_onProfileCycle)
                {
                    s_shiftConsumed = true;
                    self->m_onProfileCycle(1);
                }
            }
            return CallNextHookEx(nullptr, code, wParam, lParam);
        }

        if (isDown)
        {
            // Modal: the mixer eats every key. Remember which downs we ate so
            // the matching ups are eaten too, instead of leaking a key-up.
            if (vk < 256) self->m_blockedKeys[vk] = true;
            self->HandleKey(vk);
            return 1;
        }

        if (vk < 256 && self->m_blockedKeys[vk])
        {
            self->m_blockedKeys[vk] = false;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

LRESULT CALLBACK MixerHud::MouseProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && s_instance && s_instance->m_visible)
    {
        MixerHud* self = s_instance;
        const auto* info = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
        self->HandleMouse(static_cast<UINT>(wParam), *info);

        // Movement is consumed too: the pointer is parked, so the physical
        // motion is converted into swipe distance instead of cursor travel.
        return 1;
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}
