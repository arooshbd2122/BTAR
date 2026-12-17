#include "AppShared.h"
#include "MainWindow.h"
#include "Fonts.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace Gdiplus;

#define IDI_APPICON 101
#define WM_APP_INVOKE (WM_APP + 1)

namespace
{
    constexpr float kMargin = 20.0f;
    constexpr float kRowH = 46.0f;
    constexpr float kRowStep = 50.0f;
    constexpr float kDeviceSliderStep = 38.0f;

    // Stable ids for hover fades and tooltip targets. Settings controls live
    // at 10+, indexed groups at 100/200/400/600.
    enum ControlId : int
    {
        CtlNone = 0,
        CtlPrimary = 1,
        CtlRefresh = 2,
        CtlSettingsButton = 3,
        CtlVolume = 10,
        CtlAutoVolume = 11,
        CtlTheme = 15,
        CtlAlwaysOnTop = 16,
        CtlAutoReconnect = 17,
        CtlStartup = 18,
        CtlVolumeValue = 19,
        CtlOverrideMedia = 20,
        CtlMixerCorner = 21,
        CtlMixerInvert = 22,
        CtlNotifyConnect = 23,
        CtlNotifyVolume = 24,
        CtlNotifyMute = 25,
        CtlNotifyLimit = 26,
        CtlSettingsExport = 27,
        CtlSettingsImport = 28,
        CtlProfilesEnabled = 30,
        CtlProfilePill = 31,
        CtlProfileAdd = 32,
        CtlProfileEdit = 33,
        CtlProfileDelete = 34,
        CtlSystemAudioEnabled = 35,
        CtlSystemVolume = 36,
        CtlSystemVolumeValue = 37,
        CtlThemeOption = 100,
        CtlProfileOption = 150,
        CtlHotkey = 200,
        CtlDeviceRow = 400,
        CtlDeviceVolume = 600,
        CtlDeviceVolumeValue = 700
    };

    int TooltipGroupFor(int id)
    {
        if (id == CtlVolume || id == CtlVolumeValue) return CtlVolume;
        if (id == CtlSystemVolume || id == CtlSystemVolumeValue) return CtlSystemVolume;
        if (id >= CtlDeviceVolume && id < CtlDeviceVolume + 64) return CtlDeviceVolume;
        if (id >= CtlDeviceVolumeValue && id < CtlDeviceVolumeValue + 64) return CtlDeviceVolumeValue;
        if (id == CtlTheme || (id >= CtlThemeOption && id < CtlThemeOption + 3)) return CtlTheme;
        if (id == CtlProfilePill || (id >= CtlProfileOption && id < CtlProfileOption + 200)) return CtlProfilePill;
        if (id >= CtlHotkey && id < CtlHotkey + 64) return CtlHotkey;
        if (id >= CtlVolume) return id;
        return CtlNone;
    }

    bool IsHandControl(int id)
    {
        return id != CtlNone;
    }

    Color Fade(const Color& c, float alpha)
    {
        const float a = std::clamp(alpha, 0.0f, 1.0f) * (c.GetA() / 255.0f);
        return Color(static_cast<BYTE>(std::lround(a * 255.0f)), c.GetR(), c.GetG(), c.GetB());
    }

    Color Blend(const Color& a, const Color& b, float t)
    {
        t = std::clamp(t, 0.0f, 1.0f);
        auto mix = [t](BYTE x, BYTE y) -> BYTE
        {
            return static_cast<BYTE>(std::lround(x + (y - x) * t));
        };
        return Color(mix(a.GetA(), b.GetA()), mix(a.GetR(), b.GetR()),
                     mix(a.GetG(), b.GetG()), mix(a.GetB(), b.GetB()));
    }

    float EaseOutCubic(float t)
    {
        t = std::clamp(t, 0.0f, 1.0f);
        const float inv = 1.0f - t;
        return 1.0f - inv * inv * inv;
    }

    Color Hex(DWORD rgb, BYTE a = 255)
    {
        return Color(a, static_cast<BYTE>((rgb >> 16) & 0xFF),
                        static_cast<BYTE>((rgb >> 8) & 0xFF),
                        static_cast<BYTE>(rgb & 0xFF));
    }

    MainWindow::Theme LightTheme()
    {
        // Premium monochrome (light)
        MainWindow::Theme t;
        t.dark = false;
        t.bg = Hex(0xF2F2F2);        // Pearl White
        t.bg2 = Hex(0xEBEBEB);
        t.surface = Hex(0xFCFCFC);
        t.surfaceAlt = Hex(0xF5F5F5);
        t.surfaceHover = Hex(0xECECEC);
        t.border = Hex(0xD6D6D6);    // Platinum
        t.borderSoft = Hex(0xE1E1E1);
        t.text = Hex(0x141414);      // Carbon
        t.textDim = Hex(0x555555);   // Slate Grey
        t.accent = Hex(0x141414);    // Carbon
        t.accentText = Hex(0xF2F2F2);
        t.danger = Hex(0x141414);
        t.good = Hex(0x141414);
        t.warn = Hex(0x555555);
        t.track = Hex(0xD6D6D6);
        t.shadow = Color(18, 0, 0, 0);
        return t;
    }

    MainWindow::Theme DarkTheme()
    {
        // Premium monochrome (dark)
        MainWindow::Theme t;
        t.dark = true;
        t.bg = Hex(0x080808);        // Obsidian
        t.bg2 = Hex(0x111111);
        t.surface = Hex(0x141414);   // Carbon
        t.surfaceAlt = Hex(0x1C1C1C); // Charcoal
        t.surfaceHover = Hex(0x242424);
        t.border = Hex(0x383838);    // Graphite
        t.borderSoft = Hex(0x292929); // Gunmetal
        t.text = Hex(0xF2F2F2);      // Pearl White
        t.textDim = Hex(0xB0B0B0);   // Silver
        t.accent = Hex(0xF2F2F2);
        t.accentText = Hex(0x141414);
        t.danger = Hex(0xF2F2F2);
        t.good = Hex(0xF2F2F2);
        t.warn = Hex(0xB0B0B0);
        t.track = Hex(0x383838);
        t.shadow = Color(80, 0, 0, 0);
        return t;
    }

    bool SystemUsesLightTheme()
    {
        DWORD value = 1;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER,
                         L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
        {
            return value != 0;
        }
        return true;
    }

    const wchar_t* ThemeModeName(int mode)
    {
        switch (mode)
        {
        case 1: return L"Light";
        case 2: return L"Dark";
        default: return L"System";
        }
    }

    const wchar_t* CornerName(int corner)
    {
        switch (corner)
        {
        case 0: return L"Top left";
        case 1: return L"Top right";
        case 2: return L"Bottom left";
        default: return L"Bottom right";
        }
    }

    struct FontSpec { const wchar_t* family; float size; INT style; };
    std::unique_ptr<Font> MakeFont(const FontSpec& spec, float dpi)
    {
        return std::make_unique<Font>(spec.family, spec.size * dpi / 96.0f, spec.style, UnitPixel);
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
                  StringAlignment v = StringAlignmentNear, bool wrap = false)
    {
        if (text.empty() || !font) return;
        StringFormat fmt;
        fmt.SetAlignment(h);
        fmt.SetLineAlignment(v);
        if (!wrap) fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush brush(color);
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), font, rect, &fmt, &brush);
    }

    void DrawCornerGlyph(Graphics& g, const RectF& box, int corner, const Color& color)
    {
        StrokeRound(g, box, 4.0f, color, 1.0f);
        const float dot = box.Width * 0.28f;
        const float inset = 3.5f;
        const bool right = (corner == 1 || corner == 3);
        const bool bottom = (corner >= 2);
        const float x = right ? box.GetRight() - inset - dot : box.X + inset;
        const float y = bottom ? box.GetBottom() - inset - dot : box.Y + inset;
        SolidBrush brush(color);
        g.FillEllipse(&brush, x, y, dot, dot);
    }

    void DrawRing(Graphics& g, float cx, float cy, float radius, const Color& color, float width)
    {
        Pen pen(color, width);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawEllipse(&pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
    }

    void DrawSpinnerArc(Graphics& g, float cx, float cy, float radius, const Color& color,
                        float time, float alpha)
    {
        Pen track(Fade(color, alpha * 0.16f), 1.4f);
        g.DrawEllipse(&track, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);

        Pen pen(Fade(color, alpha), 1.8f);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        const float start = std::fmod(time * 300.0f, 360.0f);
        g.DrawArc(&pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, start, 270.0f);
    }

    const wchar_t* StatusLabel(StatusKind kind)
    {
        switch (kind)
        {
        case StatusKind::Scanning:   return L"Scanning";
        case StatusKind::Connecting: return L"Connecting";
        case StatusKind::Connected:  return L"Connected";
        case StatusKind::Error:      return L"Error";
        default:                     return L"Ready";
        }
    }
}

MainWindow::~MainWindow()
{
    if (m_memDC)
    {
        if (m_memOldBmp) SelectObject(m_memDC, m_memOldBmp);
        DeleteDC(m_memDC);
    }
    if (m_memBmp) DeleteObject(m_memBmp);
    if (m_iconLarge && m_ownIconLarge) DestroyIcon(m_iconLarge);
    if (m_iconSmall && m_ownIconSmall) DestroyIcon(m_iconSmall);

    m_iconSettings.reset();
    m_iconClose.reset();
    m_iconBluetooth.reset();
    m_iconRefresh.reset();
    m_iconPower.reset();
    m_iconVolume.reset();
    m_iconKeyboard.reset();
    m_iconChevron.reset();
    m_iconCheck.reset();
    m_iconBell.reset();
    for (IStream* stream : m_iconStreams)
        if (stream) stream->Release();
    m_iconStreams.clear();
}

bool MainWindow::Create(HINSTANCE hInstance, int nCmdShow)
{
    m_hinst = hInstance;
    RefreshSystemTheme();

    const UINT dpi = GetDpiForSystem();
    // Fixed-size window (resize/maximize disabled for now).
    const DWORD style = WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX;
    RECT def{0, 0,
             static_cast<LONG>(std::lround(480.0f * dpi / 96.0f)),
             static_cast<LONG>(std::lround(620.0f * dpi / 96.0f))};
    AdjustWindowRectExForDpi(&def, style, FALSE, 0, dpi);
    m_defaultW = def.right - def.left;
    m_defaultH = def.bottom - def.top;
    m_minW = m_defaultW;
    m_minH = m_defaultH;
    m_fixedW = m_defaultW;
    m_fixedH = m_defaultH;

    m_iconLarge = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
    m_iconSmall = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    m_ownIconLarge = m_iconLarge != nullptr;
    m_ownIconSmall = m_iconSmall != nullptr;
    if (!m_iconLarge) m_iconLarge = LoadIconW(nullptr, IDI_APPLICATION);
    if (!m_iconSmall) m_iconSmall = m_iconLarge;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = &MainWindow::WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = m_iconLarge;
    wc.hIconSm = m_iconSmall;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = ClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    m_hwnd = CreateWindowExW(0, ClassName, APP_NAME, style,
                             CW_USEDEFAULT, CW_USEDEFAULT,
                             m_fixedW, m_fixedH,
                             nullptr, nullptr, hInstance, this);
    if (!m_hwnd) return false;

    m_dpi = GetDpiForWindow(m_hwnd);
    CreateFonts();
    LoadIcons();
    ApplyTheme();
    ShowWindow(m_hwnd, nCmdShow);
    UpdateWindow(m_hwnd);
    SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    if (nCmdShow != SW_HIDE)
        SetFocus(m_hwnd);
    return true;
}

MainWindow::Post MainWindow::GetPost()
{
    HWND hwnd = m_hwnd;
    return [hwnd](std::function<void()> fn)
    {
        auto* payload = new std::function<void()>(std::move(fn));
        if (!PostMessageW(hwnd, WM_APP_INVOKE, 0, reinterpret_cast<LPARAM>(payload)))
            delete payload;
    };
}

void MainWindow::ShowFromTray()
{
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_SHOW);
    ShowWindow(m_hwnd, SW_RESTORE);
    SetForegroundWindow(m_hwnd);
    SetFocus(m_hwnd);
    Invalidate();
    if (m_onShown) m_onShown();
}

void MainWindow::RefreshSystemTheme()
{
    const bool light = (m_themeMode == 1) || (m_themeMode == 0 && SystemUsesLightTheme());
    m_theme = light ? LightTheme() : DarkTheme();
}

void MainWindow::ApplyTheme()
{
    if (!m_hwnd) return;
    BOOL dark = m_theme.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(m_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    COLORREF caption = m_theme.dark ? RGB(0x14, 0x14, 0x14) : RGB(0xF2, 0xF2, 0xF2);
    DwmSetWindowAttribute(m_hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    COLORREF border = m_theme.dark ? RGB(0x29, 0x29, 0x29) : RGB(0xD6, 0xD6, 0xD6);
    DwmSetWindowAttribute(m_hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    int corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(m_hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    if (m_onThemeChanged) m_onThemeChanged(m_theme.dark);
    Invalidate();
}

void MainWindow::SetDevices(std::vector<DeviceRow> devices)
{
    std::unordered_map<std::wstring, float> appear;
    appear.reserve(devices.size());
    bool added = false;
    for (const auto& device : devices)
    {
        auto it = m_rowAppear.find(device.id);
        if (it != m_rowAppear.end()) appear[device.id] = it->second;
        else { appear[device.id] = 0.0f; added = true; }
    }
    m_rowAppear.swap(appear);

    std::wstring previous = m_selectedId.value_or(L"");
    m_devices = std::move(devices);
    m_selectedId.reset();
    if (!previous.empty())
    {
        for (const auto& d : m_devices)
            if (d.id == previous) { m_selectedId = d.id; break; }
    }
    if (!m_selectedId && !m_devices.empty()) m_selectedId = m_devices.front().id;
    m_scroll = std::clamp(m_scroll, 0, MaxScroll());
    EnsureSelectionVisible();
    if (added || std::fabs(m_scrollDisplay - static_cast<float>(m_scroll)) > 0.5f) EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetStatus(StatusKind kind, const std::wstring& message)
{
    const bool changed = (kind != m_statusKind) || (message != m_statusText);
    m_statusKind = kind;
    m_statusText = message;
    if (changed)
    {
        m_statusFade = 0.0f;
        EnsureAnimTimer();
    }

    // Copy errors to clipboard so users can paste them for debugging.
    if (kind == StatusKind::Error && !message.empty() && OpenClipboard(m_hwnd))
    {
        EmptyClipboard();
        const size_t bytes = (message.size() + 1) * sizeof(wchar_t);
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (mem)
        {
            void* p = GlobalLock(mem);
            if (p)
            {
                memcpy(p, message.c_str(), bytes);
                GlobalUnlock(mem);
                SetClipboardData(CF_UNICODETEXT, mem);
                mem = nullptr;
            }
            if (mem) GlobalFree(mem);
        }
        CloseClipboard();
    }

    Invalidate();
}

void MainWindow::SetScanning(bool scanning)
{
    if (m_scanning == scanning) return;
    m_scanning = scanning;
    if (scanning) EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetHint(const std::wstring& text) { m_hint = text; Invalidate(); }

void MainWindow::SetVolumePercent(int percent)
{
    const int v = std::clamp(percent, 0, 100);
    if (m_volume == v) return;
    m_volume = v;
    if (v > 0)
    {
        m_volumePrevious = v;
        m_volumeMuted = false;
    }
    else
    {
        m_volumeMuted = true;
    }
    if (m_volumeRowRect.Width > 0) InvalidateArea(m_volumeRowRect); else Invalidate();
}

void MainWindow::ApplyVolumeInput(int percent)
{
    const int v = std::clamp(percent, 0, 100);
    if (v == m_volume)
    {
        m_volumeMuted = (v == 0);
        return;
    }

    m_volume = v;
    if (v > 0)
    {
        m_volumePrevious = v;
        m_volumeMuted = false;
    }
    else
    {
        m_volumeMuted = true;
    }

    if (m_onVolume) m_onVolume(m_volume);
    InvalidateArea(m_volumeRowRect);
}

void MainWindow::ToggleVolumeMute()
{
    if (m_volumeMuted || m_volume == 0)
        ApplyVolumeInput(m_volumePrevious > 0 ? m_volumePrevious : 100);
    else
    {
        m_volumePrevious = m_volume;
        ApplyVolumeInput(0);
    }
}

void MainWindow::SetAutoVolumeEnabled(bool enabled)
{
    if (m_autoVolume == enabled) return;
    m_autoVolume = enabled;
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetAlwaysOnTopEnabled(bool enabled)
{
    if (m_alwaysOnTop != enabled)
    {
        m_alwaysOnTop = enabled;
        EnsureAnimTimer();
    }
    if (m_hwnd)
        SetWindowPos(m_hwnd, m_alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Invalidate();
}

void MainWindow::SetThemeMode(int mode)
{
    m_themeMode = std::clamp(mode, 0, 2);
    RefreshSystemTheme();
    ApplyTheme();
}

void MainWindow::SetAutoReconnect(bool enabled)
{
    if (m_autoReconnect == enabled) return;
    m_autoReconnect = enabled;
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetLaunchOnStartup(bool enabled)
{
    if (m_launchOnStartup == enabled) return;
    m_launchOnStartup = enabled;
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetOverrideMediaKey(bool enabled)
{
    if (m_overrideMediaKey == enabled) return;
    m_overrideMediaKey = enabled;
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetMixerCorner(int corner)
{
    m_hudCorner = std::clamp(corner, 0, 3);
    Invalidate();
}

void MainWindow::SetMixerInvert(bool inverted)
{
    if (m_hudInvert == inverted) return;
    m_hudInvert = inverted;
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetNotificationPrefs(bool connect, bool volume, bool mute)
{
    m_notifyConnect = connect;
    m_notifyVolume = volume;
    m_notifyMute = mute;
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::SetNotificationLimit(int limit)
{
    m_notifyLimit = std::clamp(limit, 1, 5);
    Invalidate();
}

void MainWindow::SetProfilesEnabled(bool enabled)
{
    m_profilesEnabled = enabled;
    if (!m_profilesEnabled) m_profileOpen = false;
    m_layoutDirty = true;
    Invalidate();
}

void MainWindow::SetProfiles(std::vector<std::wstring> names, int selectedIndex)
{
    m_profileNames = std::move(names);
    m_profileSelected = (m_profileNames.empty() ? -1 : std::clamp(selectedIndex, -1, static_cast<int>(m_profileNames.size()) - 1));
    if (m_profileSelected >= static_cast<int>(m_profileNames.size())) m_profileSelected = m_profileNames.empty() ? -1 : 0;
    if (m_profileNames.empty()) m_profileOpen = false;
    m_layoutDirty = true;
    Invalidate();
}

void MainWindow::SetSystemAudioEnabled(bool enabled)
{
    m_systemAudioEnabled = enabled;
    m_layoutDirty = true;
    Invalidate();
}

void MainWindow::SetSystemVolumePercent(int percent)
{
    const int v = std::clamp(percent, 0, 100);
    if (m_systemVolume == v) return;
    m_systemVolume = v;
    if (v > 0) m_systemVolumePrevious = v;
    Invalidate();
}

void MainWindow::SetDeviceVolumePercent(const std::wstring& deviceId, int percent)
{
    for (auto& device : m_devices)
    {
        if (device.id != deviceId) continue;
        const int v = std::clamp(percent, 0, 100);
        if (v > 0) device.previousVolume = v;
        device.volume = v;
        Invalidate();
        return;
    }
}

void MainWindow::SetCallbacks(std::function<void(const std::wstring&)> onToggleDevice,
                              std::function<void()> onRefresh)
{
    m_onToggleDevice = std::move(onToggleDevice);
    m_onRefresh = std::move(onRefresh);
}

void MainWindow::SetOptionCallbacks(std::function<void(int)> onVolumePercent,
                                    std::function<void(bool)> onAutoVolume,
                                    std::function<void(bool)> onAlwaysOnTop,
                                    std::function<void(int)> onHotkeyRebind,
                                    std::function<void(int, UINT, UINT)> onHotkeyCaptured,
                                    std::function<void(int)> onThemeMode,
                                    std::function<void(bool)> onAutoReconnect,
                                    std::function<void(bool)> onLaunchOnStartup,
                                    std::function<void(bool)> onOverrideMedia,
                                    std::function<void(int)> onHudCorner,
                                    std::function<void(bool)> onHudInvert)
{
    m_onVolume = std::move(onVolumePercent);
    m_onAutoVolume = std::move(onAutoVolume);
    m_onTopmost = std::move(onAlwaysOnTop);
    m_onHotkeyRebind = std::move(onHotkeyRebind);
    m_onHotkeyCaptured = std::move(onHotkeyCaptured);
    m_onThemeMode = std::move(onThemeMode);
    m_onAutoReconnect = std::move(onAutoReconnect);
    m_onLaunchOnStartup = std::move(onLaunchOnStartup);
    m_onOverrideMedia = std::move(onOverrideMedia);
    m_onHudCorner = std::move(onHudCorner);
    m_onHudInvert = std::move(onHudInvert);
}

void MainWindow::SetHotkeys(std::vector<HotkeyRow> rows)
{
    m_hotkeys = std::move(rows);
    Invalidate();
}

void MainWindow::SetHotkeyCapture(int index, bool capturing)
{
    m_hotkeyCaptureIndex = capturing ? index : -1;
    Invalidate();
}

float MainWindow::Scale() const { return static_cast<float>(m_dpi) / 96.0f; }
float MainWindow::Px(float logical) const { return logical * Scale(); }
PointF MainWindow::ToLogical(int x, int y) const { const float s = Scale(); return PointF((float)x / s, (float)y / s); }
void MainWindow::Invalidate() { if (m_hwnd) ::InvalidateRect(m_hwnd, nullptr, FALSE); }
void MainWindow::InvalidateArea(const RectF& logical)
{
    if (!m_hwnd) return;
    const float s = Scale();
    RECT rc{
        static_cast<LONG>(std::floor(logical.X * s)) - 2,
        static_cast<LONG>(std::floor(logical.Y * s)) - 2,
        static_cast<LONG>(std::ceil((logical.X + logical.Width) * s)) + 2,
        static_cast<LONG>(std::ceil((logical.Y + logical.Height) * s)) + 2
    };
    ::InvalidateRect(m_hwnd, &rc, FALSE);
}

std::optional<size_t> MainWindow::SelectedIndex() const
{
    if (!m_selectedId) return std::nullopt;
    for (size_t i = 0; i < m_devices.size(); ++i)
        if (m_devices[i].id == *m_selectedId) return i;
    return std::nullopt;
}

const DeviceRow* MainWindow::SelectedDevice() const
{
    auto index = SelectedIndex();
    if (!index || *index >= m_devices.size()) return nullptr;
    return &m_devices[*index];
}

int MainWindow::ActiveCount() const
{
    int count = 0;
    for (const auto& d : m_devices)
        if (ConnStateActive(d.state)) ++count;
    return count;
}

int MainWindow::ConnectedCount() const
{
    int count = 0;
    for (const auto& d : m_devices)
        if (ConnStateStreaming(d.state)) ++count;
    return count;
}

bool MainWindow::PrimaryEnabled() const
{
    const DeviceRow* selected = SelectedDevice();
    if (!selected) return false;
    if (selected->state == ConnState::Connecting) return true;
    if (ConnStateActive(selected->state)) return true;
    return !m_scanning;
}
bool MainWindow::RefreshEnabled() const { return !m_scanning; }

int MainWindow::MaxScroll() const
{
    const int visible = static_cast<int>(m_listRect.Height);
    if (visible <= 0) return 0;
    const int content = static_cast<int>(m_devices.size() * kRowStep) + 8;
    return std::max(0, content - visible + 8);
}

void MainWindow::SelectIndex(size_t index)
{
    if (index >= m_devices.size()) return;
    m_selectedId = m_devices[index].id;
    EnsureSelectionVisible();
    Invalidate();
}

void MainWindow::EnsureSelectionVisible()
{
    auto index = SelectedIndex();
    if (!index) return;
    const int visible = std::max(0, static_cast<int>(m_listRect.Height) - 8);
    if (visible <= 0) return;
    const int top = static_cast<int>(*index * kRowStep);
    const int bottom = top + static_cast<int>(kRowH);
    if (top < m_scroll) m_scroll = top;
    if (bottom > m_scroll + visible) m_scroll = bottom - visible;
    m_scroll = std::clamp(m_scroll, 0, MaxScroll());
    if (std::fabs(m_scrollDisplay - static_cast<float>(m_scroll)) > 0.5f) EnsureAnimTimer();
}

void MainWindow::CreateFonts()
{
    const float dpi = static_cast<float>(m_dpi);
    const Fonts::Family& family = Fonts::UI();
    m_fontTitle  = MakeFont({family.textSemibold.c_str(), 18.5f, FontStyleRegular}, dpi);
    m_fontBody   = MakeFont({family.text.c_str(), 12.5f, FontStyleRegular}, dpi);
    m_fontSmall  = MakeFont({family.caption.c_str(), 10.5f, FontStyleRegular}, dpi);
    m_fontBold   = MakeFont({family.textSemibold.c_str(), 12.0f, FontStyleRegular}, dpi);
    m_fontButton = MakeFont({family.textSemibold.c_str(), 12.5f, FontStyleRegular}, dpi);
}

static std::unique_ptr<Gdiplus::Bitmap> LoadPngResource(HINSTANCE hInst, const wchar_t* name,
                                                        std::vector<IStream*>& streams)
{
    HRSRC res = FindResourceW(hInst, name, RT_RCDATA);
    if (!res) return nullptr;
    DWORD size = SizeofResource(hInst, res);
    HGLOBAL mem = LoadResource(hInst, res);
    if (!mem || size == 0) return nullptr;
    void* data = LockResource(mem);
    if (!data) return nullptr;

    HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!copy) return nullptr;
    void* dst = GlobalLock(copy);
    if (!dst) { GlobalFree(copy); return nullptr; }
    memcpy(dst, data, size);
    GlobalUnlock(copy);

    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(copy, TRUE, &stream) != S_OK) { GlobalFree(copy); return nullptr; }
    auto bmp = std::make_unique<Gdiplus::Bitmap>(stream, FALSE);
    if (bmp->GetLastStatus() != Gdiplus::Ok)
    {
        stream->Release();
        return nullptr;
    }

    // Keep the stream alive for as long as the bitmap exists.
    streams.push_back(stream);
    return bmp;
}

void MainWindow::LoadIcons()
{
    m_iconSettings  = LoadPngResource(m_hinst, L"ICON_SETTINGS", m_iconStreams);
    m_iconClose     = LoadPngResource(m_hinst, L"ICON_CLOSE", m_iconStreams);
    m_iconBluetooth = LoadPngResource(m_hinst, L"ICON_BT", m_iconStreams);
    m_iconRefresh   = LoadPngResource(m_hinst, L"ICON_REFRESH", m_iconStreams);
    m_iconPower     = LoadPngResource(m_hinst, L"ICON_POWER", m_iconStreams);
    m_iconVolume    = LoadPngResource(m_hinst, L"ICON_VOLUME", m_iconStreams);
    m_iconKeyboard  = LoadPngResource(m_hinst, L"ICON_KEYBOARD", m_iconStreams);
    m_iconChevron   = LoadPngResource(m_hinst, L"ICON_CHEVRON", m_iconStreams);
    m_iconCheck     = LoadPngResource(m_hinst, L"ICON_CHECK", m_iconStreams);
    m_iconBell      = LoadPngResource(m_hinst, L"ICON_BELL", m_iconStreams);
}

void MainWindow::DrawIcon(Graphics& g, Bitmap* icon, const RectF& rect, const Color& color, float opacity)
{
    if (!icon) return;
    const float r = color.GetR() / 255.0f;
    const float gg = color.GetG() / 255.0f;
    const float b = color.GetB() / 255.0f;
    const float a = (color.GetA() / 255.0f) * opacity;

    ColorMatrix matrix = {
        r, 0, 0, 0, 0,
        0, gg, 0, 0, 0,
        0, 0, b, 0, 0,
        0, 0, 0, a, 0,
        0, 0, 0, 0, 1
    };
    ImageAttributes attr;
    attr.SetColorMatrix(&matrix, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
    g.DrawImage(icon, RectF(rect.X, rect.Y, rect.Width, rect.Height),
                0, 0, (REAL)icon->GetWidth(), (REAL)icon->GetHeight(), UnitPixel, &attr);
}

void MainWindow::DrawIconRotated(Graphics& g, Bitmap* icon, const RectF& rect,
                                 const Color& color, float angle, float opacity)
{
    if (!icon) return;
    const GraphicsState state = g.Save();
    const float cx = rect.X + rect.Width * 0.5f;
    const float cy = rect.Y + rect.Height * 0.5f;
    g.TranslateTransform(cx, cy);
    g.RotateTransform(angle);
    g.TranslateTransform(-cx, -cy);
    DrawIcon(g, icon, rect, color, opacity);
    g.Restore(state);
}

void MainWindow::EnsureAnimTimer()
{
    if (!m_hwnd) return;
    if (m_animTimerRunning) return;
    m_animTimerRunning = true;
    m_lastAnimTick = GetTickCount64();
    SetTimer(m_hwnd, 2, 16, nullptr);
}

bool MainWindow::HasSpinner() const
{
    if (m_scanning) return true;
    if (m_statusKind == StatusKind::Scanning || m_statusKind == StatusKind::Connecting) return true;
    for (const auto& device : m_devices)
        if (device.state == ConnState::Connecting) return true;
    return false;
}

float MainWindow::Hover(int id) const
{
    auto it = m_hoverFades.find(id);
    return it == m_hoverFades.end() ? 0.0f : it->second;
}

void MainWindow::SetHoverId(int id)
{
    if (id == m_hoverId) return;
    m_hoverId = id;
    if (id != CtlNone) m_hoverFades.try_emplace(id, 0.0f);
    EnsureAnimTimer();
}

void MainWindow::OnAnimTick()
{
    const ULONGLONG now = GetTickCount64();
    float dt = m_lastAnimTick ? static_cast<float>(now - m_lastAnimTick) / 1000.0f : 0.016f;
    m_lastAnimTick = now;
    dt = std::clamp(dt, 0.001f, 0.05f);
    m_animTime += dt;

    bool any = false;
    auto approach = [&](float& value, float goal, float rate)
    {
        const float delta = goal - value;
        if (std::fabs(delta) < 0.004f)
        {
            value = goal;
            return false;
        }
        value += delta * (1.0f - std::exp(-rate * dt));
        if (std::fabs(goal - value) < 0.004f) value = goal;
        return true;
    };

    if (approach(m_settingsAnim, 1.0f, 15.0f)) any = true;
    if (approach(m_themeAnim, m_themeOpen ? 1.0f : 0.0f, 20.0f)) any = true;
    if (approach(m_profileAnim, m_profileOpen ? 1.0f : 0.0f, 20.0f)) any = true;
    if (approach(m_animProfilesEnabled, m_profilesEnabled ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animSystemAudioEnabled, m_systemAudioEnabled ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animAuto, m_autoVolume ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animTop, m_alwaysOnTop ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animAutoReconnect, m_autoReconnect ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animStartup, m_launchOnStartup ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animOverrideMedia, m_overrideMediaKey ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animHudInvert, m_hudInvert ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animNotifyConnect, m_notifyConnect ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animNotifyVolume, m_notifyVolume ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_animNotifyMute, m_notifyMute ? 1.0f : 0.0f, 18.0f)) any = true;
    if (approach(m_statusFade, 1.0f, 14.0f)) any = true;
    if (approach(m_tooltipFade, m_tooltipShown ? 1.0f : 0.0f, 18.0f)) any = true;

    // Smooth scrolling: the wheel moves the target, the visible offset glides
    // toward it so both lists feel fluid instead of jumping a row at a time.
    if (approach(m_scrollDisplay, static_cast<float>(m_scroll), 22.0f)) any = true;
    if (approach(m_settingsScrollDisplay, static_cast<float>(m_settingsScroll), 22.0f)) any = true;

    for (auto it = m_hoverFades.begin(); it != m_hoverFades.end();)
    {
        const float goal = (it->first == m_hoverId) ? 1.0f : 0.0f;
        if (approach(it->second, goal, 18.0f)) any = true;
        if (goal == 0.0f && it->second <= 0.001f) it = m_hoverFades.erase(it);
        else ++it;
    }

    for (auto& entry : m_rowAppear)
        if (approach(entry.second, 1.0f, 14.0f)) any = true;

    if (HasSpinner()) any = true;

    if (!any)
    {
        KillTimer(m_hwnd, 2);
        m_animTimerRunning = false;
        m_lastAnimTick = 0;
    }
    Invalidate();
}

void MainWindow::Layout()
{
    RECT client{}; GetClientRect(m_hwnd, &client);
    const float s = Scale();
    m_logicalW = static_cast<float>(client.right) / s;
    m_logicalH = static_cast<float>(client.bottom) / s;
    if (m_logicalW < 100.0f) m_logicalW = 480.0f;
    if (m_logicalH < 100.0f) m_logicalH = 620.0f;

    const int clientW = client.right - client.left;
    const int clientH = client.bottom - client.top;
    const int scrollI = static_cast<int>(std::lround(m_scrollDisplay));
    const int sscrollI = static_cast<int>(std::lround(m_settingsScrollDisplay));
    int activeCount = 0;
    for (const auto& d : m_devices) if (ConnStateActive(d.state)) ++activeCount;
    const bool dirty = m_layoutDirty
        || clientW != m_layoutClientW || clientH != m_layoutClientH
        || m_layoutDpi != s
        || m_layoutDeviceCount != static_cast<int>(m_devices.size())
        || m_layoutActiveCount != activeCount
        || m_layoutScroll != scrollI
        || m_layoutSettingsScroll != sscrollI
        || m_layoutShowSettings != m_showSettings
        || m_layoutThemeOpen != m_themeOpen
        || m_layoutProfileOpen != m_profileOpen
        || m_layoutProfilesEnabled != m_profilesEnabled
        || m_layoutProfileCount != static_cast<int>(m_profileNames.size())
        || m_layoutSystemAudioEnabled != m_systemAudioEnabled;
    if (!dirty) return;
    m_layoutDirty = false;
    m_layoutClientW = clientW;
    m_layoutClientH = clientH;
    m_layoutDpi = s;
    m_layoutDeviceCount = static_cast<int>(m_devices.size());
    m_layoutActiveCount = activeCount;
    m_layoutScroll = scrollI;
    m_layoutSettingsScroll = sscrollI;
    m_layoutShowSettings = m_showSettings;
    m_layoutThemeOpen = m_themeOpen;
    m_layoutProfileOpen = m_profileOpen;
    m_layoutProfilesEnabled = m_profilesEnabled;
    m_layoutProfileCount = static_cast<int>(m_profileNames.size());
    m_layoutSystemAudioEnabled = m_systemAudioEnabled;

    const float contentW = std::max(420.0f, m_logicalW - kMargin * 2.0f);
    const float left = (m_logicalW - contentW) * 0.5f;

    m_settingsBtnRect = RectF(left + contentW - 34.0f, 14.0f, 34.0f, 34.0f);

    // Main view
    const float listTop = 104.0f;
    const float bottomReserved = 108.0f;
    const float listH = std::max(140.0f, m_logicalH - listTop - bottomReserved);
    m_listRect = RectF(left, listTop, contentW, listH);

    const float buttonsY = m_listRect.GetBottom() + 18.0f;
    m_primaryRect = RectF(left, buttonsY, contentW - 124.0f, 40.0f);
    m_refreshRect = RectF(left + contentW - 112.0f, buttonsY, 112.0f, 40.0f);

    m_rowRects.clear();
    m_rowRects.reserve(m_devices.size());
    const float rowWidth = contentW - 8.0f;
    for (size_t i = 0; i < m_devices.size(); ++i)
    {
        m_rowRects.emplace_back(left + 4.0f,
                                m_listRect.Y + 4.0f + static_cast<float>(i) * kRowStep - m_scrollDisplay,
                                rowWidth, kRowH);
    }

    // Settings view: cards are stacked and scrolled as one column.
    m_settingsContentRect = RectF(left, 82.0f, contentW, std::max(160.0f, m_logicalH - 98.0f));

    float totalH = 0.0f;
    auto doSettings = [&](float scroll)
    {
        const float pad = 14.0f;
        const float innerX = left + pad;
        const float innerW = contentW - pad * 2.0f;
        float y = m_settingsContentRect.Y + 10.0f - scroll;
        const float startY = y;

#if BTAR_VOLUME_FEATURES
        // Volume Extras (profiles + system audio option) - one card
        m_cardProfiles = RectF(left, y, contentW, 124.0f);
        m_profilesEnableRect = RectF(innerX, y + 42.0f, innerW, 36.0f);
        m_systemAudioEnableRect = RectF(innerX, y + 78.0f, innerW, 36.0f);
        y = m_cardProfiles.GetBottom() + 14.0f;

        // Audio
        m_cardAudio = RectF(left, y, contentW, 0.0f);
        {
            float ry = y + 42.0f;

            // Profile selector row (only when profiles are enabled)
            m_profileRowRect = RectF();
            m_profilePillRect = RectF();
            m_profilePanelRect = RectF();
            m_profileOptionRects.clear();
            m_profileAddRect = RectF();
            m_profileEditRect = RectF();
            m_profileDeleteRect = RectF();
            if (m_profilesEnabled)
            {
                m_profileRowRect = RectF(innerX, ry, innerW, 38.0f);
                const float btn = 28.0f;
                const float gap = 6.0f;
                const float right = m_profileRowRect.GetRight() - 6.0f;
                m_profileDeleteRect = RectF(right - btn, ry + 5.0f, btn, 28.0f);
                m_profileEditRect = RectF(m_profileDeleteRect.X - gap - btn, ry + 5.0f, btn, 28.0f);
                m_profileAddRect = RectF(m_profileEditRect.X - gap - btn, ry + 5.0f, btn, 28.0f);
                const float pillW = 150.0f;
                m_profilePillRect = RectF(m_profileAddRect.X - gap - pillW, ry + 5.0f, pillW, 28.0f);

                float afterProfile = m_profileRowRect.GetBottom();
                if (m_profileOpen || m_profileAnim > 0.01f)
                {
                    const float panelPad = 4.0f;
                    const float optH = 28.0f;
                    const int optCount = std::max(1, static_cast<int>(m_profileNames.size()));
                    const int maxVisible = 5;
                    const int visibleCount = std::min(optCount, maxVisible);
                    const int maxScroll = std::max(0, optCount - visibleCount);
                    m_profileScroll = std::clamp(m_profileScroll, 0, maxScroll);

                    // Fixed box height (no expanding glitch). Animate opacity/slide only.
                    const float panelH = panelPad * 2.0f + optH * static_cast<float>(visibleCount);
                    m_profilePanelRect = RectF(m_profilePillRect.X, m_profilePillRect.GetBottom() + 4.0f,
                                               m_profilePillRect.Width, panelH);

                    // Build option rects whenever panel is visible so clicks are stable.
                    m_profileOptionRects.clear();
                    for (int i = 0; i < visibleCount; ++i)
                    {
                        const int idx = m_profileScroll + i;
                        if (idx >= optCount) break;
                        m_profileOptionRects.emplace_back(m_profilePanelRect.X + panelPad,
                            m_profilePanelRect.Y + panelPad + optH * static_cast<float>(i),
                            m_profilePanelRect.Width - panelPad * 2.0f, optH);
                    }
                    afterProfile = m_profilePanelRect.GetBottom() + 4.0f;
                }
                ry = afterProfile + 4.0f;
            }

            // Global (system) volume comes before All when enabled.
            m_systemVolumeRowRect = RectF();
            m_systemVolumeTrackRect = RectF();
            m_systemVolumeValueRect = RectF();
            const float mainLabelW = std::clamp(innerW * 0.18f, 84.0f, 180.0f);
            if (m_systemAudioEnabled)
            {
                m_systemVolumeRowRect = RectF(innerX, ry, innerW, 32.0f);
                m_systemVolumeValueRect = RectF(innerX + innerW - 52.0f, ry, 52.0f, 32.0f);
                m_systemVolumeTrackRect = RectF(innerX + mainLabelW, ry + 13.5f, innerW - mainLabelW - 64.0f, 5.0f);
                ry += 40.0f;
            }

            m_volumeRowRect = RectF(innerX, ry, innerW, 32.0f);
            m_volumeValueRect = RectF(innerX + innerW - 52.0f, ry, 52.0f, 32.0f);
            m_volumeTrackRect = RectF(innerX + mainLabelW, ry + 13.5f, innerW - mainLabelW - 64.0f, 5.0f);

            // Device sliders sit directly under All, and the
            // auto-adjust toggle closes the card underneath all of them.
            m_deviceVolumeRects.clear();
            m_deviceVolumeTrackRects.clear();
            m_deviceVolumeValueRects.clear();
            m_deviceVolumeIndex.clear();
            float cursor = ry + 40.0f;
            const float devLabelW = std::clamp(innerW * 0.28f, 92.0f, 320.0f);
            for (size_t i = 0; i < m_devices.size(); ++i)
            {
                if (!ConnStateActive(m_devices[i].state)) continue;
                const float rowY = cursor + 2.0f;
                m_deviceVolumeRects.emplace_back(innerX, rowY, innerW, 30.0f);
                m_deviceVolumeValueRects.emplace_back(innerX + innerW - 50.0f, rowY, 50.0f, 30.0f);
                m_deviceVolumeTrackRects.emplace_back(innerX + devLabelW, rowY + 12.5f, innerW - devLabelW - 62.0f, 5.0f);
                m_deviceVolumeIndex.push_back(i);
                cursor += kDeviceSliderStep;
            }

            m_autoToggleRect = RectF(innerX, cursor + 4.0f, innerW, 36.0f);
            m_cardAudio.Height = (m_autoToggleRect.GetBottom() + 10.0f) - y;
        }
        y = m_cardAudio.GetBottom() + 14.0f;
#else
        // Volume features temporarily hidden (see BTAR_VOLUME_FEATURES).
        m_cardProfiles = RectF();
        m_profilesEnableRect = RectF();
        m_systemAudioEnableRect = RectF();
        m_profileRowRect = RectF();
        m_profilePillRect = RectF();
        m_profilePanelRect = RectF();
        m_profileOptionRects.clear();
        m_profileAddRect = RectF();
        m_profileEditRect = RectF();
        m_profileDeleteRect = RectF();
        m_systemVolumeRowRect = RectF();
        m_systemVolumeTrackRect = RectF();
        m_systemVolumeValueRect = RectF();
        m_volumeRowRect = RectF();
        m_volumeValueRect = RectF();
        m_volumeTrackRect = RectF();
        m_deviceVolumeRects.clear();
        m_deviceVolumeTrackRects.clear();
        m_deviceVolumeValueRects.clear();
        m_deviceVolumeIndex.clear();
        m_autoToggleRect = RectF();
        m_cardAudio = RectF();
        (void)innerX; (void)innerW;
#endif

        // Appearance
        m_cardAppearance = RectF(left, y, contentW, 0.0f);
        {
            const float ry = y + 42.0f;
            m_themeRowRect = RectF(innerX, ry, innerW, 38.0f);
            m_themePillRect = RectF(m_themeRowRect.GetRight() - 126.0f, m_themeRowRect.Y + 5.0f, 120.0f, 28.0f);

            m_themeOptionRects.clear();
            m_themePanelRect = RectF();

            m_topToggleRect = RectF(innerX, m_themeRowRect.GetBottom() + 6.0f, innerW, 36.0f);
#if BTAR_VOLUME_FEATURES
            m_mixerCornerRect = RectF(innerX, m_topToggleRect.GetBottom() + 2.0f, innerW, 38.0f);
            m_mixerPillRect = RectF(m_mixerCornerRect.GetRight() - 132.0f,
                                    m_mixerCornerRect.Y + 5.0f, 126.0f, 28.0f);
            m_mixerInvertRect = RectF(innerX, m_mixerCornerRect.GetBottom() + 2.0f, innerW, 36.0f);
            m_cardAppearance.Height = (m_mixerInvertRect.GetBottom() + 14.0f) - y;
#else
            m_mixerCornerRect = RectF();
            m_mixerPillRect = RectF();
            m_mixerInvertRect = RectF();
            m_cardAppearance.Height = (m_topToggleRect.GetBottom() + 14.0f) - y;
#endif
        }
        y = m_cardAppearance.GetBottom() + 14.0f;

        // Notifications
        m_cardNotifications = RectF(left, y, contentW, 0.0f);
        {
            const float ry = y + 42.0f;
            m_notifyConnectRect = RectF(innerX, ry, innerW, 36.0f);
#if BTAR_VOLUME_FEATURES
            m_notifyVolumeRect = RectF(innerX, ry + 40.0f, innerW, 36.0f);
            m_notifyMuteRect = RectF(innerX, ry + 80.0f, innerW, 36.0f);
            m_notifyLimitRect = RectF(innerX, m_notifyMuteRect.GetBottom() + 6.0f, innerW, 38.0f);
            m_notifyLimitPillRect = RectF(m_notifyLimitRect.GetRight() - 74.0f,
                                          m_notifyLimitRect.Y + 5.0f, 68.0f, 28.0f);
            m_cardNotifications.Height = (m_notifyLimitRect.GetBottom() + 12.0f) - y;
#else
            m_notifyVolumeRect = RectF();
            m_notifyMuteRect = RectF();
            m_notifyLimitRect = RectF(innerX, m_notifyConnectRect.GetBottom() + 6.0f, innerW, 38.0f);
            m_notifyLimitPillRect = RectF(m_notifyLimitRect.GetRight() - 74.0f,
                                          m_notifyLimitRect.Y + 5.0f, 68.0f, 28.0f);
            m_cardNotifications.Height = (m_notifyLimitRect.GetBottom() + 12.0f) - y;
#endif
        }
        y = m_cardNotifications.GetBottom() + 14.0f;

        // System
        m_cardSystem = RectF(left, y, contentW, 0.0f);
        {
            const float ry = y + 42.0f;
            m_autoReconnectRect = RectF(innerX, ry, innerW, 36.0f);
            m_startupRect = RectF(innerX, ry + 40.0f, innerW, 36.0f);
            const float noteBottom = m_startupRect.GetBottom() + 4.0f + 16.0f;
            m_cardSystem.Height = (noteBottom + 10.0f) - y;
        }
        y = m_cardSystem.GetBottom() + 14.0f;

        // Hotkeys
        m_cardHotkeys = RectF(left, y, contentW, 0.0f);
        {
            const float hkTop = y + 42.0f;
#if BTAR_VOLUME_FEATURES
            m_overrideMediaRect = RectF(innerX, hkTop + 20.0f, innerW, 36.0f);
            const float rowsTop = m_overrideMediaRect.GetBottom() + 12.0f;
#else
            m_overrideMediaRect = RectF();
            const float rowsTop = hkTop + 20.0f;
#endif
            m_hotkeyRects.clear();
            m_hotkeyRects.reserve(m_hotkeys.size());
            for (size_t i = 0; i < m_hotkeys.size(); ++i)
            {
                m_hotkeyRects.emplace_back(innerX + 4.0f, rowsTop + static_cast<float>(i) * 38.0f,
                                           innerW - 8.0f, 34.0f);
            }
            const float bottom = rowsTop + static_cast<float>(m_hotkeys.size()) * 38.0f;
            m_cardHotkeys.Height = (bottom + 10.0f) - y;
        }
        y = m_cardHotkeys.GetBottom() + 14.0f;

        // Settings files
        m_cardSettingsFiles = RectF(left, y, contentW, 94.0f);
        {
            const float by = y + 44.0f;
            const float gap = 10.0f;
            const float bw = (innerW - gap) / 2.0f;
            m_exportSettingsRect = RectF(innerX, by, bw, 34.0f);
            m_importSettingsRect = RectF(innerX + bw + gap, by, bw, 34.0f);
        }
        y = m_cardSettingsFiles.GetBottom() + 14.0f;

        // About (separate card, always last)
        m_cardAbout = RectF(left, y, contentW, 118.0f);
        y = m_cardAbout.GetBottom() + 14.0f;

        totalH = y - startY;
    };

    doSettings(m_settingsScrollDisplay);
    const float maxSettingsScroll = std::max(0.0f, totalH - m_settingsContentRect.Height + 8.0f);
    if (static_cast<float>(m_settingsScroll) > maxSettingsScroll)
    {
        m_settingsScroll = static_cast<int>(std::lround(maxSettingsScroll));
        doSettings(m_settingsScrollDisplay);
    }
    m_settingsContentH = totalH;
}

void MainWindow::UpdateBackBuffer()
{
    RECT client{}; GetClientRect(m_hwnd, &client);
    const int w = client.right - client.left;
    const int h = client.bottom - client.top;
    if (w <= 0 || h <= 0) return;
    if (m_memDC && w == m_bmpW && h == m_bmpH) return;

    if (m_memDC) { if (m_memOldBmp) SelectObject(m_memDC, m_memOldBmp); DeleteDC(m_memDC); m_memDC = nullptr; }
    if (m_memBmp) { DeleteObject(m_memBmp); m_memBmp = nullptr; }

    HDC screen = GetDC(m_hwnd);
    m_memDC = CreateCompatibleDC(screen);
    m_memBmp = CreateCompatibleBitmap(screen, w, h);
    ReleaseDC(m_hwnd, screen);
    if (m_memDC && m_memBmp) { m_memOldBmp = static_cast<HBITMAP>(SelectObject(m_memDC, m_memBmp)); m_bmpW = w; m_bmpH = h; }
    else { if (m_memDC) { DeleteDC(m_memDC); m_memDC = nullptr; } if (m_memBmp) { DeleteObject(m_memBmp); m_memBmp = nullptr; } m_memOldBmp = nullptr; m_bmpW = m_bmpH = 0; }
}

void MainWindow::ReleaseBackgroundCache()
{
    if (m_bgDC && m_bgOldBmp)
        SelectObject(m_bgDC, m_bgOldBmp);
    if (m_bgBmp)
        DeleteObject(m_bgBmp);
    if (m_bgDC)
        DeleteDC(m_bgDC);
    m_bgDC = nullptr;
    m_bgBmp = nullptr;
    m_bgOldBmp = nullptr;
    m_bgW = 0;
    m_bgH = 0;
    m_bgReady = false;
}

void MainWindow::RebuildBackgroundCache()
{
    ReleaseBackgroundCache();
    if (!m_hwnd || m_bmpW <= 0 || m_bmpH <= 0) return;

    HDC screen = GetDC(m_hwnd);
    m_bgDC = CreateCompatibleDC(screen);
    m_bgBmp = CreateCompatibleBitmap(screen, m_bmpW, m_bmpH);
    ReleaseDC(m_hwnd, screen);
    if (!m_bgDC || !m_bgBmp)
    {
        ReleaseBackgroundCache();
        return;
    }

    m_bgOldBmp = static_cast<HBITMAP>(SelectObject(m_bgDC, m_bgBmp));

    // Build the gradient once in logical coordinates, exactly like the live
    // paint used to, then reuse the bitmap for every frame until the window
    // size or theme changes.
    {
        Graphics g(m_bgDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.ScaleTransform(Scale(), Scale());
        LinearGradientBrush bg(PointF(0, 0), PointF(0, m_logicalH), m_theme.bg, m_theme.bg2);
        g.FillRectangle(&bg, RectF(0, 0, m_logicalW, m_logicalH));
    }

    m_bgW = m_bmpW;
    m_bgH = m_bmpH;
    m_bgDark = m_theme.dark;
    m_bgReady = true;
}

static std::unique_ptr<Gdiplus::GraphicsPath> MakeRoundRect(const Gdiplus::RectF& r, float radius)
{
    auto path = std::make_unique<Gdiplus::GraphicsPath>();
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

static void DrawSoftShadow(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, const Gdiplus::Color& shadow)
{
    for (int i = 2; i >= 1; --i)
    {
        Gdiplus::RectF s(r.X - (float)i, r.Y + (float)i + 1.0f, r.Width + (float)i * 2.0f, r.Height + (float)i);
        auto path = MakeRoundRect(s, radius + (float)i);
        Gdiplus::SolidBrush b(Gdiplus::Color(static_cast<BYTE>(shadow.GetA() / (i * 2 + 1)), shadow.GetR(), shadow.GetG(), shadow.GetB()));
        g.FillPath(&b, path.get());
    }
}

void MainWindow::Paint()
{
    if (!m_hwnd) return;
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(m_hwnd, &ps);
    UpdateBackBuffer();
    if (!m_memDC) { EndPaint(m_hwnd, &ps); return; }

    Layout();
    m_tooltipHits.clear();

    // The window background is a static gradient; render it once per size and
    // theme into a cached bitmap instead of rebuilding a gradient brush on
    // every paint.
    if (!m_bgReady || m_bgW != m_bmpW || m_bgH != m_bmpH || m_bgDark != m_theme.dark)
        RebuildBackgroundCache();
    if (m_bgDC)
        BitBlt(m_memDC, 0, 0, m_bmpW, m_bmpH, m_bgDC, 0, 0, SRCCOPY);

    Graphics g(m_memDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.ScaleTransform(Scale(), Scale());
    g.SetCompositingMode(CompositingModeSourceOver);

    const float left = m_listRect.X;
    const float w = m_listRect.Width;

    DrawIcon(g, m_iconBluetooth.get(), RectF(left, 16.0f, 20.0f, 20.0f), m_theme.text, 0.9f);
    DrawStr(g, APP_NAME, RectF(left + 28.0f, 14.0f, w - 70.0f, 28.0f),
             m_fontTitle.get(), m_theme.text);

    DrawSettingsIcon(g, m_settingsBtnRect);

    const float slide = (1.0f - EaseOutCubic(m_settingsAnim)) * 18.0f;
    const GraphicsState state = g.Save();
    g.TranslateTransform(m_showSettings ? slide : -slide, 0.0f);
    if (m_showSettings)
    {
        DrawStr(g, L"Settings", RectF(left, 54.0f, w, 20.0f), m_fontBold.get(), m_theme.textDim);
        DrawSettingsView(g);
    }
    else
    {
        DrawStatus(g, left, w);
        DrawStr(g, L"Paired phones", RectF(left, 80.0f, w, 18.0f), m_fontBold.get(), m_theme.textDim);

        DrawSoftShadow(g, m_listRect, 10.0f, m_theme.shadow);
        DrawDeviceList(g);
        DrawButtons(g);
        DrawFooter(g);
    }
    g.Restore(state);

    DrawTooltip(g);

    // Only blit what Windows asked us to repaint; the rest of the back buffer
    // is already correct.
    RECT dirty = ps.rcPaint;
    if (dirty.right <= dirty.left || dirty.bottom <= dirty.top)
        dirty = RECT{ 0, 0, m_bmpW, m_bmpH };
    BitBlt(hdc, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top,
           m_memDC, dirty.left, dirty.top, SRCCOPY);
    EndPaint(m_hwnd, &ps);
}

void MainWindow::DrawStatus(Graphics& g, float left, float width)
{
    const std::wstring label = StatusLabel(m_statusKind);
    const float y = 52.0f;
    DrawStatusIndicator(g, RectF(left + 1.0f, y + 2.0f, 14.0f, 14.0f));

    const Color textColor = (m_statusKind == StatusKind::Error) ? m_theme.danger : m_theme.textDim;
    const float slide = (1.0f - std::clamp(m_statusFade, 0.0f, 1.0f)) * 4.0f;
    DrawStr(g, m_statusText.empty() ? label : m_statusText,
            RectF(left + 17.0f + slide, y, width - 17.0f, 18.0f),
            m_fontSmall.get(), Fade(textColor, m_statusFade));
}

void MainWindow::DrawStatusIndicator(Graphics& g, const RectF& box)
{
    const float cx = box.X + box.Width * 0.5f;
    const float cy = box.Y + box.Height * 0.5f;
    const float r = 5.0f;
    const float a = 0.35f + 0.65f * std::clamp(m_statusFade, 0.0f, 1.0f);

    switch (m_statusKind)
    {
    case StatusKind::Scanning:
    case StatusKind::Connecting:
        DrawSpinnerArc(g, cx, cy, r, m_theme.text, m_animTime, 0.9f);
        break;
    case StatusKind::Connected:
    {
        SolidBrush halo(Fade(m_theme.text, a * 0.16f));
        g.FillEllipse(&halo, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
        SolidBrush dot(Fade(m_theme.text, a));
        g.FillEllipse(&dot, cx - 4.2f, cy - 4.2f, 8.4f, 8.4f);
        break;
    }
    case StatusKind::Error:
    {
        DrawRing(g, cx, cy, r, Fade(m_theme.danger, a), 1.4f);
        Pen pen(Fade(m_theme.danger, a), 1.4f);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawLine(&pen, cx - 2.4f, cy - 2.4f, cx + 2.4f, cy + 2.4f);
        break;
    }
    default:
        DrawRing(g, cx, cy, r, Fade(m_theme.textDim, a * 0.8f), 1.4f);
        break;
    }
}

void MainWindow::DrawStateIndicator(Graphics& g, const RectF& box, ConnState state,
                                    const Color& rowBg, float alpha)
{
    const float cx = box.X + box.Width * 0.5f;
    const float cy = box.Y + box.Height * 0.5f;
    const float a = std::clamp(alpha, 0.0f, 1.0f);

    switch (state)
    {
    case ConnState::Connecting:
        DrawSpinnerArc(g, cx, cy, 5.0f, m_theme.text, m_animTime, a);
        break;
    case ConnState::Connected:
    {
        SolidBrush halo(Fade(m_theme.text, a * 0.16f));
        g.FillEllipse(&halo, cx - 7.5f, cy - 7.5f, 15.0f, 15.0f);
        SolidBrush dot(Fade(m_theme.text, a));
        g.FillEllipse(&dot, cx - 4.2f, cy - 4.2f, 8.4f, 8.4f);
        break;
    }
    case ConnState::Paused:
    {
        SolidBrush dot(Fade(m_theme.text, a));
        g.FillEllipse(&dot, cx - 4.6f, cy - 4.6f, 9.2f, 9.2f);
        // Punch two small pause bars out of the dot.
        SolidBrush bars(Fade(rowBg, a));
        g.FillRectangle(&bars, cx - 2.3f, cy - 2.4f, 1.5f, 4.8f);
        g.FillRectangle(&bars, cx + 0.8f, cy - 2.4f, 1.5f, 4.8f);
        break;
    }
    case ConnState::Resumed:
    {
        const float pulse = 0.5f + 0.5f * std::sin(m_animTime * 4.0f);
        DrawRing(g, cx, cy, 6.0f + pulse * 1.2f, Fade(m_theme.text, a * 0.45f), 1.2f);
        SolidBrush dot(Fade(m_theme.text, a));
        g.FillEllipse(&dot, cx - 3.6f, cy - 3.6f, 7.2f, 7.2f);
        break;
    }
    default:
        DrawRing(g, cx, cy, 4.6f, Fade(m_theme.textDim, a * 0.7f), 1.4f);
        break;
    }
}

void MainWindow::DrawDeviceList(Graphics& g)
{
    FillRound(g, m_listRect, 10.0f, m_theme.surface);
    StrokeRound(g, m_listRect, 10.0f, m_theme.borderSoft, 1.0f);

    if (m_devices.empty())
    {
        const wchar_t* msg = m_scanning ? L"Scanning for paired phones..." : L"No paired phones found.";
        const wchar_t* sub = m_scanning ? L"" : L"Pair your phone in Windows Settings, then Refresh.";
        const float midY = m_listRect.Y + m_listRect.Height * 0.5f;
        DrawStr(g, msg, RectF(m_listRect.X, midY - 18.0f, m_listRect.Width, 20.0f),
                 m_fontBody.get(), m_theme.textDim, StringAlignmentCenter, StringAlignmentCenter);
        DrawStr(g, sub, RectF(m_listRect.X + 16.0f, midY + 4.0f, m_listRect.Width - 32.0f, 32.0f),
                 m_fontSmall.get(), m_theme.textDim, StringAlignmentCenter, StringAlignmentCenter, true);
        return;
    }

    auto listPath = RoundRectPath(m_listRect, 10.0f);
    g.SetClip(listPath.get());
    auto selected = SelectedIndex();
    for (size_t i = 0; i < m_devices.size(); ++i)
    {
        const auto& device = m_devices[i];
        if (i >= m_rowRects.size()) break;
        const RectF baseRow = m_rowRects[i];
        if (baseRow.Y + baseRow.Height < m_listRect.Y || baseRow.Y > m_listRect.GetBottom()) continue;

        float appear = 1.0f;
        auto appearIt = m_rowAppear.find(device.id);
        if (appearIt != m_rowAppear.end()) appear = appearIt->second;
        const float appearEased = EaseOutCubic(appear);
        const float rowAlpha = 0.2f + 0.8f * appearEased;
        RectF row = baseRow;
        row.Y += (1.0f - appearEased) * 10.0f;

        const bool isSelected = selected && *selected == i;
        const float hover = Hover(CtlDeviceRow + static_cast<int>(i));
        Color rowBg = m_theme.surface;
        if (isSelected)
        {
            rowBg = m_theme.surfaceHover;
            FillRound(g, row, 8.0f, Fade(rowBg, rowAlpha));
            StrokeRound(g, row, 8.0f, Fade(m_theme.accent, rowAlpha), 1.0f);
        }
        else if (hover > 0.01f)
        {
            rowBg = Blend(m_theme.surface, m_theme.surfaceAlt, hover);
            FillRound(g, row, 8.0f, Fade(rowBg, rowAlpha));
        }

        const bool active = ConnStateActive(device.state);
        DrawStateIndicator(g, RectF(row.X + 10.0f, row.Y, 22.0f, row.Height), device.state, rowBg, rowAlpha);

        DrawStr(g, device.name, RectF(row.X + 38.0f, row.Y + 6.0f, row.Width - 150.0f, 18.0f),
                 m_fontBody.get(), Fade(m_theme.text, rowAlpha));
        const std::wstring sub = ConnStateLabel(device.state);
        DrawStr(g, sub, RectF(row.X + 38.0f, row.Y + 24.0f, row.Width - 150.0f, 16.0f),
                 m_fontSmall.get(), Fade(m_theme.textDim, rowAlpha));

        if (active)
        {
            DrawStr(g, L"Active", RectF(row.GetRight() - 70.0f, row.Y + 12.0f, 58.0f, 18.0f),
                     m_fontSmall.get(), Fade(m_theme.textDim, rowAlpha), StringAlignmentFar, StringAlignmentCenter);
        }
    }
    g.ResetClip();

    // Scrollbars are intentionally hidden; soft edge fades hint at overflow.
    {
        const GraphicsState state = g.Save();
        auto clipPath = RoundRectPath(m_listRect, 10.0f);
        g.SetClip(clipPath.get());
        if (m_scroll > 0)
            DrawVerticalFade(g, RectF(m_listRect.X, m_listRect.Y, m_listRect.Width, 18.0f), true, m_theme.surface);
        if (m_scroll < MaxScroll())
            DrawVerticalFade(g, RectF(m_listRect.X, m_listRect.GetBottom() - 18.0f, m_listRect.Width, 18.0f), false, m_theme.surface);
        g.Restore(state);
    }
}

void MainWindow::DrawVerticalFade(Graphics& g, const RectF& area, bool fromTop, const Color& color)
{
    if (area.Height <= 0.0f) return;
    const Color solid(color.GetA(), color.GetR(), color.GetG(), color.GetB());
    const Color clear(0, color.GetR(), color.GetG(), color.GetB());
    const PointF p1(area.X, area.Y);
    const PointF p2(area.X, area.Y + area.Height);
    LinearGradientBrush brush(p1, p2, fromTop ? solid : clear, fromTop ? clear : solid);
    g.FillRectangle(&brush, area);
}

std::wstring MainWindow::TooltipTextFor(int group) const
{
    switch (group)
    {
    case CtlVolume:            return L"Volume for all paired devices (this app only). Click the percentage to mute or restore.";
    case CtlDeviceVolume:
    case CtlDeviceVolumeValue: return L"Volume for this device. Click the percentage to mute or restore it.";
    case CtlAutoVolume:        return L"Keep the all-devices volume in step with what is playing.";
    case CtlTheme:             return L"Choose System, Light or Dark appearance.";
    case CtlAlwaysOnTop:       return L"Keep this window above other apps.";
    case CtlAutoReconnect:     return L"Reconnect the last phone when the app starts.";
    case CtlStartup:           return L"Start with Windows, minimized to the tray.";
    case CtlOverrideMedia:     return L"When on, the keyboard's play/pause key mutes or unmutes the all-devices volume instead of pausing media.";
    case CtlMixerCorner:       return L"Where the HUD and notifications appear. Click to cycle corners.";
    case CtlMixerInvert:       return L"Swap the arrow keys in the HUD.";
    case CtlNotifyConnect:     return L"Show a corner toast when a device connects or disconnects.";
    case CtlNotifyVolume:      return L"Show a corner toast when the volume changes with a shortcut.";
    case CtlNotifyMute:        return L"Show a corner toast when the paired devices volume is muted or restored.";
    case CtlNotifyLimit:       return L"How many notifications can appear at once. Click to cycle 1-5.";
    case CtlProfilesEnabled:   return L"Show and use volume profiles in settings and the HUD.";
    case CtlProfilePill:       return L"Pick a saved volume profile. Applying a profile sets volumes instantly.";
    case CtlProfileAdd:        return L"Save the current volumes and auto-adjust setting as a new profile.";
    case CtlProfileEdit:       return L"Update the selected profile with the current volumes and auto-adjust setting.";
    case CtlProfileDelete:     return L"Delete the selected profile.";
    case CtlSystemAudioEnabled:return L"Show a Global slider that controls Windows system volume (not just BTAR).";
    case CtlSystemVolume:
    case CtlSystemVolumeValue: return L"Windows system volume. Affects your whole PC, not only BTAR.";
    case CtlHotkey:            return L"Click, then press a new shortcut. Esc cancels.";
    default:                   return std::wstring();
    }
}

RectF MainWindow::TooltipAnchorFor(int control) const
{
    if (control == CtlVolume || control == CtlVolumeValue) return m_volumeRowRect;
    if (control == CtlSystemVolume || control == CtlSystemVolumeValue) return m_systemVolumeRowRect;
    if (control >= CtlDeviceVolume && control < CtlDeviceVolume + 64)
    {
        const size_t slot = static_cast<size_t>(control - CtlDeviceVolume);
        if (slot < m_deviceVolumeRects.size()) return m_deviceVolumeRects[slot];
    }
    if (control >= CtlDeviceVolumeValue && control < CtlDeviceVolumeValue + 64)
    {
        const size_t slot = static_cast<size_t>(control - CtlDeviceVolumeValue);
        if (slot < m_deviceVolumeRects.size()) return m_deviceVolumeRects[slot];
    }
    if (control == CtlAutoVolume) return m_autoToggleRect;
    if (control == CtlTheme || (control >= CtlThemeOption && control < CtlThemeOption + 3)) return m_themeRowRect;
    if (control == CtlAlwaysOnTop) return m_topToggleRect;
    if (control == CtlAutoReconnect) return m_autoReconnectRect;
    if (control == CtlStartup) return m_startupRect;
    if (control == CtlOverrideMedia) return m_overrideMediaRect;
    if (control == CtlMixerCorner) return m_mixerCornerRect;
    if (control == CtlMixerInvert) return m_mixerInvertRect;
    if (control == CtlNotifyConnect) return m_notifyConnectRect;
    if (control == CtlNotifyVolume) return m_notifyVolumeRect;
    if (control == CtlNotifyMute) return m_notifyMuteRect;
    if (control == CtlNotifyLimit) return m_notifyLimitRect;
    if (control == CtlProfilesEnabled) return m_profilesEnableRect;
    if (control == CtlSystemAudioEnabled) return m_systemAudioEnableRect;
    if (control == CtlProfilePill || (control >= CtlProfileOption && control < CtlProfileOption + 200)) return m_profileRowRect;
    if (control == CtlProfileAdd) return m_profileAddRect;
    if (control == CtlProfileEdit) return m_profileEditRect;
    if (control == CtlProfileDelete) return m_profileDeleteRect;
    if (control >= CtlHotkey && control < CtlHotkey + 64)
    {
        const size_t index = static_cast<size_t>(control - CtlHotkey);
        if (index < m_hotkeyRects.size()) return m_hotkeyRects[index];
    }
    return RectF();
}

RectF MainWindow::TooltipIconRect(const RectF& rowRect, float rightEdge) const
{
    const float size = 14.0f;
    const float x = (rightEdge > 0.0f ? rightEdge : rowRect.GetRight()) - size;
    const float y = rowRect.Y + (rowRect.Height - size) * 0.5f;
    return RectF(x, y, size, size);
}

void MainWindow::DrawTooltipIcon(Graphics& g, int group, const RectF& rowRect, float rightEdge)
{
    if (group == CtlNone || rowRect.Width <= 0.0f) return;
    const RectF r = TooltipIconRect(rowRect, rightEdge);
    m_tooltipHits.push_back(TooltipHit{ r, group });

    const bool hot = (m_tooltipTarget == group && m_tooltipShown);
    const float a = hot ? 0.95f : 0.60f;
    const Color stroke = hot ? m_theme.accent : m_theme.textDim;

    if (hot)
    {
        SolidBrush fill(Fade(Blend(m_theme.accent, m_theme.surface, 0.75f), 0.55f));
        g.FillEllipse(&fill, r);
    }
    Pen pen(Fade(stroke, a), 1.0f);
    g.DrawEllipse(&pen, r);

    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentCenter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    SolidBrush brush(Fade(stroke, hot ? 1.0f : 0.85f));
    FontFamily ff(L"Segoe UI");
    Gdiplus::Font qfont(&ff, 7.5f, FontStyleBold, UnitPoint);
    // Nudge slightly for visual centering
    RectF tr = r; tr.Y += 0.5f;
    g.DrawString(L"?", 1, &qfont, tr, &fmt, &brush);
}

void MainWindow::UpdateTooltip(int group, const PointF& cursor)
{
    m_tooltipCursor = cursor;
    if (group == CtlNone)
    {
        if (m_tooltipTarget != CtlNone || m_tooltipShown || m_tooltipFade > 0.01f)
        {
            m_tooltipTarget = CtlNone;
            m_tooltipShown = false;
            // fade out handled by anim tick; invalidate once
            Invalidate();
        }
        return;
    }

    if (group != m_tooltipTarget || !m_tooltipShown)
    {
        m_tooltipTarget = group;
        m_tooltipShown = true;
        m_tooltipFade = 1.0f; // immediate
        Invalidate();
    }
    else
    {
        // Follow cursor: just redraw tooltip area (small, but full invalidate is ok)
        Invalidate();
    }
}

void MainWindow::HideTooltip()
{
    if (m_tooltipTarget == CtlNone && !m_tooltipShown && m_tooltipFade <= 0.01f) return;
    m_tooltipTarget = CtlNone;
    m_tooltipShown = false;
    m_tooltipFade = 0.0f;
    Invalidate();
}

void MainWindow::DrawTooltip(Graphics& g)
{
    if (m_tooltipTarget == CtlNone || m_tooltipFade <= 0.01f) return;
    const std::wstring text = TooltipTextFor(m_tooltipTarget);
    if (text.empty()) return;

    const float maxW = std::min(320.0f, m_logicalW - 32.0f);
    const float padX = 10.0f;
    const float padY = 7.0f;

    StringFormat noWrap;
    noWrap.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    RectF natural;
    g.MeasureString(text.c_str(), -1, m_fontSmall.get(), PointF(0.0f, 0.0f), &noWrap, &natural);

    float textW = natural.Width;
    float textH = natural.Height;
    if (textW > maxW - padX * 2.0f)
    {
        textW = maxW - padX * 2.0f;
        StringFormat wrap;
        wrap.SetFormatFlags(StringFormatFlagsMeasureTrailingSpaces);
        RectF measured;
        g.MeasureString(text.c_str(), -1, m_fontSmall.get(), RectF(0.0f, 0.0f, textW, 1000.0f), &wrap, &measured);
        textH = measured.Height;
    }

    const float bw = std::clamp(std::ceil(textW) + padX * 2.0f, 90.0f, maxW);
    const float bh = std::max(28.0f, std::ceil(textH) + padY * 2.0f);

    // Position above cursor, clamped to window.
    float bx = m_tooltipCursor.X - bw * 0.5f;
    bx = std::clamp(bx, 12.0f, std::max(12.0f, m_logicalW - 12.0f - bw));
    float by = m_tooltipCursor.Y - bh - 16.0f;
    if (by < 10.0f) by = m_tooltipCursor.Y + 18.0f; // flip below if no room above

    const float alpha = std::clamp(m_tooltipFade, 0.0f, 1.0f);
    const RectF box(bx, by, bw, bh);
    DrawSoftShadow(g, box, 7.0f, Fade(m_theme.shadow, alpha));
    FillRound(g, box, 7.0f, Fade(m_theme.surfaceAlt, alpha));
    StrokeRound(g, box, 7.0f, Fade(m_theme.border, alpha), 1.0f);
    DrawStr(g, text, RectF(bx + padX, by + padY, bw - padX * 2.0f, bh - padY * 2.0f),
            m_fontSmall.get(), Fade(m_theme.text, alpha), StringAlignmentNear, StringAlignmentCenter, true);
}

void MainWindow::DrawButtons(Graphics& g)
{
    const DeviceRow* selected = SelectedDevice();
    const bool enabled = PrimaryEnabled();
    const bool connecting = selected && selected->state == ConnState::Connecting;
    const bool active = selected && ConnStateActive(selected->state);

    const float hoverPrimary = Hover(CtlPrimary);
    const float hoverRefresh = Hover(CtlRefresh);

    Color base = m_theme.surfaceAlt;
    Color text = m_theme.textDim;
    Color border = m_theme.border;
    if (enabled)
    {
        if (active)
        {
            base = Blend(m_theme.surface, m_theme.surfaceHover, hoverPrimary);
            text = m_theme.text;
            border = Blend(m_theme.border, m_theme.textDim, hoverPrimary);
        }
        else
        {
            base = Blend(m_theme.accent, Blend(m_theme.accent, m_theme.bg, 0.12f), hoverPrimary);
            text = m_theme.accentText;
            border = m_theme.accent;
        }
        if (m_downPrimary)
            base = active ? m_theme.surfaceAlt : Blend(m_theme.accent, m_theme.bg, 0.2f);
    }

    FillRound(g, m_primaryRect, 10.0f, base);
    StrokeRound(g, m_primaryRect, 10.0f, border, 1.0f);

    std::wstring label = L"Connect";
    if (!selected) label = L"Connect";
    else if (connecting) label = L"Cancel";
    else if (active) label = L"Disconnect";

    Bitmap* pIcon = m_iconPower.get();
    const float iconSize = 16.0f;
    RectF textRect = m_primaryRect;
    textRect.X += 24.0f;
    textRect.Width -= 24.0f;
    DrawStr(g, label, textRect, m_fontButton.get(), text, StringAlignmentCenter, StringAlignmentCenter);
    const float iconX = m_primaryRect.X + 18.0f;
    const float iconY = m_primaryRect.Y + (m_primaryRect.Height - iconSize) * 0.5f;
    DrawIcon(g, pIcon, RectF(iconX, iconY, iconSize, iconSize), text, enabled ? 0.9f : 0.5f);

    const bool rEnabled = RefreshEnabled();
    Color rBase = rEnabled ? Blend(m_theme.surface, m_theme.surfaceHover, hoverRefresh) : m_theme.surface;
    Color rBorder = rEnabled ? Blend(m_theme.borderSoft, m_theme.border, hoverRefresh) : m_theme.borderSoft;
    if (m_downRefresh && rEnabled) rBase = m_theme.surfaceAlt;
    FillRound(g, m_refreshRect, 10.0f, rBase);
    StrokeRound(g, m_refreshRect, 10.0f, rBorder, 1.0f);
    DrawStr(g, m_scanning ? L"..." : L"Refresh", m_refreshRect, m_fontButton.get(),
             rEnabled ? m_theme.text : m_theme.textDim, StringAlignmentCenter, StringAlignmentCenter);
    if (!m_scanning)
    {
        const float rx = m_refreshRect.X + 12.0f;
        const float ry = m_refreshRect.Y + (m_refreshRect.Height - 14.0f) * 0.5f;
        DrawIcon(g, m_iconRefresh.get(), RectF(rx, ry, 14.0f, 14.0f), rEnabled ? m_theme.text : m_theme.textDim, 0.85f);
    }
}

void MainWindow::DrawToggle(Graphics& g, const RectF& rowRect, const std::wstring& label,
                             bool value, int hoverId, float anim, int tooltipGroup)
{
    const float hover = Hover(hoverId);
    if (hover > 0.01f) FillRound(g, rowRect, 8.0f, Fade(m_theme.surfaceHover, hover));
    const float toggleLeft = rowRect.GetRight() - 42.0f - 6.0f;
    float labelW = toggleLeft - 10.0f - (rowRect.X + 6.0f);
    if (tooltipGroup != CtlNone)
    {
        RectF bounds;
        g.MeasureString(label.c_str(), -1, m_fontBody.get(), PointF(0,0), &bounds);
        float iconRight = rowRect.X + 6.0f + bounds.Width + 18.0f;
        const float maxRight = toggleLeft - 8.0f;
        iconRight = std::min(iconRight, maxRight);
        labelW = std::max(24.0f, (iconRight - 14.0f - 6.0f) - (rowRect.X + 6.0f));
        DrawStr(g, label, RectF(rowRect.X + 6.0f, rowRect.Y, labelW, rowRect.Height),
                m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        DrawTooltipIcon(g, tooltipGroup, rowRect, iconRight);
    }
    else
    {
        DrawStr(g, label, RectF(rowRect.X + 6.0f, rowRect.Y, labelW, rowRect.Height),
                m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
    }

    const float t = (anim < 0.0f) ? (value ? 1.0f : 0.0f) : std::clamp(anim, 0.0f, 1.0f);

    const float tw = 42.0f;
    const float th = 24.0f;
    const float tx = rowRect.GetRight() - tw - 6.0f;
    const float ty = rowRect.Y + (rowRect.Height - th) * 0.5f;
    RectF trackRect(tx, ty, tw, th);
    Color track = Blend(m_theme.track, m_theme.accent, t);
    FillRound(g, trackRect, th * 0.5f, track);
    StrokeRound(g, trackRect, th * 0.5f, Blend(m_theme.border, m_theme.accent, t), 1.0f);

    const float knobD = 18.0f;
    const float knobX0 = tx + 3.0f;
    const float knobX1 = tx + tw - knobD - 3.0f;
    const float knobX = knobX0 + (knobX1 - knobX0) * t;
    const float knobY = ty + (th - knobD) * 0.5f;
    SolidBrush knobShadow(Color(30, 0, 0, 0));
    g.FillEllipse(&knobShadow, knobX, knobY + 1.0f, knobD, knobD);
    SolidBrush knob(Blend(m_theme.surface, m_theme.accentText, t));
    g.FillEllipse(&knob, knobX, knobY, knobD, knobD);
    Pen knobEdge(Blend(m_theme.border, m_theme.accentText, t * 0.3f), 1.0f);
    g.DrawEllipse(&knobEdge, knobX, knobY, knobD, knobD);
}

void MainWindow::DrawSlider(Graphics& g, const RectF& rowRect, const RectF& trackRect,
                             const RectF& valueRect, const std::wstring& label, int percent,
                             int hoverId, int valueHoverId, float labelWidth, int tooltipGroup)
{
    const float hoverTrack = Hover(hoverId);
    const float hoverValue = (valueHoverId != CtlNone) ? Hover(valueHoverId) : 0.0f;
    if (hoverTrack > 0.01f)
        FillRound(g, RectF(rowRect.X + 2.0f, rowRect.Y + 2.0f, rowRect.Width - 4.0f, rowRect.Height - 4.0f),
                  7.0f, Fade(m_theme.surfaceHover, hoverTrack * 0.55f));

    float labelW = labelWidth - 8.0f;
    if (tooltipGroup != CtlNone)
    {
        RectF bounds;
        g.MeasureString(label.c_str(), -1, m_fontSmall.get(), PointF(0,0), &bounds);
        float iconRight = rowRect.X + 8.0f + bounds.Width + 18.0f;
        const float maxRight = trackRect.X - 4.0f; // keep before slider track
        if (maxRight > rowRect.X + 30.0f) iconRight = std::min(iconRight, maxRight);
        // Leave room for the icon so text never renders under it.
        labelW = std::max(24.0f, (iconRight - 14.0f - 6.0f) - (rowRect.X + 8.0f));
        DrawStr(g, label, RectF(rowRect.X + 8.0f, rowRect.Y, labelW, rowRect.Height),
                 m_fontSmall.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        DrawTooltipIcon(g, tooltipGroup, rowRect, iconRight);
    }
    else
    {
        DrawStr(g, label, RectF(rowRect.X + 8.0f, rowRect.Y, labelW, rowRect.Height),
                 m_fontSmall.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
    }

    FillRound(g, trackRect, 2.5f, m_theme.track);
    const float fillW = trackRect.Width * (std::clamp(percent, 0, 100) / 100.0f);
    if (fillW > 0.5f) FillRound(g, RectF(trackRect.X, trackRect.Y, fillW, trackRect.Height), 2.5f, m_theme.accent);

    const float kx = trackRect.X + fillW;
    const float ky = trackRect.Y + trackRect.Height * 0.5f;
    SolidBrush knob(m_theme.accent);
    g.FillEllipse(&knob, kx - 6.0f, ky - 6.0f, 12.0f, 12.0f);
    StrokeRound(g, RectF(kx - 6.0f, ky - 6.0f, 12.0f, 12.0f), 6.0f, m_theme.bg, 2.0f);

    if (hoverValue > 0.01f)
        FillRound(g, RectF(valueRect.X + 2.0f, valueRect.Y + 4.0f,
                           valueRect.Width - 4.0f, valueRect.Height - 8.0f),
                  6.0f, Fade(m_theme.surfaceHover, hoverValue));

    std::wstring val = std::to_wstring(std::clamp(percent, 0, 100)) + L"%";
    DrawStr(g, val, RectF(valueRect.X + 6.0f, valueRect.Y,
                          valueRect.Width - 12.0f, valueRect.Height),
             m_fontSmall.get(), m_theme.text, StringAlignmentFar, StringAlignmentCenter);
}

void MainWindow::DrawThemeRow(Graphics& g)
{
    const float hover = Hover(CtlTheme);
    if (hover > 0.01f) FillRound(g, m_themeRowRect, 8.0f, Fade(m_theme.surfaceHover, hover));

    DrawStr(g, L"Theme",
            RectF(m_themeRowRect.X + 6.0f, m_themeRowRect.Y, m_themeRowRect.Width - 146.0f, m_themeRowRect.Height),
            m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
    {
        RectF b; g.MeasureString(L"Theme", -1, m_fontBody.get(), PointF(0,0), &b);
        DrawTooltipIcon(g, CtlTheme, m_themeRowRect, m_themeRowRect.X + 6.0f + b.Width + 18.0f);
    }

    const Color pillFill = Blend(m_theme.bg, m_theme.surfaceAlt, hover);
    const Color pillEdge = Blend(m_theme.borderSoft, m_theme.accent, hover * 0.6f);
    FillRound(g, m_themePillRect, 7.0f, pillFill);
    StrokeRound(g, m_themePillRect, 7.0f, pillEdge, 1.0f);

    // Small mode icon (moon / sun / monitor) using Segoe MDL2 Assets.
    const float iconSize = 14.0f;
    const RectF iconRect(m_themePillRect.X + 10.0f,
                         m_themePillRect.Y + (m_themePillRect.Height - iconSize) * 0.5f,
                         iconSize, iconSize);
    // 0=System, 1=Light, 2=Dark
    const wchar_t* glyph = (m_themeMode == 1) ? L"\xE706" : (m_themeMode == 2 ? L"\xE708" : L"\xE770");
    Font iconFont(L"Segoe MDL2 Assets", 10.0f, FontStyleRegular, UnitPoint);
    DrawStr(g, glyph, iconRect, &iconFont, m_theme.text, StringAlignmentCenter, StringAlignmentCenter);

    DrawStr(g, ThemeModeName(m_themeMode),
            RectF(m_themePillRect.X + 30.0f, m_themePillRect.Y, m_themePillRect.Width - 38.0f, m_themePillRect.Height),
            m_fontSmall.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
}

void MainWindow::DrawSettingsIcon(Graphics& g, const RectF& rect)
{
    const float fade = Hover(CtlSettingsButton);
    if (fade > 0.01f)
    {
        FillRound(g, rect, 8.0f, Fade(m_theme.surfaceHover, fade));
        StrokeRound(g, rect, 8.0f, Fade(m_theme.borderSoft, fade), 1.0f);
    }

    Bitmap* icon = m_showSettings ? m_iconClose.get() : m_iconSettings.get();
    const float pad = 6.0f;
    RectF iconRect(rect.X + pad, rect.Y + pad, rect.Width - pad * 2.0f, rect.Height - pad * 2.0f);
    DrawIcon(g, icon, iconRect, m_theme.text, 0.82f + 0.18f * fade);
}

void MainWindow::DrawSettingsView(Graphics& g)
{
    const float left = m_settingsContentRect.X;
    (void)left;
    g.SetClip(m_settingsContentRect);

    auto drawCard = [&](const RectF& card)
    {
        DrawSoftShadow(g, card, 12.0f, m_theme.shadow);
        FillRound(g, card, 12.0f, m_theme.surface);
        StrokeRound(g, card, 12.0f, m_theme.borderSoft, 1.0f);
    };
    auto drawHeader = [&](const RectF& card, Bitmap* icon, const wchar_t* title)
    {
        DrawIcon(g, icon, RectF(card.X + 14.0f, card.Y + 14.0f, 16.0f, 16.0f), m_theme.textDim, 0.9f);
        DrawStr(g, title, RectF(card.X + 38.0f, card.Y + 12.0f, card.Width - 52.0f, 18.0f),
                m_fontBold.get(), m_theme.textDim);
    };

#if BTAR_VOLUME_FEATURES
    // Volume Extras
    drawCard(m_cardProfiles);
    drawHeader(m_cardProfiles, m_iconSettings.get(), L"Volume Extras");
    DrawToggle(g, m_profilesEnableRect, L"Enable volume profiles", m_profilesEnabled,
               CtlProfilesEnabled, m_animProfilesEnabled, CtlProfilesEnabled);
    DrawToggle(g, m_systemAudioEnableRect, L"System audio control", m_systemAudioEnabled,
               CtlSystemAudioEnabled, m_animSystemAudioEnabled, CtlSystemAudioEnabled);

    // Audio
    drawCard(m_cardAudio);
    drawHeader(m_cardAudio, m_iconVolume.get(), L"Audio");

    if (m_profilesEnabled)
    {
        // Profile selector row
        const float hoverP = Hover(CtlProfilePill);
        DrawStr(g, L"Profile",
                RectF(m_profileRowRect.X + 6.0f, m_profileRowRect.Y, 70.0f, m_profileRowRect.Height),
                m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        {
            RectF b; g.MeasureString(L"Profile", -1, m_fontBody.get(), PointF(0,0), &b);
            DrawTooltipIcon(g, CtlProfilePill, m_profileRowRect, m_profileRowRect.X + 6.0f + b.Width + 18.0f);
        }

        FillRound(g, m_profilePillRect, 7.0f, Blend(m_theme.bg, m_theme.surfaceAlt, hoverP));
        StrokeRound(g, m_profilePillRect, 7.0f,
                    m_profileOpen ? m_theme.accent : Blend(m_theme.borderSoft, m_theme.border, hoverP), 1.0f);
        std::wstring selectedName = L"Custom";
        if (m_profileSelected >= 0 && m_profileSelected < static_cast<int>(m_profileNames.size()))
            selectedName = m_profileNames[static_cast<size_t>(m_profileSelected)];
        DrawStr(g, selectedName,
                RectF(m_profilePillRect.X + 10.0f, m_profilePillRect.Y, m_profilePillRect.Width - 30.0f, m_profilePillRect.Height),
                m_fontSmall.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        // chevron
        const RectF chev(m_profilePillRect.GetRight() - 20.0f, m_profilePillRect.Y + (m_profilePillRect.Height - 12.0f) * 0.5f, 12.0f, 12.0f);
        DrawIconRotated(g, m_iconChevron.get(), chev, m_theme.textDim, 180.0f * EaseOutCubic(m_profileAnim), 0.85f);

        auto drawBtnBase = [&](const RectF& r, int id, const Color& borderTint) {
            const float h = Hover(id);
            FillRound(g, r, 7.0f, Blend(m_theme.surfaceAlt, m_theme.surfaceHover, h));
            StrokeRound(g, r, 7.0f, Blend(m_theme.borderSoft, borderTint, h * 0.5f), 1.0f);
        };
        // Plus
        {
            drawBtnBase(m_profileAddRect, CtlProfileAdd, m_theme.border);
            Pen pen(m_theme.text, 1.6f);
            pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
            const float cx = m_profileAddRect.X + m_profileAddRect.Width * 0.5f;
            const float cy = m_profileAddRect.Y + m_profileAddRect.Height * 0.5f;
            g.DrawLine(&pen, cx - 5.0f, cy, cx + 5.0f, cy);
            g.DrawLine(&pen, cx, cy - 5.0f, cx, cy + 5.0f);
        }
        // Pencil (override)
        {
            drawBtnBase(m_profileEditRect, CtlProfileEdit, m_theme.border);
            Pen pen(m_theme.text, 1.5f);
            pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
            const float x = m_profileEditRect.X + m_profileEditRect.Width * 0.5f;
            const float y = m_profileEditRect.Y + m_profileEditRect.Height * 0.5f;
            g.DrawLine(&pen, x - 5.0f, y + 4.0f, x + 3.5f, y - 4.5f);
            g.DrawLine(&pen, x + 3.5f, y - 4.5f, x + 5.5f, y - 2.5f);
            g.DrawLine(&pen, x + 5.5f, y - 2.5f, x - 3.0f, y + 6.0f);
            g.DrawLine(&pen, x - 3.0f, y + 6.0f, x - 5.0f, y + 4.0f);
            g.DrawLine(&pen, x + 1.5f, y - 2.5f, x + 3.5f, y - 0.5f);
        }
        // Trash
        {
            const float h = Hover(CtlProfileDelete);
            FillRound(g, m_profileDeleteRect, 7.0f, Blend(m_theme.surfaceAlt, m_theme.surfaceHover, h));
            StrokeRound(g, m_profileDeleteRect, 7.0f, Blend(m_theme.borderSoft, Color(210, 210, 80, 80), h * 0.6f), 1.0f);
            Pen pen(Color(230, 225, 95, 95), 1.4f);
            pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
            const float cx = m_profileDeleteRect.X + m_profileDeleteRect.Width * 0.5f;
            const float cy = m_profileDeleteRect.Y + m_profileDeleteRect.Height * 0.5f;
            g.DrawLine(&pen, cx - 5.5f, cy - 4.0f, cx + 5.5f, cy - 4.0f);
            g.DrawLine(&pen, cx - 2.0f, cy - 6.0f, cx + 2.0f, cy - 6.0f);
            g.DrawLine(&pen, cx - 4.0f, cy - 4.0f, cx - 3.0f, cy + 5.0f);
            g.DrawLine(&pen, cx + 4.0f, cy - 4.0f, cx + 3.0f, cy + 5.0f);
            g.DrawLine(&pen, cx - 3.0f, cy + 5.0f, cx + 3.0f, cy + 5.0f);
            g.DrawLine(&pen, cx - 1.0f, cy - 1.5f, cx - 1.0f, cy + 3.0f);
            g.DrawLine(&pen, cx + 1.5f, cy - 1.5f, cx + 1.5f, cy + 3.0f);
        }

        // Dropdown panel
        if ((m_profileOpen || m_profileAnim > 0.01f) && m_profilePanelRect.Width > 0)
        {
            const Color panel = Blend(m_theme.bg, m_theme.surface, 1.0f);
            FillRound(g, m_profilePanelRect, 8.0f, panel);
            StrokeRound(g, m_profilePanelRect, 8.0f, m_theme.border, 1.0f);
            const int optCount = std::max(1, static_cast<int>(m_profileNames.size()));
            for (int i = 0; i < static_cast<int>(m_profileOptionRects.size()); ++i)
            {
                const int idx = m_profileScroll + i;
                if (idx >= optCount) break;
                const RectF& opt = m_profileOptionRects[static_cast<size_t>(i)];
                const bool selected = (idx == m_profileSelected) && !m_profileNames.empty();
                const float hov = Hover(CtlProfileOption + i);
                if (hov > 0.01f || selected)
                    FillRound(g, RectF(opt.X + 2, opt.Y + 2, opt.Width - 4, opt.Height - 4), 6.0f,
                              selected ? Blend(m_theme.surfaceHover, m_theme.accent, 0.20f) : Fade(m_theme.surfaceHover, 0.7f));
                std::wstring name = m_profileNames.empty() ? L"No profiles yet" : m_profileNames[static_cast<size_t>(idx)];
                DrawStr(g, name, RectF(opt.X + 10.0f, opt.Y, opt.Width - 16.0f, opt.Height),
                        m_fontSmall.get(), m_profileNames.empty() ? m_theme.textDim : m_theme.text,
                        StringAlignmentNear, StringAlignmentCenter);
            }
        }
    }

    if (m_systemAudioEnabled)
    {
        const float lw = m_systemVolumeTrackRect.X - m_systemVolumeRowRect.X;
        DrawSlider(g, m_systemVolumeRowRect, m_systemVolumeTrackRect, m_systemVolumeValueRect, L"Global",
                   m_systemVolume, CtlSystemVolume, CtlSystemVolumeValue, lw, CtlSystemVolume);
    }

    {
        const float lw = m_volumeTrackRect.X - m_volumeRowRect.X;
        DrawSlider(g, m_volumeRowRect, m_volumeTrackRect, m_volumeValueRect, L"All",
                   m_volume, CtlVolume, CtlVolumeValue, lw, CtlVolume);
    }

    for (size_t slot = 0; slot < m_deviceVolumeRects.size() && slot < m_deviceVolumeIndex.size(); ++slot)
    {
        const size_t index = m_deviceVolumeIndex[slot];
        if (index >= m_devices.size()) continue;
        const float lw = m_deviceVolumeTrackRects[slot].X - m_deviceVolumeRects[slot].X;
        DrawSlider(g, m_deviceVolumeRects[slot], m_deviceVolumeTrackRects[slot],
                   m_deviceVolumeValueRects[slot], m_devices[index].name,
                   m_devices[index].volume,
                   CtlDeviceVolume + static_cast<int>(slot),
                   CtlDeviceVolumeValue + static_cast<int>(slot), lw, CtlDeviceVolume);
    }

    DrawToggle(g, m_autoToggleRect, L"Auto-adjust volume", m_autoVolume, CtlAutoVolume, m_animAuto, CtlAutoVolume);
#endif // BTAR_VOLUME_FEATURES

    // Appearance
    drawCard(m_cardAppearance);
    drawHeader(m_cardAppearance, m_iconSettings.get(), L"Appearance");
    DrawThemeRow(g);
    DrawToggle(g, m_topToggleRect, L"Always on top", m_alwaysOnTop, CtlAlwaysOnTop, m_animTop, CtlAlwaysOnTop);

#if BTAR_VOLUME_FEATURES
    // HUD corner: clickable pill that cycles bottom-right, bottom-left,
    // top-right, top-left, with a tiny live preview glyph.
    {
        const float hoverCorner = Hover(CtlMixerCorner);
        if (hoverCorner > 0.01f)
            FillRound(g, m_mixerCornerRect, 8.0f, Fade(m_theme.surfaceHover, hoverCorner));
        DrawStr(g, L"HUD corner",
                RectF(m_mixerCornerRect.X + 6.0f, m_mixerCornerRect.Y,
                      m_mixerCornerRect.Width - 146.0f, m_mixerCornerRect.Height),
                m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        {
            RectF b; g.MeasureString(L"HUD corner", -1, m_fontBody.get(), PointF(0,0), &b);
            DrawTooltipIcon(g, CtlMixerCorner, m_mixerCornerRect, m_mixerCornerRect.X + 6.0f + b.Width + 18.0f);
        }

        FillRound(g, m_mixerPillRect, 7.0f, Blend(m_theme.bg, m_theme.surfaceAlt, hoverCorner));
        StrokeRound(g, m_mixerPillRect, 7.0f, Blend(m_theme.borderSoft, m_theme.border, hoverCorner), 1.0f);
        DrawStr(g, CornerName(m_hudCorner),
                RectF(m_mixerPillRect.X + 12.0f, m_mixerPillRect.Y,
                      m_mixerPillRect.Width - 46.0f, m_mixerPillRect.Height),
                m_fontSmall.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        DrawCornerGlyph(g, RectF(m_mixerPillRect.GetRight() - 26.0f, m_mixerPillRect.Y + 6.0f, 16.0f, 16.0f),
                        m_hudCorner, m_theme.textDim);
    }
    DrawToggle(g, m_mixerInvertRect, L"Invert HUD arrow keys", m_hudInvert,
               CtlMixerInvert, m_animHudInvert, CtlMixerInvert);
#endif

    // Notifications
    drawCard(m_cardNotifications);
    drawHeader(m_cardNotifications, m_iconBell.get(), L"Notifications");
    DrawToggle(g, m_notifyConnectRect, L"Device connected or disconnected", m_notifyConnect,
               CtlNotifyConnect, m_animNotifyConnect, CtlNotifyConnect);
#if BTAR_VOLUME_FEATURES
    DrawToggle(g, m_notifyVolumeRect, L"Volume changes", m_notifyVolume,
               CtlNotifyVolume, m_animNotifyVolume, CtlNotifyVolume);
    DrawToggle(g, m_notifyMuteRect, L"Mute and unmute", m_notifyMute,
               CtlNotifyMute, m_animNotifyMute, CtlNotifyMute);
#endif

    // Maximum on screen: a compact pill that cycles 1-5. One is the default,
    // which keeps the old single-card behaviour.
    {
        const float hoverLimit = Hover(CtlNotifyLimit);
        if (hoverLimit > 0.01f)
            FillRound(g, m_notifyLimitRect, 8.0f, Fade(m_theme.surfaceHover, hoverLimit));
        DrawStr(g, L"Notification limit",
                RectF(m_notifyLimitRect.X + 6.0f, m_notifyLimitRect.Y,
                      m_notifyLimitRect.Width - 90.0f, m_notifyLimitRect.Height),
                m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        {
            RectF b; g.MeasureString(L"Notification limit", -1, m_fontBody.get(), PointF(0,0), &b);
            DrawTooltipIcon(g, CtlNotifyLimit, m_notifyLimitRect, m_notifyLimitRect.X + 6.0f + b.Width + 18.0f);
        }
        FillRound(g, m_notifyLimitPillRect, 7.0f, Blend(m_theme.bg, m_theme.surfaceAlt, hoverLimit));
        StrokeRound(g, m_notifyLimitPillRect, 7.0f,
                    Blend(m_theme.borderSoft, m_theme.border, hoverLimit), 1.0f);
        DrawStr(g, std::to_wstring(m_notifyLimit) + L" of 5",
                RectF(m_notifyLimitPillRect.X + 6.0f, m_notifyLimitPillRect.Y,
                      m_notifyLimitPillRect.Width - 12.0f, m_notifyLimitPillRect.Height),
                m_fontSmall.get(), m_theme.text, StringAlignmentCenter, StringAlignmentCenter);
    }

    // System
    drawCard(m_cardSystem);
    drawHeader(m_cardSystem, m_iconPower.get(), L"System");
    DrawToggle(g, m_autoReconnectRect, L"Auto-reconnect on launch", m_autoReconnect, CtlAutoReconnect, m_animAutoReconnect, CtlAutoReconnect);
    DrawToggle(g, m_startupRect, L"Launch on Windows startup", m_launchOnStartup, CtlStartup, m_animStartup, CtlStartup);
    DrawStr(g, L"Starts minimized to the tray when Windows starts.",
            RectF(m_startupRect.X + 6.0f, m_startupRect.GetBottom() + 4.0f, m_startupRect.Width - 12.0f, 16.0f),
            m_fontSmall.get(), m_theme.textDim);

    // Hotkeys
    drawCard(m_cardHotkeys);
    drawHeader(m_cardHotkeys, m_iconKeyboard.get(), L"Hotkeys");
    const float hkTop = m_cardHotkeys.Y + 42.0f;
    DrawStr(g, L"Click a row, then press a new key combo. Esc to cancel.",
            RectF(left + 18.0f, hkTop - 2.0f, m_cardHotkeys.Width - 36.0f, 18.0f),
            m_fontSmall.get(), m_theme.textDim);
#if BTAR_VOLUME_FEATURES
    DrawToggle(g, m_overrideMediaRect, L"Override media key to mute volume", m_overrideMediaKey,
               CtlOverrideMedia, m_animOverrideMedia, CtlOverrideMedia);
#endif
    for (size_t i = 0; i < m_hotkeys.size() && i < m_hotkeyRects.size(); ++i)
    {
        const RectF row = m_hotkeyRects[i];
        const float rowHover = Hover(CtlHotkey + static_cast<int>(i));
        const bool capturing = (m_hotkeyCaptureIndex == static_cast<int>(i));
        if (rowHover > 0.01f || capturing)
            FillRound(g, RectF(row.X + 6.0f, row.Y, row.Width - 12.0f, row.Height), 8.0f,
                      Fade(m_theme.surfaceHover, capturing ? 1.0f : rowHover));

        DrawStr(g, m_hotkeys[i].name, RectF(row.X + 14.0f, row.Y, row.Width * 0.5f, row.Height),
                 m_fontBody.get(), m_theme.text, StringAlignmentNear, StringAlignmentCenter);
        {
            RectF b; g.MeasureString(m_hotkeys[i].name.c_str(), -1, m_fontBody.get(), PointF(0,0), &b);
            DrawTooltipIcon(g, CtlHotkey, row, row.X + 14.0f + b.Width + 18.0f);
        }

        std::wstring bind = capturing ? L"Press keys..." : m_hotkeys[i].binding;
        Color bindColor = capturing ? m_theme.text : m_theme.textDim;
        RectF pill(row.GetRight() - 190.0f, row.Y + 4.0f, 176.0f, row.Height - 8.0f);
        FillRound(g, pill, 7.0f, capturing ? m_theme.surfaceAlt : m_theme.bg);
        StrokeRound(g, pill, 7.0f, capturing ? m_theme.accent : m_theme.borderSoft, 1.0f);
        DrawStr(g, bind, pill, m_fontSmall.get(), bindColor, StringAlignmentCenter, StringAlignmentCenter);
    }

    // Settings files
    drawCard(m_cardSettingsFiles);
    drawHeader(m_cardSettingsFiles, m_iconSettings.get(), L"Settings files");
    auto drawSmallBtn = [&](const RectF& r, const wchar_t* label, int id)
    {
        const float hov = Hover(id);
        const Color fill = Blend(m_theme.surfaceAlt, m_theme.surfaceHover, hov);
        FillRound(g, r, 8.0f, fill);
        StrokeRound(g, r, 8.0f, Blend(m_theme.borderSoft, m_theme.border, hov), 1.0f);
        DrawStr(g, label, RectF(r.X + 6.0f, r.Y, r.Width - 12.0f, r.Height),
                m_fontSmall.get(), m_theme.text, StringAlignmentCenter, StringAlignmentCenter);
    };
    drawSmallBtn(m_exportSettingsRect, L"Export settings", CtlSettingsExport);
    drawSmallBtn(m_importSettingsRect, L"Import settings", CtlSettingsImport);

    // About (separate card, below everything)
    drawCard(m_cardAbout);
    const float aboutX = m_cardAbout.X + 18.0f;
    const float aboutW = m_cardAbout.Width - 36.0f;
    DrawStr(g, APP_NAME, RectF(aboutX, m_cardAbout.Y + 14.0f, aboutW, 26.0f),
            m_fontTitle.get(), m_theme.text);
    DrawStr(g, std::wstring(L"Version ") + APP_VERSION,
            RectF(aboutX, m_cardAbout.Y + 42.0f, aboutW, 16.0f),
            m_fontSmall.get(), m_theme.textDim);
    Pen divPen(m_theme.borderSoft, 1.0f);
    g.DrawLine(&divPen, aboutX, m_cardAbout.Y + 64.0f, aboutX + aboutW, m_cardAbout.Y + 64.0f);
    DrawStr(g, L"Made with <3 by Aroosh (arooshbd2122 on GitHub)",
            RectF(aboutX, m_cardAbout.Y + 72.0f, aboutW, 34.0f),
            m_fontSmall.get(), m_theme.textDim, StringAlignmentNear, StringAlignmentNear, true);

    // Scrollbars are intentionally hidden; soft edge fades hint at overflow.
    const float maxScroll = std::max(0.0f, m_settingsContentH - m_settingsContentRect.Height + 8.0f);
    if (m_settingsScrollDisplay > 0.5f)
        DrawVerticalFade(g, RectF(m_settingsContentRect.X, m_settingsContentRect.Y,
                                  m_settingsContentRect.Width, 20.0f), true, m_theme.bg);
    if (m_settingsScrollDisplay < maxScroll - 0.5f)
        DrawVerticalFade(g, RectF(m_settingsContentRect.X, m_settingsContentRect.GetBottom() - 20.0f,
                                  m_settingsContentRect.Width, 20.0f), false, m_theme.bg);

    g.ResetClip();
}

void MainWindow::DrawFooter(Graphics& g)
{
    const float left = m_listRect.X;
    const float w = m_listRect.Width;
    const float y = m_primaryRect.GetBottom() + 12.0f;
    const RectF rect(left, y, w, 34.0f);
    DrawStr(g, m_hint, rect, m_fontSmall.get(), m_theme.textDim, StringAlignmentNear, StringAlignmentNear, true);
}

// --- input ---------------------------------------------------------------

int MainWindow::VolumeFromX(const RectF& track, float logicalX)
{
    if (track.Width <= 0.0f) return 0;
    const float t = (logicalX - track.X) / track.Width;
    return std::clamp(static_cast<int>(std::lround(t * 100.0f)), 0, 100);
}

void MainWindow::ApplyDeviceVolumeInput(size_t index, int percent)
{
    if (index >= m_devices.size()) return;
    const int v = std::clamp(percent, 0, 100);
    DeviceRow& row = m_devices[index];
    if (v > 0) row.previousVolume = v;
    if (row.volume == v) return;
    row.volume = v;
    if (m_onDeviceVolume) m_onDeviceVolume(row.id, v);
    // Invalidate just the device slider row when possible.
    bool found = false;
    for (size_t slot = 0; slot < m_deviceVolumeIndex.size() && slot < m_deviceVolumeRects.size(); ++slot)
    {
        if (m_deviceVolumeIndex[slot] == index)
        {
            InvalidateArea(m_deviceVolumeRects[slot]);
            found = true;
            break;
        }
    }
    if (!found) Invalidate();
}

int MainWindow::DeviceVolumeIndexAt(const PointF& pt, bool trackOnly) const
{
    for (size_t slot = 0; slot < m_deviceVolumeRects.size() && slot < m_deviceVolumeIndex.size(); ++slot)
    {
        if (trackOnly)
        {
            RectF hit = m_deviceVolumeTrackRects[slot];
            hit.Inflate(8.0f, 10.0f);
            if (hit.Contains(pt)) return static_cast<int>(m_deviceVolumeIndex[slot]);
        }
        else if (m_deviceVolumeRects[slot].Contains(pt))
        {
            return static_cast<int>(m_deviceVolumeIndex[slot]);
        }
    }
    return -1;
}

void MainWindow::OnMouseMove(int x, int y)
{
    Layout();
    const PointF pt = ToLogical(x, y);

    if (!m_trackingMouse)
    {
        TRACKMOUSEEVENT track{}; track.cbSize = sizeof(track); track.dwFlags = TME_LEAVE; track.hwndTrack = m_hwnd;
        TrackMouseEvent(&track);
        m_trackingMouse = true;
    }

    if (m_dragVolumeId == CtlVolume)
    {
        ApplyVolumeInput(VolumeFromX(m_volumeTrackRect, pt.X));
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return;
    }
    if (m_dragVolumeId == CtlSystemVolume)
    {
        const int v = VolumeFromX(m_systemVolumeTrackRect, pt.X);
        m_systemVolume = v;
        if (v > 0) m_systemVolumePrevious = v;
        if (m_onSystemVolume) m_onSystemVolume(v);
        Invalidate();
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return;
    }
    if (m_dragVolumeId >= CtlDeviceVolume && m_dragVolumeId < CtlDeviceVolume + 64)
    {
        const size_t slot = static_cast<size_t>(m_dragVolumeId - CtlDeviceVolume);
        if (slot < m_deviceVolumeTrackRects.size() && slot < m_deviceVolumeIndex.size())
            ApplyDeviceVolumeInput(m_deviceVolumeIndex[slot],
                                   VolumeFromX(m_deviceVolumeTrackRects[slot], pt.X));
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return;
    }

    int hover = CtlNone;
    if (m_settingsBtnRect.Contains(pt))
    {
        hover = CtlSettingsButton;
    }
    else if (m_showSettings)
    {
        if (hover == CtlNone && m_profileOpen && m_profilePanelRect.Contains(pt))
        {
            for (size_t i = 0; i < m_profileOptionRects.size(); ++i)
            {
                if (m_profileOptionRects[i].Contains(pt))
                {
                    hover = CtlProfileOption + static_cast<int>(i);
                    break;
                }
            }
        }

        if (hover == CtlNone)
        {
            if (m_profilesEnableRect.Contains(pt)) hover = CtlProfilesEnabled;
            else if (m_systemAudioEnableRect.Contains(pt)) hover = CtlSystemAudioEnabled;
            else if (m_profilePillRect.Contains(pt)) hover = CtlProfilePill;
            else if (m_profileAddRect.Contains(pt)) hover = CtlProfileAdd;
            else if (m_profileEditRect.Contains(pt)) hover = CtlProfileEdit;
            else if (m_profileDeleteRect.Contains(pt)) hover = CtlProfileDelete;
            else if (m_autoToggleRect.Contains(pt)) hover = CtlAutoVolume;
            else if (m_topToggleRect.Contains(pt)) hover = CtlAlwaysOnTop;
            else if (m_autoReconnectRect.Contains(pt)) hover = CtlAutoReconnect;
            else if (m_startupRect.Contains(pt)) hover = CtlStartup;
            else if (m_overrideMediaRect.Contains(pt)) hover = CtlOverrideMedia;
            else if (m_mixerCornerRect.Contains(pt)) hover = CtlMixerCorner;
            else if (m_mixerInvertRect.Contains(pt)) hover = CtlMixerInvert;
            else if (m_notifyConnectRect.Contains(pt)) hover = CtlNotifyConnect;
            else if (m_notifyVolumeRect.Contains(pt)) hover = CtlNotifyVolume;
            else if (m_notifyMuteRect.Contains(pt)) hover = CtlNotifyMute;
            else if (m_notifyLimitRect.Contains(pt)) hover = CtlNotifyLimit;
            else if (m_exportSettingsRect.Contains(pt)) hover = CtlSettingsExport;
            else if (m_importSettingsRect.Contains(pt)) hover = CtlSettingsImport;
            else if (m_themeRowRect.Contains(pt)) hover = CtlTheme;
            else if (m_systemAudioEnabled && m_systemVolumeValueRect.Contains(pt)) hover = CtlSystemVolumeValue;
            else if (m_volumeValueRect.Contains(pt)) hover = CtlVolumeValue;
            else
            {
                RectF sysHit = m_systemVolumeTrackRect;
                sysHit.Inflate(8.0f, 10.0f);
                if (m_systemAudioEnabled && (sysHit.Contains(pt) || m_systemVolumeRowRect.Contains(pt)))
                    hover = CtlSystemVolume;
                else
                {
                    RectF volHit = m_volumeTrackRect;
                    volHit.Inflate(8.0f, 10.0f);
                    if (volHit.Contains(pt) || m_volumeRowRect.Contains(pt)) hover = CtlVolume;
                }
            }

            if (hover == CtlNone)
            {
                for (size_t slot = 0; slot < m_deviceVolumeValueRects.size(); ++slot)
                {
                    if (m_deviceVolumeValueRects[slot].Contains(pt))
                    {
                        hover = CtlDeviceVolumeValue + static_cast<int>(slot);
                        break;
                    }
                }
            }
            if (hover == CtlNone)
            {
                for (size_t slot = 0; slot < m_deviceVolumeRects.size(); ++slot)
                {
                    RectF hit = m_deviceVolumeTrackRects[slot];
                    hit.Inflate(8.0f, 10.0f);
                    if (hit.Contains(pt) || m_deviceVolumeRects[slot].Contains(pt))
                    {
                        hover = CtlDeviceVolume + static_cast<int>(slot);
                        break;
                    }
                }
            }

            if (hover == CtlNone)
            {
                for (size_t i = 0; i < m_hotkeyRects.size(); ++i)
                {
                    if (m_hotkeyRects[i].Contains(pt))
                    {
                        hover = CtlHotkey + static_cast<int>(i);
                        break;
                    }
                }
            }
        }
    }
    else
    {
        if (PrimaryEnabled() && m_primaryRect.Contains(pt)) hover = CtlPrimary;
        else if (RefreshEnabled() && m_refreshRect.Contains(pt)) hover = CtlRefresh;
        else if (m_listRect.Contains(pt))
        {
            for (size_t i = 0; i < m_rowRects.size(); ++i)
            {
                if (m_rowRects[i].Contains(pt))
                {
                    hover = CtlDeviceRow + static_cast<int>(i);
                    break;
                }
            }
        }
    }

    SetHoverId(hover);

    // Tooltip: show when hovering a '?' icon.
    int tipGroup = CtlNone;
    for (const auto& hit : m_tooltipHits)
    {
        if (hit.rect.Contains(pt)) { tipGroup = hit.group; break; }
    }
    if (tipGroup != CtlNone) UpdateTooltip(tipGroup, pt);
    else UpdateTooltip(CtlNone, pt);

    SetCursor(LoadCursorW(nullptr, (tipGroup != CtlNone || IsHandControl(hover)) ? IDC_HAND : IDC_ARROW));
}

void MainWindow::OnLButtonDown(int x, int y)
{
    Layout();
    SetFocus(m_hwnd);
    HideTooltip();
    const PointF pt = ToLogical(x, y);

    if (m_showSettings)
    {
        // Clicking outside the open theme panel dismisses it first.
        if (m_themeOpen)
        {
            const bool onTheme = m_themeRowRect.Contains(pt) || m_themePanelRect.Contains(pt);
            if (!onTheme)
            {
                m_themeOpen = false;
                EnsureAnimTimer();
            }
        }

        if (m_systemAudioEnabled && m_systemVolumeValueRect.Contains(pt))
        {
            const int restore = m_systemVolumePrevious > 0 ? m_systemVolumePrevious : 100;
            const int next = (m_systemVolume > 0) ? 0 : restore;
            m_systemVolume = next;
            if (next > 0) m_systemVolumePrevious = next;
            if (m_onSystemVolume) m_onSystemVolume(next);
            Invalidate();
            return;
        }

        if (m_systemAudioEnabled)
        {
            RectF sysHit = m_systemVolumeTrackRect;
            sysHit.Inflate(8.0f, 10.0f);
            if (sysHit.Contains(pt))
            {
                m_dragVolumeId = CtlSystemVolume;
                SetCapture(m_hwnd);
                const int v = VolumeFromX(m_systemVolumeTrackRect, pt.X);
                m_systemVolume = v;
                if (v > 0) m_systemVolumePrevious = v;
                if (m_onSystemVolume) m_onSystemVolume(v);
                Invalidate();
                return;
            }
        }

        if (m_volumeValueRect.Contains(pt))
        {
            ToggleVolumeMute();
            return;
        }

        RectF volHit = m_volumeTrackRect;
        volHit.Inflate(8.0f, 10.0f);
        if (volHit.Contains(pt))
        {
            m_dragVolumeId = CtlVolume;
            SetCapture(m_hwnd);
            ApplyVolumeInput(VolumeFromX(m_volumeTrackRect, pt.X));
            return;
        }

        for (size_t slot = 0; slot < m_deviceVolumeValueRects.size() && slot < m_deviceVolumeIndex.size(); ++slot)
        {
            if (!m_deviceVolumeValueRects[slot].Contains(pt)) continue;
            const size_t index = m_deviceVolumeIndex[slot];
            const int restore = m_devices[index].previousVolume > 0 ? m_devices[index].previousVolume : 100;
            ApplyDeviceVolumeInput(index, m_devices[index].volume > 0 ? 0 : restore);
            return;
        }

        for (size_t slot = 0; slot < m_deviceVolumeTrackRects.size() && slot < m_deviceVolumeIndex.size(); ++slot)
        {
            RectF hit = m_deviceVolumeTrackRects[slot];
            hit.Inflate(8.0f, 10.0f);
            if (!hit.Contains(pt)) continue;
            m_dragVolumeId = CtlDeviceVolume + static_cast<int>(slot);
            SetCapture(m_hwnd);
            ApplyDeviceVolumeInput(m_deviceVolumeIndex[slot],
                                   VolumeFromX(m_deviceVolumeTrackRects[slot], pt.X));
            return;
        }
    }
    else
    {
        m_downPrimary = PrimaryEnabled() && m_primaryRect.Contains(pt);
        m_downRefresh = RefreshEnabled() && m_refreshRect.Contains(pt);
        if (!m_downPrimary && !m_downRefresh && m_listRect.Contains(pt))
        {
            for (size_t i = 0; i < m_rowRects.size(); ++i)
                if (m_rowRects[i].Contains(pt)) { SelectIndex(i); break; }
        }
    }
    Invalidate();
}

void MainWindow::OnLButtonUp(int x, int y)
{
    Layout();
    HideTooltip();
    const PointF pt = ToLogical(x, y);

    if (m_dragVolumeId == CtlVolume)
    {
        ApplyVolumeInput(VolumeFromX(m_volumeTrackRect, pt.X));
        m_dragVolumeId = CtlNone;
        ReleaseCapture();
        return;
    }
    if (m_dragVolumeId >= CtlDeviceVolume && m_dragVolumeId < CtlDeviceVolume + 64)
    {
        const size_t slot = static_cast<size_t>(m_dragVolumeId - CtlDeviceVolume);
        if (slot < m_deviceVolumeTrackRects.size() && slot < m_deviceVolumeIndex.size())
            ApplyDeviceVolumeInput(m_deviceVolumeIndex[slot],
                                   VolumeFromX(m_deviceVolumeTrackRects[slot], pt.X));
        m_dragVolumeId = CtlNone;
        ReleaseCapture();
        return;
    }

    // Settings button toggles view
    if (m_settingsBtnRect.Contains(pt))
    {
        CancelHotkeyCapture();
        m_showSettings = !m_showSettings;
        m_themeOpen = false;
        m_profileOpen = false;
        m_settingsScroll = 0;
        m_downPrimary = m_downRefresh = false;
        m_settingsAnim = 0.0f;
        EnsureAnimTimer();
        Invalidate();
        return;
    }

    if (m_showSettings)
    {
        if (m_profilesEnableRect.Contains(pt))
        {
            m_profilesEnabled = !m_profilesEnabled;
            if (!m_profilesEnabled) m_profileOpen = false;
            m_layoutDirty = true;
            EnsureAnimTimer();
            if (m_onProfilesEnabled) m_onProfilesEnabled(m_profilesEnabled);
            Invalidate();
            return;
        }

        if (m_systemAudioEnableRect.Contains(pt))
        {
            m_systemAudioEnabled = !m_systemAudioEnabled;
            m_layoutDirty = true;
            EnsureAnimTimer();
            if (m_onSystemAudioEnabled) m_onSystemAudioEnabled(m_systemAudioEnabled);
            Invalidate();
            return;
        }

        if (m_profilePillRect.Contains(pt))
        {
            if (!m_profileNames.empty())
            {
                m_profileOpen = !m_profileOpen;
                if (m_profileOpen) m_themeOpen = false;
            }
            else
            {
                m_profileOpen = false;
            }
            if (!m_profileOpen) m_profileAnim = 0.0f; // snap closed so layout shrinks immediately
            m_layoutDirty = true;
            EnsureAnimTimer();
            Invalidate();
            return;
        }
        if (m_profileOpen)
        {
            for (size_t i = 0; i < m_profileOptionRects.size(); ++i)
            {
                if (m_profileOptionRects[i].Contains(pt))
                {
                    const int idx = m_profileScroll + static_cast<int>(i);
                    if (!m_profileNames.empty() && idx >= 0 && idx < static_cast<int>(m_profileNames.size()))
                    {
                        m_profileSelected = idx;
                        if (m_onProfileSelect) m_onProfileSelect(m_profileSelected);
                    }
                    m_profileOpen = false;
                    m_profileAnim = 0.0f; // snap closed
                    m_layoutDirty = true;
                    EnsureAnimTimer();
                    Invalidate();
                    return;
                }
            }
            // Keep dropdown open unless user clicks pill/option (avoids flicker/ghost close).
        }

        if (m_profileAddRect.Contains(pt))
        {
            if (m_onProfileAdd) m_onProfileAdd();
            return;
        }
        if (m_profileEditRect.Contains(pt))
        {
            if (m_profileSelected >= 0 && m_onProfileOverride) m_onProfileOverride(m_profileSelected);
            return;
        }
        if (m_profileDeleteRect.Contains(pt))
        {
            if (m_profileSelected >= 0 && m_onProfileDelete) m_onProfileDelete(m_profileSelected);
            return;
        }

        if (m_themeRowRect.Contains(pt) || m_themePillRect.Contains(pt))
        {
            m_themeMode = (m_themeMode + 1) % 3;
            m_themeOpen = false;
            m_layoutDirty = true;
            RefreshSystemTheme();
            ApplyTheme();
            if (m_onThemeMode) m_onThemeMode(m_themeMode);
            Invalidate();
            return;
        }
        if (m_autoToggleRect.Contains(pt))
        {
            m_autoVolume = !m_autoVolume;
            EnsureAnimTimer();
            if (m_onAutoVolume) m_onAutoVolume(m_autoVolume);
        }
        else if (m_topToggleRect.Contains(pt))
        {
            m_alwaysOnTop = !m_alwaysOnTop;
            EnsureAnimTimer();
            if (m_hwnd)
                SetWindowPos(m_hwnd, m_alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (m_onTopmost) m_onTopmost(m_alwaysOnTop);
        }
        else if (m_mixerCornerRect.Contains(pt))
        {
            m_hudCorner = (m_hudCorner + 1) % 4;
            EnsureAnimTimer();
            if (m_onHudCorner) m_onHudCorner(m_hudCorner);
        }
        else if (m_mixerInvertRect.Contains(pt))
        {
            m_hudInvert = !m_hudInvert;
            EnsureAnimTimer();
            if (m_onHudInvert) m_onHudInvert(m_hudInvert);
        }
        else if (m_notifyConnectRect.Contains(pt))
        {
            m_notifyConnect = !m_notifyConnect;
            EnsureAnimTimer();
            if (m_onNotifyPref) m_onNotifyPref(0, m_notifyConnect);
        }
        else if (m_notifyVolumeRect.Contains(pt))
        {
            m_notifyVolume = !m_notifyVolume;
            EnsureAnimTimer();
            if (m_onNotifyPref) m_onNotifyPref(1, m_notifyVolume);
        }
        else if (m_notifyMuteRect.Contains(pt))
        {
            m_notifyMute = !m_notifyMute;
            EnsureAnimTimer();
            if (m_onNotifyPref) m_onNotifyPref(2, m_notifyMute);
        }
        else if (m_notifyLimitRect.Contains(pt))
        {
            m_notifyLimit = m_notifyLimit >= 5 ? 1 : m_notifyLimit + 1;
            Invalidate();
            if (m_onNotifyLimit) m_onNotifyLimit(m_notifyLimit);
        }
        else if (m_exportSettingsRect.Contains(pt))
        {
            if (m_onSettingsFile) m_onSettingsFile(0);
        }
        else if (m_importSettingsRect.Contains(pt))
        {
            if (m_onSettingsFile) m_onSettingsFile(1);
        }
        else if (m_autoReconnectRect.Contains(pt))
        {
            m_autoReconnect = !m_autoReconnect;
            EnsureAnimTimer();
            if (m_onAutoReconnect) m_onAutoReconnect(m_autoReconnect);
        }
        else if (m_startupRect.Contains(pt))
        {
            m_launchOnStartup = !m_launchOnStartup;
            EnsureAnimTimer();
            if (m_onLaunchOnStartup) m_onLaunchOnStartup(m_launchOnStartup);
        }
        else if (m_overrideMediaRect.Contains(pt))
        {
            m_overrideMediaKey = !m_overrideMediaKey;
            EnsureAnimTimer();
            if (m_onOverrideMedia) m_onOverrideMedia(m_overrideMediaKey);
        }
        else
        {
            for (size_t i = 0; i < m_hotkeyRects.size(); ++i)
            {
                if (m_hotkeyRects[i].Contains(pt))
                {
                    m_hotkeyCaptureIndex = static_cast<int>(i);
                    if (m_onHotkeyRebind) m_onHotkeyRebind(static_cast<int>(i));
                    break;
                }
            }
        }
        Invalidate();
        return;
    }

    const bool wasPrimary = m_downPrimary;
    const bool wasRefresh = m_downRefresh;
    m_downPrimary = false;
    m_downRefresh = false;

    if (wasPrimary && PrimaryEnabled() && m_primaryRect.Contains(pt))
        InvokePrimary();
    else if (wasRefresh && RefreshEnabled() && m_refreshRect.Contains(pt) && m_onRefresh)
        m_onRefresh();

    Invalidate();
}

void MainWindow::OnMouseWheel(int delta)
{
    Layout();
    POINT pt{}; GetCursorPos(&pt); ScreenToClient(m_hwnd, &pt);
    const PointF logical = ToLogical(pt.x, pt.y);

    if (m_showSettings)
    {
        // Scroll profile dropdown when open and hovered.
        if (m_profileOpen && m_profilePanelRect.Contains(logical))
        {
            const int optCount = std::max(1, static_cast<int>(m_profileNames.size()));
            const int maxVisible = 5;
            const int maxScroll = std::max(0, optCount - std::min(optCount, maxVisible));
            if (maxScroll > 0)
            {
                m_profileScroll -= (delta / WHEEL_DELTA);
                m_profileScroll = std::clamp(m_profileScroll, 0, maxScroll);
                m_layoutDirty = true;
                Invalidate();
            }
            return;
        }

        if (!m_settingsContentRect.Contains(logical)) return;
        const float maxScroll = std::max(0.0f, m_settingsContentH - m_settingsContentRect.Height + 8.0f);
        m_settingsScroll -= (delta / WHEEL_DELTA) * 30;
        m_settingsScroll = std::clamp(m_settingsScroll, 0, static_cast<int>(std::lround(maxScroll)));
        EnsureAnimTimer();
        Invalidate();
        return;
    }

    if (!m_listRect.Contains(logical) || MaxScroll() <= 0) return;
    m_scroll -= (delta / WHEEL_DELTA) * static_cast<int>(kRowStep);
    m_scroll = std::clamp(m_scroll, 0, MaxScroll());
    SetHoverId(CtlNone);
    HideTooltip();
    EnsureAnimTimer();
    Invalidate();
}

void MainWindow::OnKeyDown(WPARAM key)
{
    if (m_hotkeyCaptureIndex >= 0)
    {
        if (key == VK_ESCAPE)
        {
            CancelHotkeyCapture();
            return;
        }
        if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU || key == VK_LWIN || key == VK_RWIN)
            return;

        UINT mods = MOD_NOREPEAT;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
        if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;

        // Global single-letter hotkeys steal the key from every app, so a
        // capture needs a modifier (function keys are fine on their own).
        const bool functionKey = key >= VK_F1 && key <= VK_F24;
        if ((mods & (MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN)) == 0 && !functionKey)
            return;

        const int index = m_hotkeyCaptureIndex;
        m_hotkeyCaptureIndex = -1;
        if (m_onHotkeyCaptured) m_onHotkeyCaptured(index, mods, static_cast<UINT>(key));
        Invalidate();
        return;
    }

    if (m_showSettings)
    {
        if (key == VK_ESCAPE)
        {
            HideTooltip();
            if (m_themeOpen)
            {
                m_themeOpen = false;
            }
            else
            {
                m_showSettings = false;
                m_settingsAnim = 0.0f;
            }
            EnsureAnimTimer();
            Invalidate();
        }
        return;
    }

    auto selected = SelectedIndex();
    switch (key)
    {
    case VK_DOWN:
        if (!m_devices.empty()) SelectIndex(selected ? std::min(selected.value() + 1, m_devices.size() - 1) : 0);
        break;
    case VK_UP:
        if (!m_devices.empty()) SelectIndex(selected && *selected > 0 ? *selected - 1 : 0);
        break;
    case VK_RETURN:
    case VK_SPACE:
        InvokePrimary();
        break;
    case 'R':
        if (RefreshEnabled() && m_onRefresh) m_onRefresh();
        break;
    default:
        break;
    }
}

void MainWindow::InvokePrimary()
{
    if (!PrimaryEnabled()) return;
    const DeviceRow* selected = SelectedDevice();
    if (!selected || !m_onToggleDevice) return;
    const std::wstring deviceId = selected->id;
    m_onToggleDevice(deviceId);
}

void MainWindow::CancelHotkeyCapture()
{
    if (m_hotkeyCaptureIndex < 0) return;
    m_hotkeyCaptureIndex = -1;
    if (m_onHotkeyCancel) m_onHotkeyCancel();
    Invalidate();
}

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
    {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) return self->HandleMessage(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_GETMINMAXINFO:
    {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        if (m_fixedW > 0 && m_fixedH > 0)
        {
            mmi->ptMinTrackSize.x = m_fixedW;
            mmi->ptMinTrackSize.y = m_fixedH;
            mmi->ptMaxTrackSize.x = m_fixedW;
            mmi->ptMaxTrackSize.y = m_fixedH;
        }
        return 0;
    }
    case WM_SIZE:
        UpdateBackBuffer();
        Invalidate();
        return 0;
    case WM_DPICHANGED:
    {
        m_dpi = HIWORD(wParam);
        CreateFonts();
        auto* suggested = reinterpret_cast<RECT*>(lParam);
        if (suggested)
        {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        m_minW = 0; m_minH = 0; // will be recalculated on next Create-like sizing; min still enforced by stored default
        {
            const UINT dpi = m_dpi ? m_dpi : 96;
            RECT def{0,0,(LONG)std::lround(480.0f*dpi/96.0f),(LONG)std::lround(620.0f*dpi/96.0f)};
            AdjustWindowRectExForDpi(&def, (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE), dpi);
            m_minW = def.right-def.left; m_minH = def.bottom-def.top;
            if (m_defaultW == 0) { m_defaultW = m_minW; m_defaultH = m_minH; }
        }
        UpdateBackBuffer();
        m_layoutDirty = true;
        Invalidate();
        return 0;
    }
    case WM_MOUSEMOVE: OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)); return 0;
    case WM_MOUSELEAVE:
        m_trackingMouse = false;
        SetHoverId(CtlNone);
        HideTooltip();
        Invalidate();
        return 0;
    case WM_LBUTTONDOWN: OnLButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)); return 0;
    case WM_LBUTTONUP: OnLButtonUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)); return 0;
    case WM_LBUTTONDBLCLK:
    {
        Layout();
        const PointF pt = ToLogical(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        if (m_listRect.Contains(pt))
        {
            const size_t count = std::min(m_rowRects.size(), m_devices.size());
            for (size_t i = 0; i < count; ++i)
            {
                if (m_rowRects[i].Contains(pt))
                {
                    SelectIndex(i);
                    const std::wstring deviceId = m_devices[i].id;
                    if (m_onToggleDevice) m_onToggleDevice(deviceId);
                    break;
                }
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL: OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam)); return 0;
    case WM_TIMER:
        if (wParam == 2)
        {
            OnAnimTick();
            return 0;
        }
        if (wParam == 4)
        {
            KillTimer(hwnd, 4);
            return 0;
        }
        break;
    case WM_SETCURSOR:
        if (m_dragVolumeId != CtlNone || IsHandControl(m_hoverId))
        {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_KEYDOWN: OnKeyDown(wParam); return 0;
    case WM_CAPTURECHANGED:
        m_dragVolumeId = CtlNone;
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    {
        if (m_themeMode == 0)
        {
            const bool wasDark = m_theme.dark;
            RefreshSystemTheme();
            if (wasDark != m_theme.dark) ApplyTheme(); else Invalidate();
        }
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_MINIMIZE)
        {
            ShowWindow(hwnd, SW_HIDE);
            if (m_onMinimize) m_onMinimize();
            return 0;
        }
        if ((wParam & 0xFFF0) == SC_MAXIMIZE)
            return 0;
        break;
    case WM_CLOSE:
        if (m_onClose) { m_onClose(); return 0; }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (m_memDC) { if (m_memOldBmp) SelectObject(m_memDC, m_memOldBmp); DeleteDC(m_memDC); m_memDC = nullptr; }
        if (m_memBmp) { DeleteObject(m_memBmp); m_memBmp = nullptr; }
        ReleaseBackgroundCache();
        m_memOldBmp = nullptr; m_bmpW = m_bmpH = 0; m_hwnd = nullptr;
        PostQuitMessage(0);
        return 0;
    case WM_APP_SHOW:
        ShowFromTray();
        return 0;
    case WM_APP_INVOKE:
    {
        auto* payload = reinterpret_cast<std::function<void()>*>(lParam);
        if (payload) { (*payload)(); delete payload; }
        return 0;
    }
    default:
        break;
    }

    if (msg == WM_USER + 1) // WM_TRAYICON
    {
        if (m_trayHandler) m_trayHandler(wParam, lParam);
        return 0;
    }

    static UINT taskbarCreated = 0;
    if (taskbarCreated == 0) taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (msg == taskbarCreated)
    {
        if (m_taskbarHandler) m_taskbarHandler();
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
