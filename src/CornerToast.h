#pragma once
#include <windows.h>
#include <objidl.h> // IStream, needed by the GDI+ headers under WIN32_LEAN_AND_MEAN
#include <gdiplus.h>
#include <memory>
#include <string>
#include <vector>

// What a toast is reporting, which only changes the small vector glyph.
enum class ToastKind
{
    Info,
    Mute,
    Unmute,
    VolumeUp,
    VolumeDown,
    Connect,
    Disconnect
};

// A stack of tiny notification cards in the same corner as the HUD. It is one
// layered, click-through, non-activating window, so it never steals focus and
// never blocks a click. Cards fade in, linger, and fade out independently; up
// to `SetLimit` are visible at once and newer cards push older ones away from
// the corner. While the HUD is open the whole stack slides clear of it.
class CornerToast
{
public:
    static constexpr wchar_t ClassName[] = L"BTAR.CornerToast";
    static constexpr int MaxLimit = 5;

    ~CornerToast();

    bool Create(HINSTANCE hInstance);
    void Destroy();
    HWND Hwnd() const { return m_hwnd; }
    bool HasVisibleToasts() const { return !m_items.empty(); }

    void SetCorner(int corner); // 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right
    void SetDark(bool dark);
    void SetLimit(int limit);          // how many cards can share the corner
    void SetHudVisible(bool visible);  // slide the stack out from under the HUD
    void Show(ToastKind kind, const std::wstring& title, const std::wstring& subtitle, int levelPercent = -1);

private:
    struct Item
    {
        ToastKind kind = ToastKind::Info;
        std::wstring title;
        std::wstring subtitle;
        int level = -1;      // 0-100 for volume toasts, -1 otherwise
        float alpha = 0.0f;
        float offset = 0.0f; // distance from the corner edge, in logical px
        ULONGLONG hideAt = 0;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void PrepareSurface();
    void ReleaseSurface();
    void PrepareBackground();
    void ReleaseBackground();
    void CreateFonts();
    void Render();
    void PositionWindow();
    POINT CornerPosition() const;
    int SurfaceWidth() const;
    int SurfaceHeight() const;
    float TargetOffset(int index) const;
    void EnsureTimer();
    void StopTimer();
    void OnAnimTick();

    float Px(float logical) const;
    float Scale() const;

    HWND m_hwnd = nullptr;
    HINSTANCE m_hinst = nullptr;
    UINT m_dpi = 96;

    bool m_active = false;
    bool m_timerRunning = false;
    ULONGLONG m_lastTick = 0;

    int m_corner = 3;
    bool m_dark = true;
    int m_limit = 1;
    bool m_hudVisible = false;
    float m_baseOffset = 0.0f;

    std::vector<Item> m_items; // index 0 is nearest the corner

    HDC m_memDC = nullptr;
    HBITMAP m_memBmp = nullptr;
    HBITMAP m_memOld = nullptr;
    void* m_bits = nullptr;
    int m_bmpW = 0;
    int m_bmpH = 0;

    // One card's artwork (shadow, gradient, border) is rendered once per theme
    // and blitted at each stack position; a frame only redraws glyphs and text.
    HDC m_bgDC = nullptr;
    HBITMAP m_bgBmp = nullptr;
    HBITMAP m_bgOld = nullptr;
    void* m_bgBits = nullptr;
    int m_bgW = 0;
    int m_bgH = 0;
    bool m_bgReady = false;
    bool m_bgDark = true;

    std::unique_ptr<Gdiplus::Font> m_fontTitle;
    std::unique_ptr<Gdiplus::Font> m_fontSubtitle;

    // Volume icons (Lucide-style), tinted at draw time.
    std::unique_ptr<Gdiplus::Bitmap> m_iconVolMute;
    std::unique_ptr<Gdiplus::Bitmap> m_iconVolLow;
    std::unique_ptr<Gdiplus::Bitmap> m_iconVolMed;
    std::unique_ptr<Gdiplus::Bitmap> m_iconVolHigh;
    std::vector<IStream*> m_iconStreams;

    void LoadIcons();
    Gdiplus::Bitmap* IconFor(const Item& item) const;
};
