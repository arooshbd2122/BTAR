#pragma once
#include <windows.h>
#include <shellapi.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "AppShared.h"

#define WM_TRAYICON (WM_USER + 1)

// The tray icon changes with the app state, mirroring the in-app circular
// indicators: idle ring, connecting spinner, active dot, muted pause bars.
enum class TrayStatus
{
    Idle,
    Connecting,
    Active,
    Muted
};

struct TrayDevice
{
    std::wstring id;
    std::wstring name;
    ConnState state = ConnState::Disconnected;
};

class TrayIcon
{
public:
    TrayIcon() = default;
    ~TrayIcon();
    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    void Create(HWND hwnd, HICON icon, const wchar_t* tooltip);
    void Destroy();
    void Recreate();
    bool IsCreated() const { return m_created; }

    void Update(const std::wstring& tooltip);
    void SetDevices(std::vector<TrayDevice> devices);
    void SetGlobalState(bool anyActive, bool paused);
    void SetStatus(TrayStatus status);

    // Shows a Windows notification (balloon/toast) through the tray icon.
    void Notify(const std::wstring& title, const std::wstring& text);

    void HandleMessage(HWND hwnd, WPARAM wParam, LPARAM lParam);

    void SetOnOpen(std::function<void()> cb) { m_onOpen = std::move(cb); }
    void SetOnRefresh(std::function<void()> cb) { m_onRefresh = std::move(cb); }
    void SetOnToggleDevice(std::function<void(const std::wstring&)> cb) { m_onToggleDevice = std::move(cb); }
    void SetOnDisconnectAll(std::function<void()> cb) { m_onDisconnectAll = std::move(cb); }
    void SetOnTogglePause(std::function<void()> cb) { m_onTogglePause = std::move(cb); }
    void SetOnExit(std::function<void()> cb) { m_onExit = std::move(cb); }

private:
    void AddIcon();
    void ShowContextMenu(HWND hwnd);
    void LoadStatusIcons();
    HICON StatusIcon() const;

    NOTIFYICONDATAW m_nid{};
    HWND m_hwnd = nullptr;
    HICON m_icon = nullptr;        // window icon fallback, not owned
    HICON m_currentIcon = nullptr; // one of the status icons, when loaded
    bool m_created = false;
    bool m_anyActive = false;
    bool m_paused = false;
    TrayStatus m_status = TrayStatus::Idle;
    bool m_statusIconsLoaded = false;
    HICON m_iconIdle = nullptr;
    HICON m_iconConnecting = nullptr;
    HICON m_iconActive = nullptr;
    HICON m_iconMuted = nullptr;
    std::wstring m_tooltip;
    std::vector<TrayDevice> m_devices;

    std::function<void()> m_onOpen;
    std::function<void()> m_onRefresh;
    std::function<void(const std::wstring&)> m_onToggleDevice;
    std::function<void()> m_onDisconnectAll;
    std::function<void()> m_onTogglePause;
    std::function<void()> m_onExit;
};
