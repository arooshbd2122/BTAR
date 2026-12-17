#pragma once

// User-facing product name and build version. Keep the CMake project version
// and resources/app.rc VERSIONINFO in sync with this value.
#define APP_NAME L"Bluetooth Audio Receiver"
#define APP_VERSION L"1.1.1"

// Per-device connection state, shared by the window and the tray menu.
enum class ConnState
{
    Disconnected,
    Connecting,
    Connected,
    Paused,
    Resumed
};

inline bool ConnStateActive(ConnState state)
{
    return state == ConnState::Connecting || state == ConnState::Connected ||
           state == ConnState::Paused || state == ConnState::Resumed;
}

inline bool ConnStateStreaming(ConnState state)
{
    return state == ConnState::Connected || state == ConnState::Paused ||
           state == ConnState::Resumed;
}

// Status glyphs requested for the tray rows:
// o disconnected, circle-arrow connecting, filled circle connected,
// pause paused, triangle resumed.
inline const wchar_t* ConnStateGlyph(ConnState state)
{
    switch (state)
    {
    case ConnState::Connecting: return L"\u21BB"; // ↻
    case ConnState::Connected:  return L"\u25CF"; // ●
    case ConnState::Paused:     return L"\u23F8"; // ⏸
    case ConnState::Resumed:    return L"\u25B8"; // ▸
    default:                    return L"\u25CB"; // ○
    }
}

inline const wchar_t* ConnStateLabel(ConnState state)
{
    switch (state)
    {
    case ConnState::Connecting: return L"Connecting";
    case ConnState::Connected:  return L"Connected";
    case ConnState::Paused:     return L"Paused";
    case ConnState::Resumed:    return L"Resumed";
    default:                    return L"Disconnected";
    }
}
