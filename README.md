<div align="center">

  <img src="resources/icons/bluetooth.svg" alt="BTAR logo" width="96" height="96" />

  # Bluetooth Audio Receiver (BTAR)

  **Turn your Windows PC into a Bluetooth audio receiver.**

  Pair your phone, connect it from BTAR, and play audio through your PC speakers with a lightweight native app.

  <p>
    <a href="https://github.com/arooshbd2122/BTAR/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/arooshbd2122/BTAR/build.yml?branch=main&style=for-the-badge&label=Windows%20Build" alt="Windows Build" /></a>
    <a href="https://github.com/arooshbd2122/BTAR/releases"><img src="https://img.shields.io/github/v/release/arooshbd2122/BTAR?style=for-the-badge&label=Release" alt="Release" /></a>
    <img src="https://img.shields.io/badge/platform-Windows%2010%2F11-0078D6?style=for-the-badge&logo=windows&logoColor=white" alt="Platform" />
    <img src="https://img.shields.io/badge/language-C%2B%2B%2FWinRT-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++/WinRT" />
    <img src="https://img.shields.io/badge/UI-Win32%20%2B%20GDI%2B-2d2d2d?style=for-the-badge" alt="Win32 + GDI+" />
  </p>

  <p>
    <a href="#about">About</a> |
    <a href="#features">Features</a> |
    <a href="#download">Download</a> |
    <a href="#getting-started">Getting Started</a> |
    <a href="#usage">Usage</a> |
    <a href="#hotkeys">Hotkeys</a> |
    <a href="#roadmap">Roadmap</a> |
    <a href="#build">Build</a> |
    <a href="#limitations">Limitations</a>
  </p>

</div>

---

## About

**BTAR (Bluetooth Audio Receiver)** is a small Windows desktop app that lets your PC receive audio from a paired phone or device over Bluetooth (A2DP sink).

It is built with **C++/WinRT** and a native **Win32/GDI+** UI. No Electron, no browser runtime, and no heavy background stack.

> [!NOTE]
> BTAR focuses on being simple and native. Volume and HUD controls are planned, but the current release keeps the UI to features that are reliable across Windows setups.

## Features

### Current

- **Phone-to-PC audio**: Receive Bluetooth audio using Windows `AudioPlaybackConnection` (A2DP sink).
- **Multiple devices**: Connect more than one paired device.
- **Tray-first design**: Minimize or close to tray and keep BTAR out of the way.
- **Connection notifications**: Optional toasts when devices connect or disconnect, with a configurable notification limit.
- **Connect/disconnect hotkey**: Quickly toggle a connection from anywhere.
- **Light / Dark / System theme**: Pick the look that fits your desktop.
- **Always on top**: Keep the window visible when you want it.
- **Launch on startup**: Optional Windows startup registration.
- **Settings import/export**: Save or restore app settings as a `.ini` file.
- **Single-instance app**: Prevents duplicate BTAR windows.

### Tray behavior

- The tray menu shows up to **5 most recently used** devices (connected or disconnected) with status.
- That short list is remembered between launches.
- The full device list stays available in the main app.

## Download

- **Latest release, recommended**: [GitHub Releases](https://github.com/arooshbd2122/BTAR/releases)
- **CI builds**: [GitHub Actions](https://github.com/arooshbd2122/BTAR/actions/workflows/build.yml) (pick a successful run and download the `BTAR-Windows` artifact)

If Windows shows a SmartScreen warning, see [SmartScreen](#smartscreen).

## Getting Started

### Requirements

- **Windows 10 or 11** with Bluetooth A2DP sink support
- A phone or device already paired in Windows Bluetooth settings
- Bluetooth enabled on both devices

### Install and Run

1. Download the latest `.exe` from [Releases](https://github.com/arooshbd2122/BTAR/releases).
2. Run `BTAR.exe`.
3. Pair your phone in Windows Bluetooth settings first if you have not already.

## Usage

1. Pair your phone with Windows (Settings > Bluetooth and devices).
2. Open BTAR and click **Refresh** if needed.
3. Select your device and connect.
4. Start playing audio on your phone. It should play through your PC speakers.

### Settings

BTAR includes a settings panel for:

- Theme (System, Light, or Dark)
- Always on top
- Notifications (connect/disconnect) and notification limit
- Auto-reconnect and launch on startup
- Hotkey configuration
- Settings import/export

## Hotkeys

| Action | Default | Notes |
|---|---|---|
| Connect / disconnect | `Ctrl + Alt + D` | Connects the first available paired phone, or disconnects all active devices |

> [!TIP]
> You can change the connect/disconnect hotkey from **Settings > Hotkeys**.

## Roadmap

These features are planned and already exist in code paths behind a feature flag, but are **disabled in the current stable UI** until a reliable Windows volume-control path is confirmed across systems:

- [ ] Desktop HUD (hold hotkey) for quick volume control
- [ ] All devices volume slider (BTAR container volume)
- [ ] Individual per-device volume sliders
- [ ] Mute and unmute keybind
- [ ] Volume up and down keybinds
- [ ] Media key mute override option
- [ ] Volume profiles (save and apply levels)
- [ ] Volume and mute toast notifications

## Build

### Prerequisites

- Visual Studio 2022 Build Tools (or Visual Studio 2022) with C++
- CMake
- Windows 10 or 11 SDK

### Build (Release)

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The output binary is generated in `build/Release`. Local `bin/` folders are ignored by Git because they only hold test builds.

## SmartScreen

Windows SmartScreen may warn about unsigned newly distributed executables ("Windows protected your PC").

This is expected for an unsigned app without established reputation.

- Make sure you downloaded the `.exe` from the official BTAR release page.
- If you trust the source, click **More info**, then **Run anyway**.
- Local builds you compile yourself can also trigger this warning until signed.

## Limitations

- Bluetooth behavior depends on Windows drivers, hardware, and device support.
- Volume control is intentionally disabled in the current stable UI because Windows does not expose a reliable controllable endpoint for `AudioPlaybackConnection` A2DP streams on some systems, and AudioGraph input capture is not available for that route on tested systems.

## Project Structure

```text
.
+-- src/                  # App, window, tray, audio connection, device manager
+-- resources/            # Icons, manifest, resource scripts
+-- tools/                # Helper scripts for icons
+-- .github/workflows/    # CI build workflow
```

## Contributing

Issues and pull requests are welcome.

If you are reporting a bug, please include:

- Windows version
- Bluetooth adapter and device details
- What you expected versus what happened
- Steps to reproduce

## Acknowledgements

- Windows `AudioPlaybackConnection` (WinRT) for A2DP sink audio routing
- Native Win32/GDI+ UI for a lightweight desktop experience

---

<div align="center">
  <sub>Built by Aroosh. BTAR v1.1.1</sub>
</div>
