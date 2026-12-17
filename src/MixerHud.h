#pragma once
#include <windows.h>
#include <objidl.h> // IStream, needed by the GDI+ headers under WIN32_LEAN_AND_MEAN
#include <gdiplus.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// A volume row shown in the hold-to-mix overlay. An empty id is the global
// volume; every other id maps to one connected phone.
struct HudTarget
{
    std::wstring id;
    std::wstring name;
    int percent = 100;
};

// Small, non-focus-stealing overlay shown while the mixer hotkey is held.
// It owns a translucent layered window and installs low-level input hooks only
// while visible, so arrows and horizontal swipes can drive it without
// activation. While it is up the pointer is hidden and parked in the middle
// of the card, so a swipe is pure relative movement with no drag or reach
// limit.
class MixerHud
{
public:
    static constexpr wchar_t ClassName[] = L"BTAR.MixerHud";

    ~MixerHud();

    bool Create(HINSTANCE hInstance);
    void Destroy();
    HWND Hwnd() const { return m_hwnd; }

    void SetTargets(std::vector<HudTarget> targets);
    void SetCorner(int corner); // 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right
    void SetInverted(bool inverted);
    void SetDark(bool dark);
    void SetHoldKey(UINT vk) { m_holdVk = vk; }

    void Show();
    void Hide();
    bool IsVisible() const { return m_visible; }

    void SetOnVolumeChanged(std::function<void(const std::wstring&, int)> callback)
    {
        m_onVolume = std::move(callback);
    }

    void SetOnVisibilityChanged(std::function<void(bool)> callback)
    {
        m_onVisibility = std::move(callback);
    }

    void SetProfilesEnabled(bool enabled);
    void SetProfiles(const std::vector<std::wstring>& names, int activeIndex);
    void SetActiveProfile(int index);
    void SetOnProfileCycle(std::function<void(int delta)> callback) { m_onProfileCycle = std::move(callback); }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK KeyboardProc(int code, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK MouseProc(int code, WPARAM wParam, LPARAM lParam);

    void PrepareSurface();
    void ReleaseSurface();
    void PrepareBackground();
    void ReleaseBackground();
    void CreateFonts();
    void Layout();
    void Render();
    void PositionWindow();
    POINT CornerPosition() const;

    void InstallHooks();
    void RemoveHooks();
    void HidePointer();
    void ShowPointer();
    void ParkPointer();
    void RestorePointer();
    void ClearBlockedKeys();
    void EnsureTimer();
    void StopTimer();
    void OnAnimTick();
    void FinalizeHide();

    void ResetSwipe();
    void SelectIndex(int index);
    void CycleTarget(int delta);
    void AdjustVolume(int delta);
    void SetActiveVolume(int percent);
    bool HandleKey(WPARAM vk);
    bool HandleMouse(UINT msg, const MSLLHOOKSTRUCT& info);
    void SwipeTo(int screenX);

    const HudTarget* ActiveTarget() const;
    int ClampIndex(int index) const;

    float Px(float logical) const;
    float Scale() const;

    HWND m_hwnd = nullptr;
    HINSTANCE m_hinst = nullptr;
    UINT m_dpi = 96;

    bool m_visible = false;
    bool m_hiding = false;
    float m_alpha = 0.0f;
    float m_displayPercent = 100.0f;
    bool m_frameDirty = false;
    ULONGLONG m_lastTick = 0;
    bool m_timerRunning = false;

    int m_corner = 3;
    bool m_inverted = false;
    bool m_dark = true;
    std::vector<HudTarget> m_targets;
    int m_index = 0;

    HHOOK m_keyboardHook = nullptr;
    HHOOK m_mouseHook = nullptr;
    UINT m_holdVk = 'H';
    bool m_blockedKeys[256] = {};

    // Relative swipe: the pointer is parked at the card centre and every
    // mouse move contributes its delta. m_swipeAccum keeps sub-pixel precision
    // so slow swipes still move the thumb smoothly instead of stuttering.
    bool m_pointerHidden = false;
    bool m_pointerParked = false;
    POINT m_parkPoint{};
    POINT m_restorePoint{};
    float m_swipeStart = 100.0f;
    float m_swipeAccum = 0.0f;

    HDC m_memDC = nullptr;
    HBITMAP m_memBmp = nullptr;
    HBITMAP m_memOld = nullptr;
    void* m_bits = nullptr;
    int m_bmpW = 0;
    int m_bmpH = 0;

    // Static card artwork (shadow, gradient, border, shine) is rendered once
    // per size, so a frame only repaints text, track and knob.
    HDC m_bgDC = nullptr;
    HBITMAP m_bgBmp = nullptr;
    HBITMAP m_bgOld = nullptr;
    bool m_bgReady = false;

    Gdiplus::RectF m_nameRect{};
    Gdiplus::RectF m_indexRect{};
    Gdiplus::RectF m_percentRect{};
    Gdiplus::RectF m_trackRect{};
    Gdiplus::RectF m_hintRect{};

    std::unique_ptr<Gdiplus::Font> m_fontName;
    std::unique_ptr<Gdiplus::Font> m_fontPercent;
    std::unique_ptr<Gdiplus::Font> m_fontHint;

    std::function<void(const std::wstring&, int)> m_onVolume;
    std::function<void(bool)> m_onVisibility;
    std::function<void(int)> m_onProfileCycle;

    bool m_profilesEnabled = true;
    std::vector<std::wstring> m_profiles;
    int m_profileIndex = -1;
};
