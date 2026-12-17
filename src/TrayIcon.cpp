#include "TrayIcon.h"
#include <shellapi.h>
#include <wchar.h>

namespace
{
    // Command ids inside the tray popup menu.
    constexpr UINT kCmdOpen = 1;
    constexpr UINT kCmdDisconnectAll = 2;
    constexpr UINT kCmdTogglePause = 3;
    constexpr UINT kCmdRefresh = 4;
    constexpr UINT kCmdExit = 99;
    constexpr UINT kCmdDeviceBase = 100;

    // Matches the IDI_TRAY_* entries in resources/app.rc.
    constexpr int kTrayIconIdle = 111;
    constexpr int kTrayIconConnecting = 112;
    constexpr int kTrayIconActive = 113;
    constexpr int kTrayIconMuted = 114;
}

TrayIcon::~TrayIcon()
{
    Destroy();
    if (m_iconIdle) DestroyIcon(m_iconIdle);
    if (m_iconConnecting) DestroyIcon(m_iconConnecting);
    if (m_iconActive) DestroyIcon(m_iconActive);
    if (m_iconMuted) DestroyIcon(m_iconMuted);
}

void TrayIcon::LoadStatusIcons()
{
    if (m_statusIconsLoaded) return;
    m_statusIconsLoaded = true;

    HINSTANCE instance = GetModuleHandleW(nullptr);
    const int cx = GetSystemMetrics(SM_CXSMICON);
    const int cy = GetSystemMetrics(SM_CYSMICON);
    auto load = [&](int id) -> HICON
    {
        return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(id), IMAGE_ICON,
                                             cx, cy, LR_DEFAULTCOLOR));
    };

    m_iconIdle = load(kTrayIconIdle);
    m_iconConnecting = load(kTrayIconConnecting);
    m_iconActive = load(kTrayIconActive);
    m_iconMuted = load(kTrayIconMuted);
}

HICON TrayIcon::StatusIcon() const
{
    HICON icon = nullptr;
    switch (m_status)
    {
    case TrayStatus::Connecting: icon = m_iconConnecting; break;
    case TrayStatus::Active:     icon = m_iconActive; break;
    case TrayStatus::Muted:      icon = m_iconMuted; break;
    default:                     icon = m_iconIdle; break;
    }
    return icon ? icon : m_icon;
}

void TrayIcon::Create(HWND hwnd, HICON icon, const wchar_t* tooltip)
{
    m_hwnd = hwnd;
    m_icon = icon;
    m_tooltip = tooltip ? tooltip : L"Bluetooth Audio Receiver";
    LoadStatusIcons();
    m_currentIcon = StatusIcon();
    AddIcon();
}

void TrayIcon::AddIcon()
{
    if (!m_hwnd) return;

    ZeroMemory(&m_nid, sizeof(m_nid));
    m_nid.cbSize = sizeof(NOTIFYICONDATAW);
    m_nid.hWnd = m_hwnd;
    m_nid.uID = 1;
    m_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    m_nid.uCallbackMessage = WM_TRAYICON;
    m_nid.hIcon = m_currentIcon ? m_currentIcon : m_icon;
    wcsncpy_s(m_nid.szTip, m_tooltip.c_str(), _TRUNCATE);

    m_created = Shell_NotifyIconW(NIM_ADD, &m_nid) != FALSE;
}

void TrayIcon::SetStatus(TrayStatus status)
{
    m_status = status;
    LoadStatusIcons();
    HICON wanted = StatusIcon();
    if (!wanted || wanted == m_currentIcon) return;
    m_currentIcon = wanted;
    if (!m_created) return;

    m_nid.uFlags = NIF_ICON;
    m_nid.hIcon = wanted;
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

void TrayIcon::Destroy()
{
    if (m_created)
    {
        Shell_NotifyIconW(NIM_DELETE, &m_nid);
        m_created = false;
    }
}

void TrayIcon::Recreate()
{
    if (!m_hwnd || (!m_icon && !m_currentIcon)) return;
    Destroy();
    AddIcon();
    if (m_created) Update(m_tooltip);
}

void TrayIcon::Update(const std::wstring& tooltip)
{
    m_tooltip = tooltip;
    if (!m_created) return;
    m_nid.uFlags = NIF_TIP;
    wcsncpy_s(m_nid.szTip, m_tooltip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

void TrayIcon::SetDevices(std::vector<TrayDevice> devices)
{
    m_devices = std::move(devices);
}

void TrayIcon::SetGlobalState(bool anyActive, bool paused)
{
    m_anyActive = anyActive;
    m_paused = paused;
}

void TrayIcon::Notify(const std::wstring& title, const std::wstring& text)
{
    if (!m_created) return;

    m_nid.uFlags = NIF_INFO;
    wcsncpy_s(m_nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(m_nid.szInfo, text.c_str(), _TRUNCATE);
    m_nid.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

void TrayIcon::HandleMessage(HWND hwnd, WPARAM /*wParam*/, LPARAM lParam)
{
    switch (LOWORD(lParam))
    {
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
        if (m_onOpen) m_onOpen();
        break;
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        ShowContextMenu(hwnd);
        break;
    default:
        break;
    }
}

void TrayIcon::ShowContextMenu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, L"Bluetooth Audio Receiver");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Snapshot the rows so a background refresh cannot change what a clicked
    // command means while the menu is open.
    const std::vector<TrayDevice> devices = m_devices;

    if (devices.empty())
    {
        AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, L"(No recently used devices)");
    }
    else
    {
        for (size_t i = 0; i < devices.size(); ++i)
        {
            const auto& d = devices[i];
            const std::wstring label = std::wstring(ConnStateGlyph(d.state)) + L" | " + d.name;
            AppendMenuW(menu, MF_STRING, kCmdDeviceBase + static_cast<UINT>(i), label.c_str());
        }
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdRefresh, L"Refresh devices");
    AppendMenuW(menu, m_anyActive ? MF_STRING : (MF_STRING | MF_GRAYED), kCmdTogglePause,
                m_paused ? L"Resume audio" : L"Pause audio");
    AppendMenuW(menu, m_anyActive ? MF_STRING : (MF_STRING | MF_GRAYED), kCmdDisconnectAll,
                L"Disconnect all devices");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdOpen, L"Open Bluetooth Audio Receiver");
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");

    SetMenuDefaultItem(menu, kCmdOpen, FALSE);

    POINT pt{};
    GetCursorPos(&pt);

    SetForegroundWindow(hwnd);
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                       pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);

    if (command >= static_cast<int>(kCmdDeviceBase) &&
        command < static_cast<int>(kCmdDeviceBase + devices.size()))
    {
        const std::wstring deviceId = devices[static_cast<size_t>(command - kCmdDeviceBase)].id;
        if (m_onToggleDevice) m_onToggleDevice(deviceId);
        return;
    }

    switch (command)
    {
    case kCmdOpen:          if (m_onOpen) m_onOpen(); break;
    case kCmdDisconnectAll: if (m_onDisconnectAll) m_onDisconnectAll(); break;
    case kCmdTogglePause:   if (m_onTogglePause) m_onTogglePause(); break;
    case kCmdRefresh:       if (m_onRefresh) m_onRefresh(); break;
    case kCmdExit:          if (m_onExit) m_onExit(); break;
    default: break;
    }
}
