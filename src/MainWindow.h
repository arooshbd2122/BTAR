#pragma once
#include <windows.h>
#include <objidl.h> // IStream, needed by the GDI+ headers under WIN32_LEAN_AND_MEAN
#include <gdiplus.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "AppShared.h"

// Posted by a second instance to bring the running window back from the tray.
constexpr UINT WM_APP_SHOW = WM_APP + 2;

enum class StatusKind
{
    Idle,
    Scanning,
    Connecting,
    Connected,
    Error
};

struct DeviceRow
{
    std::wstring id;
    std::wstring name;
    ConnState state = ConnState::Disconnected;
    int volume = 100;
    int previousVolume = 100;
};

struct VolumeProfileEntry
{
    std::wstring name;
    int allVolume = 100;
    bool autoAdjust = false;
    std::unordered_map<std::wstring, int> deviceVolumes; // deviceId -> percent
};

// Temporarily hide volume/HUD/profile features until a reliable control path exists.
// Keep code in place; flip to 1 to re-enable.
#ifndef BTAR_VOLUME_FEATURES
#define BTAR_VOLUME_FEATURES 0
#endif

// Simple custom-drawn window. No child controls. Adapts to the selected theme.
class MainWindow
{
public:
    static constexpr wchar_t ClassName[] = L"BTAR.MainWindow";

    using Post = std::function<void(std::function<void()>)>;

    struct HotkeyRow
    {
        std::wstring name;
        std::wstring binding;
    };

    ~MainWindow();

    bool Create(HINSTANCE hInstance, int nCmdShow);
    HWND Hwnd() const { return m_hwnd; }
    HICON LargeIcon() const { return m_iconLarge; }
    HICON SmallIcon() const { return m_iconSmall; }
    Post GetPost();

    // --- View state -------------------------------------------------------
    void SetDevices(std::vector<DeviceRow> devices);
    void SetStatus(StatusKind kind, const std::wstring& message);
    void SetScanning(bool scanning);
    void SetHint(const std::wstring& text);

    // Options state
    void SetVolumePercent(int percent); // 0-100, updates slider display
    void SetAutoVolumeEnabled(bool enabled);
    void SetAlwaysOnTopEnabled(bool enabled);
    void SetThemeMode(int mode); // 0 System, 1 Light, 2 Dark
    void SetAutoReconnect(bool enabled);
    void SetLaunchOnStartup(bool enabled);
    void SetOverrideMediaKey(bool enabled);
    void SetMixerCorner(int corner);
    void SetMixerInvert(bool inverted);
    void SetNotificationPrefs(bool connect, bool volume, bool mute);
    void SetNotificationLimit(int limit);
    void SetProfilesEnabled(bool enabled);
    void SetProfiles(std::vector<std::wstring> names, int selectedIndex);
    void SetSystemAudioEnabled(bool enabled);
    void SetSystemVolumePercent(int percent);
    bool IsDarkTheme() const { return m_theme.dark; }
    void SetDeviceVolumePercent(const std::wstring& deviceId, int percent);
    void SetHotkeys(std::vector<HotkeyRow> rows);
    void SetHotkeyCapture(int index, bool capturing);

    // --- Callbacks --------------------------------------------------------
    void SetCallbacks(std::function<void(const std::wstring&)> onToggleDevice,
                      std::function<void()> onRefresh);
    void SetOptionCallbacks(std::function<void(int)> onVolumePercent,
                            std::function<void(bool)> onAutoVolume,
                            std::function<void(bool)> onAlwaysOnTop,
                            std::function<void(int)> onHotkeyRebind,
                            std::function<void(int, UINT, UINT)> onHotkeyCaptured,
                            std::function<void(int)> onThemeMode,
                            std::function<void(bool)> onAutoReconnect,
                            std::function<void(bool)> onLaunchOnStartup,
                            std::function<void(bool)> onOverrideMedia,
                            std::function<void(int)> onHudCorner,
                            std::function<void(bool)> onHudInvert);
    void SetDeviceVolumeCallback(std::function<void(const std::wstring&, int)> callback) { m_onDeviceVolume = std::move(callback); }
    void SetNotificationCallback(std::function<void(int, bool)> callback) { m_onNotifyPref = std::move(callback); }
    void SetNotificationLimitCallback(std::function<void(int)> callback) { m_onNotifyLimit = std::move(callback); }
    void SetProfilesCallbacks(std::function<void(bool)> onEnabled,
                              std::function<void(int)> onSelect,
                              std::function<void()> onAdd,
                              std::function<void(int)> onOverride,
                              std::function<void(int)> onDelete)
    {
        m_onProfilesEnabled = std::move(onEnabled);
        m_onProfileSelect = std::move(onSelect);
        m_onProfileAdd = std::move(onAdd);
        m_onProfileOverride = std::move(onOverride);
        m_onProfileDelete = std::move(onDelete);
    }
    void SetSystemAudioCallbacks(std::function<void(bool)> onEnabled,
                                 std::function<void(int)> onVolume)
    {
        m_onSystemAudioEnabled = std::move(onEnabled);
        m_onSystemVolume = std::move(onVolume);
    }
    void SetSettingsFilesCallback(std::function<void(int)> callback) { m_onSettingsFile = std::move(callback); } // 0=export,1=import
    void SetThemeChangedHandler(std::function<void(bool)> handler) { m_onThemeChanged = std::move(handler); }
    void SetTrayHandler(std::function<void(WPARAM, LPARAM)> handler) { m_trayHandler = std::move(handler); }
    void SetTaskbarCreatedHandler(std::function<void()> handler) { m_taskbarHandler = std::move(handler); }
    void SetHotkeyCancelHandler(std::function<void()> handler) { m_onHotkeyCancel = std::move(handler); }
    void SetCloseHandler(std::function<void()> handler) { m_onClose = std::move(handler); }
    void SetMinimizeHandler(std::function<void()> handler) { m_onMinimize = std::move(handler); }
    void SetShowHandler(std::function<void()> handler) { m_onShown = std::move(handler); }

    void ShowFromTray();

    struct Theme
    {
        Gdiplus::Color bg;
        Gdiplus::Color bg2;
        Gdiplus::Color surface;
        Gdiplus::Color surfaceAlt;
        Gdiplus::Color surfaceHover;
        Gdiplus::Color border;
        Gdiplus::Color borderSoft;
        Gdiplus::Color text;
        Gdiplus::Color textDim;
        Gdiplus::Color accent;
        Gdiplus::Color accentText;
        Gdiplus::Color danger;
        Gdiplus::Color good;
        Gdiplus::Color warn;
        Gdiplus::Color track;
        Gdiplus::Color shadow;
        bool dark = true;
    };

private:

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void Paint();
    void UpdateBackBuffer();
    void RebuildBackgroundCache();
    void ReleaseBackgroundCache();
    void CreateFonts();
    void Layout();
    void ApplyTheme();
    void RefreshSystemTheme();

    void DrawStatus(Gdiplus::Graphics& g, float left, float width);
    void DrawDeviceList(Gdiplus::Graphics& g);
    void DrawButtons(Gdiplus::Graphics& g);
    void DrawFooter(Gdiplus::Graphics& g);
    void DrawSettingsView(Gdiplus::Graphics& g);
    void DrawThemeRow(Gdiplus::Graphics& g);
    void DrawSettingsIcon(Gdiplus::Graphics& g, const Gdiplus::RectF& rect);
    void DrawToggle(Gdiplus::Graphics& g, const Gdiplus::RectF& rowRect, const std::wstring& label,
                    bool value, int hoverId, float anim = -1.0f, int tooltipGroup = 0);
    void DrawSlider(Gdiplus::Graphics& g, const Gdiplus::RectF& rowRect, const Gdiplus::RectF& trackRect,
                    const Gdiplus::RectF& valueRect, const std::wstring& label, int percent, int hoverId,
                    int valueHoverId, float labelWidth, int tooltipGroup = 0);
    void DrawIcon(Gdiplus::Graphics& g, Gdiplus::Bitmap* icon, const Gdiplus::RectF& rect, const Gdiplus::Color& color, float opacity = 1.0f);
    void DrawIconRotated(Gdiplus::Graphics& g, Gdiplus::Bitmap* icon, const Gdiplus::RectF& rect,
                         const Gdiplus::Color& color, float angle, float opacity = 1.0f);
    void DrawStateIndicator(Gdiplus::Graphics& g, const Gdiplus::RectF& box, ConnState state,
                            const Gdiplus::Color& rowBg, float alpha);
    void DrawStatusIndicator(Gdiplus::Graphics& g, const Gdiplus::RectF& box);
    void DrawTooltip(Gdiplus::Graphics& g);
    void DrawVerticalFade(Gdiplus::Graphics& g, const Gdiplus::RectF& area, bool fromTop,
                          const Gdiplus::Color& color);
    void LoadIcons();

    void OnAnimTick();
    void EnsureAnimTimer();
    bool HasSpinner() const;
    float Hover(int id) const;
    void SetHoverId(int id);
    void UpdateTooltip(int group, const Gdiplus::PointF& cursor);
    void HideTooltip();
    std::wstring TooltipTextFor(int group) const;
    Gdiplus::RectF TooltipAnchorFor(int control) const;
    Gdiplus::RectF TooltipIconRect(const Gdiplus::RectF& rowRect, float rightEdge = -1.0f) const;
    void DrawTooltipIcon(Gdiplus::Graphics& g, int group, const Gdiplus::RectF& rowRect, float rightEdge = -1.0f);

    void OnMouseMove(int x, int y);
    void OnLButtonDown(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnMouseWheel(int delta);
    void OnKeyDown(WPARAM key);
    void InvokePrimary();
    void CancelHotkeyCapture();
    void ApplyVolumeInput(int percent);
    void ApplyDeviceVolumeInput(size_t index, int percent);
    void ToggleVolumeMute();
    int DeviceVolumeIndexAt(const Gdiplus::PointF& pt, bool trackOnly) const;

    std::optional<size_t> SelectedIndex() const;
    const DeviceRow* SelectedDevice() const;
    int ActiveCount() const;
    int ConnectedCount() const;
    bool PrimaryEnabled() const;
    bool RefreshEnabled() const;
    void SelectIndex(size_t index);
    void EnsureSelectionVisible();
    int MaxScroll() const;
    void Invalidate();
    void InvalidateArea(const Gdiplus::RectF& logical);

    float Px(float logical) const;
    float Scale() const;
    Gdiplus::PointF ToLogical(int x, int y) const;
    static int VolumeFromX(const Gdiplus::RectF& track, float logicalX);

    HWND m_hwnd = nullptr;
    HINSTANCE m_hinst = nullptr;
    UINT m_dpi = 96;
    float m_logicalW = 480.0f;
    float m_logicalH = 620.0f;
    // Layout dirty signature (avoid recomputing layout on every mouse move).
    int m_layoutClientW = 0;
    int m_layoutClientH = 0;
    int m_layoutDeviceCount = -1;
    int m_layoutActiveCount = -1;
    int m_layoutScroll = -999999;
    int m_layoutSettingsScroll = -999999;
    bool m_layoutShowSettings = false;
    bool m_layoutThemeOpen = false;
    bool m_layoutProfileOpen = false;
    bool m_layoutProfilesEnabled = true;
    int m_layoutProfileCount = 0;
    bool m_layoutSystemAudioEnabled = false;
    float m_layoutDpi = 0.0f;
    bool m_layoutDirty = true;
    int m_fixedW = 0;
    int m_fixedH = 0;
    int m_minW = 0;
    int m_minH = 0;
    int m_defaultW = 0;
    int m_defaultH = 0;
    bool m_hasCustomSize = false;
    Theme m_theme{};

    std::vector<DeviceRow> m_devices;
    std::optional<std::wstring> m_selectedId;
    StatusKind m_statusKind = StatusKind::Idle;
    std::wstring m_statusText;
    std::wstring m_hint;
    bool m_scanning = false;
    int m_scroll = 0;
    float m_scrollDisplay = 0.0f;

    // options
    int m_volume = 100;
    int m_volumePrevious = 100;
    bool m_volumeMuted = false;
    bool m_autoVolume = false;
    bool m_alwaysOnTop = false;
    bool m_showSettings = false;
    int m_settingsScroll = 0;
    float m_settingsScrollDisplay = 0.0f;
    int m_hotkeyCaptureIndex = -1;
    float m_settingsAnim = 1.0f;
    float m_animAuto = 0.0f;
    float m_animTop = 0.0f;
    float m_animAutoReconnect = 0.0f;
    float m_animStartup = 0.0f;
    float m_animOverrideMedia = 0.0f;
    float m_animHudInvert = 0.0f;
    float m_animNotifyConnect = 0.0f;
    float m_animNotifyVolume = 0.0f;
    float m_animNotifyMute = 0.0f;
    float m_themeAnim = 0.0f;

    // Volume profiles
    bool m_profilesEnabled = true;
    std::vector<std::wstring> m_profileNames;
    int m_profileSelected = -1;
    bool m_profileOpen = false;
    float m_profileAnim = 0.0f;
    int m_hoverProfileOption = -1;
    float m_animProfilesEnabled = -1.0f;
    int m_profileScroll = 0;

    // System audio (global/master)
    bool m_systemAudioEnabled = false;
    int m_systemVolume = 100;
    int m_systemVolumePrevious = 100;
    float m_animSystemAudioEnabled = -1.0f;
    float m_statusFade = 1.0f;
    float m_animTime = 0.0f;
    ULONGLONG m_lastAnimTick = 0;
    bool m_animTimerRunning = false;
    int m_hoverId = 0;
    std::unordered_map<int, float> m_hoverFades;
    std::unordered_map<std::wstring, float> m_rowAppear;

    // Hover tooltip: shown immediately when hovering a '?' icon, positioned
    // above the cursor.
    struct TooltipHit { Gdiplus::RectF rect; int group = 0; };
    std::vector<TooltipHit> m_tooltipHits;
    int m_tooltipTarget = 0;
    bool m_tooltipShown = false;
    float m_tooltipFade = 0.0f;
    Gdiplus::PointF m_tooltipCursor{};

    int m_themeMode = 0;
    bool m_autoReconnect = false;
    bool m_launchOnStartup = false;
    bool m_overrideMediaKey = false;
    int m_hudCorner = 3;
    bool m_hudInvert = false;
    bool m_notifyConnect = true;
    bool m_notifyVolume = true;
    bool m_notifyMute = true;
    int m_notifyLimit = 1;
    bool m_themeOpen = false;
    float m_settingsContentH = 0.0f;
    std::vector<HotkeyRow> m_hotkeys;

    // hover/press state
    int m_hoverRow = -1;
    bool m_hoverPrimary = false;
    bool m_hoverRefresh = false;
    bool m_downPrimary = false;
    bool m_downRefresh = false;
    bool m_hoverAutoToggle = false;
    bool m_hoverTopToggle = false;
    bool m_hoverAutoReconnect = false;
    bool m_hoverStartup = false;
    int m_dragVolumeId = 0;
    bool m_hoverSettingsButton = false;
    bool m_hoverTheme = false;
    int m_hoverThemeOption = -1;
    int m_hoverHotkeyRow = -1;
    bool m_trackingMouse = false;

    // layout
    Gdiplus::RectF m_listRect{};
    Gdiplus::RectF m_primaryRect{};
    Gdiplus::RectF m_refreshRect{};
    Gdiplus::RectF m_settingsBtnRect{};
    Gdiplus::RectF m_volumeRowRect{};
    Gdiplus::RectF m_volumeTrackRect{};
    Gdiplus::RectF m_volumeValueRect{};
    Gdiplus::RectF m_autoToggleRect{};
    Gdiplus::RectF m_topToggleRect{};
    Gdiplus::RectF m_settingsContentRect{};
    Gdiplus::RectF m_cardAudio{};
    Gdiplus::RectF m_cardProfiles{}; // "Volume Extras"
    Gdiplus::RectF m_profilesEnableRect{};
    Gdiplus::RectF m_systemAudioEnableRect{};
    Gdiplus::RectF m_profileRowRect{};
    Gdiplus::RectF m_profilePillRect{};
    Gdiplus::RectF m_profilePanelRect{};
    Gdiplus::RectF m_profileAddRect{};
    Gdiplus::RectF m_profileEditRect{};
    Gdiplus::RectF m_profileDeleteRect{};
    Gdiplus::RectF m_systemVolumeRowRect{};
    Gdiplus::RectF m_systemVolumeTrackRect{};
    Gdiplus::RectF m_systemVolumeValueRect{};
    Gdiplus::RectF m_cardAppearance{};
    Gdiplus::RectF m_cardNotifications{};
    Gdiplus::RectF m_cardSystem{};
    Gdiplus::RectF m_cardHotkeys{};
    Gdiplus::RectF m_cardSettingsFiles{};
    Gdiplus::RectF m_exportSettingsRect{};
    Gdiplus::RectF m_importSettingsRect{};
    Gdiplus::RectF m_cardAbout{};
    std::vector<Gdiplus::RectF> m_deviceVolumeRects;
    std::vector<Gdiplus::RectF> m_deviceVolumeTrackRects;
    std::vector<Gdiplus::RectF> m_deviceVolumeValueRects;
    std::vector<size_t> m_deviceVolumeIndex;
    std::vector<Gdiplus::RectF> m_profileOptionRects;
    Gdiplus::RectF m_themeRowRect{};
    Gdiplus::RectF m_themePillRect{};
    Gdiplus::RectF m_themePanelRect{};
    Gdiplus::RectF m_autoReconnectRect{};
    Gdiplus::RectF m_startupRect{};
    Gdiplus::RectF m_overrideMediaRect{};
    Gdiplus::RectF m_mixerCornerRect{};
    Gdiplus::RectF m_mixerPillRect{};
    Gdiplus::RectF m_mixerInvertRect{};
    Gdiplus::RectF m_notifyConnectRect{};
    Gdiplus::RectF m_notifyVolumeRect{};
    Gdiplus::RectF m_notifyMuteRect{};
    Gdiplus::RectF m_notifyLimitRect{};
    Gdiplus::RectF m_notifyLimitPillRect{};
    std::vector<Gdiplus::RectF> m_themeOptionRects;
    std::vector<Gdiplus::RectF> m_rowRects;
    std::vector<Gdiplus::RectF> m_hotkeyRects;

    HICON m_iconLarge = nullptr;
    HICON m_iconSmall = nullptr;
    bool m_ownIconLarge = false;
    bool m_ownIconSmall = false;

    // GDI+ requires the source stream to outlive its Bitmap, so both are owned
    // here; the bitmaps are released before the streams in the destructor.
    std::vector<IStream*> m_iconStreams;

    std::unique_ptr<Gdiplus::Bitmap> m_iconSettings;
    std::unique_ptr<Gdiplus::Bitmap> m_iconClose;
    std::unique_ptr<Gdiplus::Bitmap> m_iconBluetooth;
    std::unique_ptr<Gdiplus::Bitmap> m_iconRefresh;
    std::unique_ptr<Gdiplus::Bitmap> m_iconPower;
    std::unique_ptr<Gdiplus::Bitmap> m_iconVolume;
    std::unique_ptr<Gdiplus::Bitmap> m_iconKeyboard;
    std::unique_ptr<Gdiplus::Bitmap> m_iconChevron;
    std::unique_ptr<Gdiplus::Bitmap> m_iconCheck;
    std::unique_ptr<Gdiplus::Bitmap> m_iconBell;

    std::unique_ptr<Gdiplus::Font> m_fontTitle;
    std::unique_ptr<Gdiplus::Font> m_fontBody;
    std::unique_ptr<Gdiplus::Font> m_fontSmall;
    std::unique_ptr<Gdiplus::Font> m_fontBold;
    std::unique_ptr<Gdiplus::Font> m_fontButton;

    HDC m_memDC = nullptr;
    HBITMAP m_memBmp = nullptr;
    HBITMAP m_memOldBmp = nullptr;
    int m_bmpW = 0;
    int m_bmpH = 0;

    HDC m_bgDC = nullptr;
    HBITMAP m_bgBmp = nullptr;
    HBITMAP m_bgOldBmp = nullptr;
    int m_bgW = 0;
    int m_bgH = 0;
    bool m_bgReady = false;
    bool m_bgDark = true;

    std::function<void(const std::wstring&)> m_onToggleDevice;
    std::function<void()> m_onRefresh;
    std::function<void(int)> m_onVolume;
    std::function<void(bool)> m_onAutoVolume;
    std::function<void(bool)> m_onTopmost;
    std::function<void(int)> m_onHotkeyRebind;
    std::function<void(int, UINT, UINT)> m_onHotkeyCaptured;
    std::function<void(int)> m_onThemeMode;
    std::function<void(const std::wstring&, int)> m_onDeviceVolume;
    std::function<void(bool)> m_onAutoReconnect;
    std::function<void(bool)> m_onLaunchOnStartup;
    std::function<void(bool)> m_onOverrideMedia;
    std::function<void(int)> m_onHudCorner;
    std::function<void(bool)> m_onHudInvert;
    std::function<void(int, bool)> m_onNotifyPref;
    std::function<void(int)> m_onNotifyLimit;
    std::function<void(bool)> m_onProfilesEnabled;
    std::function<void(int)> m_onProfileSelect;
    std::function<void()> m_onProfileAdd;
    std::function<void(int)> m_onProfileOverride;
    std::function<void(int)> m_onProfileDelete;
    std::function<void(bool)> m_onSystemAudioEnabled;
    std::function<void(int)> m_onSystemVolume;
    std::function<void(int)> m_onSettingsFile;
    std::function<void(bool)> m_onThemeChanged;
    std::function<void(WPARAM, LPARAM)> m_trayHandler;
    std::function<void()> m_taskbarHandler;
    std::function<void()> m_onHotkeyCancel;
    std::function<void()> m_onClose;
    std::function<void()> m_onMinimize;
    std::function<void()> m_onShown;
};
