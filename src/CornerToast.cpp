#include "CornerToast.h"

#include "Fonts.h"

#include <algorithm>
#include <cmath>

using namespace Gdiplus;

namespace
{
    constexpr float kShadow = 10.0f;
    constexpr float kCardW = 280.0f;
    constexpr float kCardH = 66.0f;
    constexpr float kCardRadius = 12.0f;
    constexpr float kStackGap = 8.0f;
    // The HUD window is 166 logical px tall (142 card + 2*12 shadow); leave a
    // little breathing room so a card never touches it.
    constexpr float kHudReserve = 174.0f;
    constexpr UINT_PTR kAnimTimerId = 103; // must not collide with App or HUD timers
    constexpr ULONGLONG kHoldMs = 2200;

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
                 const Color& color, StringAlignment h = StringAlignmentNear)
    {
        if (text.empty() || !font) return;
        StringFormat fmt;
        fmt.SetAlignment(h);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush brush(color);
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), font, rect, &fmt, &brush);
    }

    // Small monochrome glyph inside the badge. Every shape is drawn from a
    // 16-unit box so the icon set stays optically consistent.
    void DrawGlyph(Graphics& g, ToastKind kind, const RectF& box, const Color& color)
    {
        const float u = box.Width / 16.0f;
        auto X = [&](float v) { return box.X + v * u; };
        auto Y = [&](float v) { return box.Y + v * u; };
        Pen pen(color, std::max(1.2f, 1.5f * u));
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        pen.SetLineJoin(LineJoinRound);
        SolidBrush brush(color);

        auto speaker = [&]()
        {
            GraphicsPath path;
            path.AddLine(X(1.5f), Y(6.0f), X(5.0f), Y(6.0f));
            path.AddLine(X(5.0f), Y(6.0f), X(9.0f), Y(2.5f));
            path.AddLine(X(9.0f), Y(2.5f), X(9.0f), Y(13.5f));
            path.AddLine(X(9.0f), Y(13.5f), X(5.0f), Y(10.0f));
            path.AddLine(X(5.0f), Y(10.0f), X(1.5f), Y(10.0f));
            path.CloseFigure();
            g.FillPath(&brush, &path);
        };

        switch (kind)
        {
        case ToastKind::Mute:
        case ToastKind::Unmute:
            speaker();
            if (kind == ToastKind::Mute)
            {
                pen.SetWidth(std::max(1.3f, 1.7f * u));
                g.DrawLine(&pen, X(10.5f), Y(5.0f), X(14.5f), Y(11.0f));
                g.DrawLine(&pen, X(14.5f), Y(5.0f), X(10.5f), Y(11.0f));
            }
            else
            {
                g.DrawArc(&pen, X(9.5f), Y(5.0f), 6.0f * u, 6.0f * u, -55.0f, 110.0f);
                g.DrawArc(&pen, X(10.0f), Y(2.5f), 10.0f * u, 11.0f * u, -55.0f, 110.0f);
            }
            break;
        case ToastKind::VolumeUp:
        case ToastKind::VolumeDown:
            speaker();
            if (kind == ToastKind::VolumeUp)
            {
                g.DrawArc(&pen, X(9.5f), Y(5.0f), 6.0f * u, 6.0f * u, -55.0f, 110.0f);
                g.DrawArc(&pen, X(10.0f), Y(2.5f), 10.0f * u, 11.0f * u, -55.0f, 110.0f);
            }
            else
            {
                g.DrawArc(&pen, X(9.5f), Y(5.0f), 6.0f * u, 6.0f * u, -55.0f, 110.0f);
            }
            break;
        case ToastKind::Connect:
            pen.SetWidth(std::max(1.4f, 1.9f * u));
            g.DrawLine(&pen, X(3.0f), Y(8.5f), X(6.5f), Y(12.0f));
            g.DrawLine(&pen, X(6.5f), Y(12.0f), X(13.0f), Y(4.5f));
            break;
        case ToastKind::Disconnect:
            pen.SetWidth(std::max(1.4f, 1.8f * u));
            g.DrawLine(&pen, X(4.5f), Y(4.5f), X(11.5f), Y(11.5f));
            g.DrawLine(&pen, X(11.5f), Y(4.5f), X(4.5f), Y(11.5f));
            break;
        case ToastKind::Info:
        default:
            g.FillEllipse(&brush, X(6.5f), Y(6.5f), 3.0f * u, 3.0f * u);
            break;
        }
    }
}

CornerToast::~CornerToast()
{
    Destroy();
}

bool CornerToast::Create(HINSTANCE hInstance)
{
    if (m_hwnd) return true;
    m_hinst = hInstance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &CornerToast::WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = ClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOPMOST |
                                 WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT,
                             ClassName, L"Bluetooth Audio Receiver Notification", WS_POPUP,
                             0, 0, 10, 10, nullptr, nullptr, hInstance, this);
    if (!m_hwnd) return false;

    m_dpi = GetDpiForWindow(m_hwnd);
    if (!m_dpi) m_dpi = GetDpiForSystem();
    if (!m_dpi) m_dpi = 96;

    LoadIcons();
    CreateFonts();
    PrepareSurface();
    return true;
}

static std::unique_ptr<Gdiplus::Bitmap> LoadPngResourceToast(HINSTANCE hInst, const wchar_t* name,
                                                             std::vector<IStream*>& streams)
{
    HRSRC res = FindResourceW(hInst, name, RT_RCDATA);
    if (!res) return nullptr;
    DWORD size = SizeofResource(hInst, res);
    HGLOBAL mem = LoadResource(hInst, res);
    if (!mem || size == 0) return nullptr;
    const void* data = LockResource(mem);
    if (!data) return nullptr;

    HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!copy) return nullptr;
    void* dst = GlobalLock(copy);
    if (!dst) { GlobalFree(copy); return nullptr; }
    memcpy(dst, data, size);
    GlobalUnlock(copy);

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(copy, TRUE, &stream)) || !stream)
    {
        GlobalFree(copy);
        return nullptr;
    }
    streams.push_back(stream);
    auto bmp = std::make_unique<Gdiplus::Bitmap>(stream, FALSE);
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) return nullptr;
    return bmp;
}

void CornerToast::LoadIcons()
{
    m_iconVolMute = LoadPngResourceToast(m_hinst, L"ICON_VOL_MUTE", m_iconStreams);
    m_iconVolLow  = LoadPngResourceToast(m_hinst, L"ICON_VOL_LOW", m_iconStreams);
    m_iconVolMed  = LoadPngResourceToast(m_hinst, L"ICON_VOL_MED", m_iconStreams);
    m_iconVolHigh = LoadPngResourceToast(m_hinst, L"ICON_VOL_HIGH", m_iconStreams);
}

Gdiplus::Bitmap* CornerToast::IconFor(const Item& item) const
{
    switch (item.kind)
    {
    case ToastKind::Mute: return m_iconVolMute.get();
    case ToastKind::Unmute:
    case ToastKind::VolumeUp:
    case ToastKind::VolumeDown:
    {
        const int lvl = item.level;
        if (lvl < 0) return m_iconVolHigh.get();
        if (lvl == 0) return m_iconVolMute.get();
        if (lvl < 34) return m_iconVolLow.get();
        if (lvl < 67) return m_iconVolMed.get();
        return m_iconVolHigh.get();
    }
    default:
        return nullptr;
    }
}

void CornerToast::Destroy()
{
    StopTimer();
    if (m_hwnd)
    {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_items.clear();
    m_active = false;
    ReleaseSurface();
    m_fontTitle.reset();
    m_fontSubtitle.reset();
    m_iconVolMute.reset();
    m_iconVolLow.reset();
    m_iconVolMed.reset();
    m_iconVolHigh.reset();
    for (IStream* s : m_iconStreams) if (s) s->Release();
    m_iconStreams.clear();
}

void CornerToast::SetCorner(int corner)
{
    m_corner = std::clamp(corner, 0, 3);
    if (m_active) PositionWindow();
}

void CornerToast::SetDark(bool dark)
{
    if (m_dark == dark) return;
    m_dark = dark;
    PrepareBackground();
    if (m_active) Render();
}

void CornerToast::SetLimit(int limit)
{
    m_limit = std::clamp(limit, 1, MaxLimit);
    while (static_cast<int>(m_items.size()) > m_limit)
        m_items.pop_back();
    if (!m_items.empty())
    {
        m_lastTick = GetTickCount64();
        EnsureTimer();
        Render();
    }
}

void CornerToast::SetHudVisible(bool visible)
{
    if (m_hudVisible == visible) return;
    m_hudVisible = visible;

    const float target = visible ? kHudReserve : 0.0f;
    if (m_items.empty())
    {
        // Nothing on screen, so there is nothing to animate out of the way.
        m_baseOffset = target;
        return;
    }

    m_lastTick = GetTickCount64();
    EnsureTimer();
}

void CornerToast::Show(ToastKind kind, const std::wstring& title, const std::wstring& subtitle, int levelPercent)
{
    if (!m_hwnd) return;

    const ULONGLONG now = GetTickCount64();

    // A full stack drops its oldest card (the one furthest from the corner)
    // before the newcomer takes the nearest slot.
    while (static_cast<int>(m_items.size()) >= m_limit)
        m_items.pop_back();

    Item item;
    item.kind = kind;
    item.title = title;
    item.subtitle = subtitle;
    item.level = levelPercent;
    item.hideAt = now + kHoldMs;
    item.offset = TargetOffset(0);
    m_items.insert(m_items.begin(), std::move(item));

    if (!m_active)
    {
        m_active = true;
        PositionWindow();
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    }

    m_lastTick = now;
    EnsureTimer();
    Render();
}

int CornerToast::SurfaceWidth() const
{
    return std::max(1, static_cast<int>(std::lround(Px(kCardW + kShadow * 2.0f))));
}

int CornerToast::SurfaceHeight() const
{
    const float logical = kHudReserve + kCardH + kShadow * 2.0f +
                          static_cast<float>(MaxLimit - 1) * (kCardH + kStackGap);
    return std::max(1, static_cast<int>(std::lround(Px(logical))));
}

void CornerToast::PrepareSurface()
{
    const int w = SurfaceWidth();
    const int h = SurfaceHeight();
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

void CornerToast::ReleaseSurface()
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

void CornerToast::PrepareBackground()
{
    ReleaseBackground();
    if (!m_memDC) return;

    const int w = SurfaceWidth();
    const int h = std::max(1, static_cast<int>(std::lround(Px(kCardH + kShadow * 2.0f))));

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(nullptr);
    m_bgDC = CreateCompatibleDC(screen);
    m_bgBmp = CreateDIBSection(m_bgDC, &bmi, DIB_RGB_COLORS, &m_bgBits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!m_bgDC || !m_bgBmp || !m_bgBits)
    {
        ReleaseBackground();
        return;
    }
    m_bgOld = reinterpret_cast<HBITMAP>(SelectObject(m_bgDC, m_bgBmp));
    m_bgW = w;
    m_bgH = h;

    Graphics g(m_bgDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetCompositingMode(CompositingModeSourceCopy);
    g.Clear(Color(0, 0, 0, 0));
    g.SetCompositingMode(CompositingModeSourceOver);

    const RectF card(Px(kShadow), Px(kShadow), Px(kCardW), Px(kCardH));
    const float radius = Px(kCardRadius);

    // Soft shadow, same layered recipe as the HUD so the two surfaces match.
    const BYTE shadowAlpha = m_dark ? 10 : 6;
    for (int i = 6; i >= 1; --i)
    {
        const float spread = Px(static_cast<float>(i) * 1.4f);
        RectF shadow(card.X - spread, card.Y - spread + Px(2.5f),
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
    g.DrawLine(&shine, card.X + Px(16.0f), card.Y + 1.0f,
               card.GetRight() - Px(16.0f), card.Y + 1.0f);

    m_bgDark = m_dark;
    m_bgReady = true;
}

void CornerToast::ReleaseBackground()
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
    m_bgBits = nullptr;
    m_bgW = 0;
    m_bgH = 0;
    m_bgReady = false;
}

void CornerToast::CreateFonts()
{
    const float s = Scale();
    const Fonts::Family& family = Fonts::UI();
    auto make = [s](const std::wstring& familyName, float size, INT style)
    {
        return std::make_unique<Font>(familyName.c_str(), size * s, style, UnitPixel);
    };
    m_fontTitle = make(family.textSemibold, 13.0f, FontStyleRegular);
    m_fontSubtitle = make(family.caption, 10.5f, FontStyleRegular);
}

float CornerToast::TargetOffset(int index) const
{
    return m_baseOffset + static_cast<float>(index) * (kCardH + kStackGap);
}

void CornerToast::Render()
{
    if (!m_memDC || !m_bits) return;
    if (!m_bgReady || m_bgDark != m_dark) PrepareBackground();
    if (!m_bgReady) return;

    // Cards move and fade independently, so the surface is rebuilt every frame
    // from the cached card artwork.
    {
        Graphics clear(m_memDC);
        clear.SetCompositingMode(CompositingModeSourceCopy);
        clear.Clear(Color(0, 0, 0, 0));
    }
    GdiFlush();

    auto cardYOf = [this](float offset)
    {
        // offset is measured from the chosen corner edge; bottom stacks grow up.
        if (m_corner <= 1)
            return Px(kShadow) + Px(offset);
        return static_cast<float>(m_bmpH) - Px(kShadow) - Px(kCardH) - Px(offset);
    };

    for (const Item& item : m_items)
    {
        const float cardY = cardYOf(item.offset);
        const float bgY = cardY - Px(kShadow);
        BitBlt(m_memDC, 0, static_cast<int>(std::lround(bgY)), m_bgW, m_bgH,
               m_bgDC, 0, 0, SRCCOPY);
    }
    GdiFlush();

    Graphics g(m_memDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);

    const Color fg = m_dark ? Hex(0xF2F2F2) : Hex(0x141414);
    const Color dim = m_dark ? Hex(0x9A9A9A) : Hex(0x5A5A5A);
    const Color badgeFill = m_dark ? Hex(0x2C2C2C) : Hex(0xEDEDED);
    const float ox = Px(kShadow);

    for (const Item& item : m_items)
    {
        if (item.alpha <= 0.004f) continue;
        const float cardY = cardYOf(item.offset);

        const RectF badge(ox + Px(14.0f), cardY + Px((kCardH - 30.0f) * 0.5f),
                          Px(30.0f), Px(30.0f));
        SolidBrush badgeBrush(Fade(badgeFill, item.alpha));
        g.FillEllipse(&badgeBrush, badge);

        const RectF iconRect(badge.X + Px(6.0f), badge.Y + Px(6.0f), Px(18.0f), Px(18.0f));
        Bitmap* icon = IconFor(item);
        if (icon)
        {
            const float a = std::clamp(item.alpha, 0.0f, 1.0f);
            const float rr = fg.GetR() / 255.0f;
            const float gg = fg.GetG() / 255.0f;
            const float bb = fg.GetB() / 255.0f;
            ColorMatrix matrix = {
                rr, 0, 0, 0, 0,
                0, gg, 0, 0, 0,
                0, 0, bb, 0, 0,
                0, 0, 0, a, 0,
                0, 0, 0, 0, 1
            };
            ImageAttributes attr;
            attr.SetColorMatrix(&matrix, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
            g.DrawImage(icon, iconRect,
                        0, 0, (REAL)icon->GetWidth(), (REAL)icon->GetHeight(), UnitPixel, &attr);
        }
        else
        {
            DrawGlyph(g, item.kind,
                      RectF(badge.X + Px(7.0f), badge.Y + Px(7.0f), Px(16.0f), Px(16.0f)),
                      Fade(fg, item.alpha));
        }

        const RectF titleRect(ox + Px(54.0f), cardY + Px(12.0f),
                              Px(kCardW - 68.0f), Px(20.0f));
        const RectF subRect(ox + Px(54.0f), cardY + Px(33.0f),
                            Px(kCardW - 68.0f), Px(18.0f));
        DrawStr(g, item.title, titleRect, m_fontTitle.get(), Fade(fg, item.alpha));
        if (!item.subtitle.empty())
            DrawStr(g, item.subtitle, subRect, m_fontSubtitle.get(), Fade(dim, item.alpha));
    }

    RECT wr{};
    GetWindowRect(m_hwnd, &wr);
    POINT dst{ wr.left, wr.top };
    SIZE size{ m_bmpW, m_bmpH };
    POINT src{ 0, 0 };
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255; // per-card alpha lives in the pixels
    blend.AlphaFormat = AC_SRC_ALPHA;
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(m_hwnd, screen, &dst, &size, m_memDC, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

void CornerToast::PositionWindow()
{
    if (!m_hwnd) return;

    const UINT dpi = GetDpiForWindow(m_hwnd);
    if (dpi && dpi != m_dpi)
    {
        m_dpi = dpi;
        CreateFonts();
        PrepareSurface();
    }

    int w = SurfaceWidth();
    int h = SurfaceHeight();
    POINT pos = CornerPosition();
    SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE);

    const UINT movedDpi = GetDpiForWindow(m_hwnd);
    if (movedDpi && movedDpi != m_dpi)
    {
        m_dpi = movedDpi;
        CreateFonts();
        PrepareSurface();
        w = SurfaceWidth();
        h = SurfaceHeight();
        pos = CornerPosition();
        SetWindowPos(m_hwnd, HWND_TOPMOST, pos.x, pos.y, w, h, SWP_NOACTIVATE);
    }
}

POINT CornerToast::CornerPosition() const
{
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);

    const int w = SurfaceWidth();
    const int h = SurfaceHeight();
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

void CornerToast::EnsureTimer()
{
    if (!m_hwnd || m_timerRunning) return;
    m_timerRunning = true;
    SetTimer(m_hwnd, kAnimTimerId, 16, nullptr);
}

void CornerToast::StopTimer()
{
    if (m_hwnd) KillTimer(m_hwnd, kAnimTimerId);
    m_timerRunning = false;
    m_lastTick = 0;
}

void CornerToast::OnAnimTick()
{
    const ULONGLONG now = GetTickCount64();
    const float dt = std::min(0.05f, static_cast<float>(now - m_lastTick) / 1000.0f);
    m_lastTick = now;

    auto approach = [dt](float& value, float goal, float rate)
    {
        const float delta = goal - value;
        if (std::fabs(delta) < 0.004f)
        {
            if (value == goal) return false;
            value = goal;
            return true;
        }
        value += delta * (1.0f - std::exp(-rate * dt));
        if (std::fabs(goal - value) < 0.004f) value = goal;
        return true;
    };

    bool changed = false;

    const float baseTarget = m_hudVisible ? kHudReserve : 0.0f;
    if (approach(m_baseOffset, baseTarget, 20.0f)) changed = true;

    for (size_t i = 0; i < m_items.size(); ++i)
    {
        Item& item = m_items[i];
        const bool hiding = now >= item.hideAt;
        if (approach(item.alpha, hiding ? 0.0f : 1.0f, hiding ? 16.0f : 22.0f)) changed = true;
        if (approach(item.offset, TargetOffset(static_cast<int>(i)), 20.0f)) changed = true;
    }

    const size_t before = m_items.size();
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                 [now](const Item& item)
                                 {
                                     return now >= item.hideAt && item.alpha <= 0.01f;
                                 }),
                  m_items.end());
    if (m_items.size() != before) changed = true;

    if (changed) Render();

    if (m_items.empty())
    {
        m_active = false;
        StopTimer();
        ShowWindow(m_hwnd, SW_HIDE);
        // With nothing to show, snap the base back instead of animating it.
        m_baseOffset = m_hudVisible ? kHudReserve : 0.0f;
    }
}

float CornerToast::Px(float logical) const
{
    return logical * Scale();
}

float CornerToast::Scale() const
{
    return static_cast<float>(m_dpi) / 96.0f;
}

LRESULT CALLBACK CornerToast::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_NCCREATE:
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    case WM_TIMER:
        if (wParam == kAnimTimerId)
        {
            if (auto* self = reinterpret_cast<CornerToast*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
                self->OnAnimTick();
            return 0;
        }
        break;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
