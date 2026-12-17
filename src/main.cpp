#include <windows.h>
#include <objidl.h> // IStream, needed by the GDI+ headers under WIN32_LEAN_AND_MEAN
#include <gdiplus.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <shellapi.h>
#include <shlobj_core.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "AppShared.h"
#include "AudioConnection.h"
#include "CornerToast.h"
#include "DeviceManager.h"
#include "MainWindow.h"
#include "MixerHud.h"
#include "TrayIcon.h"

#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "Comdlg32.lib")
#pragma comment(lib, "Shell32.lib")

namespace
{
    constexpr wchar_t kMutexName[] = L"Local\\BTAR.SingleInstance";
    constexpr wchar_t kRegistryPath[] = L"Software\\Bluetooth Audio Receiver";
    constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr wchar_t kRunValue[] = L"Bluetooth Audio Receiver";

    constexpr UINT_PTR kTimerAutoVolume = 1;
    constexpr UINT_PTR kTimerResumePulse = 3;
    constexpr UINT_PTR kTimerHudPoll = 5;
    constexpr UINT kAutoVolumeIntervalMs = 500;
    constexpr UINT kResumePulseMs = 1200;
    constexpr UINT kHudPollMs = 30;

    constexpr int kHotkeyToggleMute = 1;      // Ctrl+Alt+M
    constexpr int kHotkeyVolumeUp = 2;        // Ctrl+Alt+Up
    constexpr int kHotkeyVolumeDown = 3;      // Ctrl+Alt+Down
    constexpr int kHotkeyConnectToggle = 4;   // Ctrl+Alt+D
    constexpr int kHotkeyMediaOverride = 5;   // hardware media play/pause key
    constexpr int kHotkeyHudHold = 6;         // Ctrl+Alt+H (hold)

    // Only the connect/disconnect binding is exposed in the stable UI.
    constexpr int kActiveHotkeyCount = BTAR_VOLUME_FEATURES ? 5 : 1;
    constexpr int kTrayRecentLimit = 5;

    const std::wstring kDefaultHint =
        L"Tip: Bluetooth must be on for both devices, and your phone paired/connected in Windows first.";
    const std::wstring kConnectedHint =
        L"Audio is playing through this PC. Double-click a device to toggle it.";

    int ClampPercent(int v) { return (v < 0) ? 0 : (v > 100 ? 100 : v); }

    DWORD ReadRegDword(const wchar_t* name, DWORD def)
    {
        DWORD value = def;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, kRegistryPath, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            return value;
        return def;
    }

    std::wstring ReadRegString(const wchar_t* name)
    {
        DWORD size = 0;
        if (RegGetValueW(HKEY_CURRENT_USER, kRegistryPath, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
            size < sizeof(wchar_t))
        {
            return {};
        }

        std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 1, L'\0');
        DWORD bytes = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
        if (RegGetValueW(HKEY_CURRENT_USER, kRegistryPath, name, RRF_RT_REG_SZ, nullptr, buffer.data(), &bytes) != ERROR_SUCCESS)
            return {};
        return std::wstring(buffer.data());
    }

    void WriteRegDword(const wchar_t* name, DWORD value)
    {
        RegSetKeyValueW(HKEY_CURRENT_USER, kRegistryPath, name, REG_DWORD, &value, sizeof(value));
    }

    void WriteRegString(const wchar_t* name, const std::wstring& value)
    {
        RegSetKeyValueW(HKEY_CURRENT_USER, kRegistryPath, name, REG_SZ, value.c_str(),
                        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    }

    constexpr wchar_t kRecentDevicesName[] = L"TrayRecentDevices";
    constexpr wchar_t kRecentDevicesSeparator = L'|';

    std::vector<std::wstring> SplitRecentDevices(const std::wstring& value)
    {
        std::vector<std::wstring> ids;
        size_t start = 0;
        while (start <= value.size())
        {
            const size_t end = value.find(kRecentDevicesSeparator, start);
            const std::wstring id = value.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
            if (!id.empty()) ids.push_back(id);
            if (end == std::wstring::npos) break;
            start = end + 1;
        }
        return ids;
    }

    std::wstring ExePath()
    {
        wchar_t buffer[MAX_PATH]{};
        const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        return std::wstring(buffer, length);
    }

    // 1.0 stored hotkeys under Software\BTAR. Copy them once into the new
    // product-named key so custom shortcuts survive the rename.
    void MigrateLegacyHotkeys()
    {
        HKEY legacy = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\BTAR", 0, KEY_READ, &legacy) != ERROR_SUCCESS)
            return;

        const wchar_t* names[] = {
            L"HotkeyMuteMod", L"HotkeyMuteVk",
            L"HotkeyVolUpMod", L"HotkeyVolUpVk",
            L"HotkeyVolDownMod", L"HotkeyVolDownVk",
            L"HotkeyConnMod", L"HotkeyConnVk",
        };

        for (const wchar_t* name : names)
        {
            DWORD value = 0;
            DWORD size = sizeof(value);
            if (RegGetValueW(legacy, nullptr, name, RRF_RT_REG_DWORD,
                             nullptr, &value, &size) != ERROR_SUCCESS)
            {
                continue;
            }

            // Never overwrite a value the new key already has.
            DWORD existing = 0;
            if (RegGetValueW(HKEY_CURRENT_USER, kRegistryPath, name, RRF_RT_REG_DWORD,
                             nullptr, nullptr, &existing) == ERROR_SUCCESS)
            {
                continue;
            }

            RegSetKeyValueW(HKEY_CURRENT_USER, kRegistryPath, name, REG_DWORD,
                            &value, sizeof(value));
        }

        RegCloseKey(legacy);
    }

    std::wstring StartupCommand()
    {
        return L"\"" + ExePath() + L"\" --startup";
    }

    std::wstring ConfigFolder()
    {
        wchar_t buf[MAX_PATH]{};
        const DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return {};
        return std::wstring(buf) + L"\\BluetoothAudioReceiver";
    }

    struct SettingDef { const wchar_t* name; bool isString; };
    const SettingDef kSettingsDefs[] = {
        { L"Theme", false },
        { L"AutoReconnect", false },
        { L"AutoVolume", false },
        { L"AlwaysOnTop", false },
        { L"OverrideMediaKey", false },
        { L"HudCorner", false },
        { L"HudInvert", false },
        { L"NotifyConnect", false },
        { L"NotifyVolume", false },
        { L"NotifyMute", false },
        { L"NotifyLimit", false },
        { L"ProfilesEnabled", false },
        { L"SystemAudioEnabled", false },
        { L"ActiveProfile", true },
        { L"VolumeProfiles", true },
        { L"HotkeyMuteMod", false }, { L"HotkeyMuteVk", false },
        { L"HotkeyVolUpMod", false }, { L"HotkeyVolUpVk", false },
        { L"HotkeyVolDownMod", false }, { L"HotkeyVolDownVk", false },
        { L"HotkeyConnMod", false }, { L"HotkeyConnVk", false },
        { L"HotkeyHudMod", false }, { L"HotkeyHudVk", false },
        { L"LastDevice", true },
        { L"TrayRecentDevices", true },
    };

    bool ExportSettingsFile(const std::wstring& path)
    {
        std::wstring content = L"# Bluetooth Audio Receiver settings\r\n";
        for (const auto& def : kSettingsDefs)
        {
            if (def.isString)
            {
                std::wstring v = ReadRegString(def.name);
                // escape newlines/backslashes minimally
                std::wstring esc;
                for (wchar_t c : v) { if (c == L'\\') esc += L"\\\\"; else if (c == L'\r') esc += L"\\r"; else if (c == L'\n') esc += L"\\n"; else esc += c; }
                content += def.name; content += L"="; content += esc; content += L"\r\n";
            }
            else
            {
                // Only write if present? Write current/read value (defaults included) for completeness.
                DWORD v = ReadRegDword(def.name, 0xFFFFFFFF);
                if (v == 0xFFFFFFFF)
                {
                    // not set; skip
                    continue;
                }
                content += def.name; content += L"="; content += std::to_wstring(v); content += L"\r\n";
            }
        }
        HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        // UTF-16LE BOM
        const wchar_t bom = 0xFEFF;
        DWORD written = 0;
        WriteFile(f, &bom, sizeof(bom), &written, nullptr);
        WriteFile(f, content.data(), static_cast<DWORD>(content.size() * sizeof(wchar_t)), &written, nullptr);
        CloseHandle(f);
        return true;
    }

    std::wstring UnescapeSetting(const std::wstring& s)
    {
        std::wstring out; out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == L'\\' && i + 1 < s.size())
            {
                wchar_t n = s[i + 1];
                if (n == L'\\') { out += L'\\'; ++i; continue; }
                if (n == L'n') { out += L'\n'; ++i; continue; }
                if (n == L'r') { out += L'\r'; ++i; continue; }
            }
            out += s[i];
        }
        return out;
    }

    bool ImportSettingsFile(const std::wstring& path)
    {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        DWORD size = GetFileSize(f, nullptr);
        if (size == INVALID_FILE_SIZE || size > 1024 * 128) { CloseHandle(f); return false; }
        std::vector<char> bytes(size);
        DWORD read = 0;
        if (!ReadFile(f, bytes.data(), size, &read, nullptr)) { CloseHandle(f); return false; }
        CloseHandle(f);

        std::wstring text;
        if (read >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE)
        {
            text.assign(reinterpret_cast<const wchar_t*>(bytes.data() + 2), (read - 2) / sizeof(wchar_t));
        }
        else
        {
            // UTF-8/ASCII fallback
            int wlen = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(read), nullptr, 0);
            std::vector<wchar_t> w(wlen);
            MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(read), w.data(), wlen);
            text.assign(w.begin(), w.end());
        }

        // Parse lines
        size_t start = 0;
        while (start < text.size())
        {
            size_t end = text.find_first_of(L"\r\n", start);
            std::wstring line = text.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
            if (end == std::wstring::npos) start = text.size();
            else start = end + 1;
            while (start < text.size() && (text[start] == L'\r' || text[start] == L'\n')) { if (text[start] == L'\n') { ++start; break; } ++start; }

            if (line.empty() || line[0] == L'#') continue;
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring key = line.substr(0, eq);
            std::wstring val = line.substr(eq + 1);

            // match known key
            const SettingDef* def = nullptr;
            for (const auto& d : kSettingsDefs) if (key == d.name) { def = &d; break; }
            if (!def) continue;

            if (def->isString)
            {
                WriteRegString(def->name, UnescapeSetting(val));
            }
            else
            {
                try
                {
                    DWORD num = static_cast<DWORD>(std::stoul(val));
                    WriteRegDword(def->name, num);
                }
                catch (...) { }
            }
        }
        return true;
    }

    bool IsRunAtStartup()
    {
        DWORD size = 0;
        if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ,
                         nullptr, nullptr, &size) != ERROR_SUCCESS || size < sizeof(wchar_t))
        {
            return false;
        }

        std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 1, L'\0');
        DWORD bytes = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
        if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ,
                         nullptr, buffer.data(), &bytes) != ERROR_SUCCESS)
        {
            return false;
        }
        return std::wstring(buffer.data()) == StartupCommand();
    }

    bool SetRunAtStartup(bool enabled)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE,
                            nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return false;
        }

        LONG result = ERROR_SUCCESS;
        if (enabled)
        {
            const std::wstring command = StartupCommand();
            result = RegSetValueExW(key, kRunValue, 0, REG_SZ,
                                    reinterpret_cast<const BYTE*>(command.c_str()),
                                    static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        }
        else
        {
            result = RegDeleteValueW(key, kRunValue);
            if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
        }
        RegCloseKey(key);
        return result == ERROR_SUCCESS;
    }

    bool CommandLineHasStartupFlag()
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) return false;

        bool found = false;
        for (int i = 1; i < argc; ++i)
        {
            if (wcscmp(argv[i], L"--startup") == 0)
            {
                found = true;
                break;
            }
        }
        LocalFree(argv);
        return found;
    }

    std::wstring HotkeyLabel(UINT mods, UINT vk)
    {
        std::wstring s;
        if (mods & MOD_CONTROL) s += L"Ctrl+";
        if (mods & MOD_ALT) s += L"Alt+";
        if (mods & MOD_SHIFT) s += L"Shift+";
        if (vk >= 'A' && vk <= 'Z') s += static_cast<wchar_t>(vk);
        else if (vk >= '0' && vk <= '9') s += static_cast<wchar_t>(vk);
        else if (vk == VK_UP) s += L"Up";
        else if (vk == VK_DOWN) s += L"Down";
        else if (vk == VK_LEFT) s += L"Left";
        else if (vk == VK_RIGHT) s += L"Right";
        else if (vk == VK_SPACE) s += L"Space";
        else s += L"Key " + std::to_wstring(vk);
        return s;
    }

        struct VolumeController
    {
        winrt::com_ptr<IMMDeviceEnumerator> enumerator;
        winrt::com_ptr<IAudioEndpointVolume> endpoint;       // for peak meter / device binding
        winrt::com_ptr<::ISimpleAudioVolume> session;       // per-process "container" volume
        winrt::com_ptr<IAudioMeterInformation> meter;
        std::wstring endpointId;
        int desiredPercent = 100;
        bool desiredMute = false;
        bool hasDesired = false;

        bool Init()
        {
            try
            {
                if (!enumerator)
                {
                    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                                  __uuidof(IMMDeviceEnumerator), enumerator.put_void());
                    if (FAILED(hr) || !enumerator) return false;
                }
                const bool ok = RefreshEndpoint();
                if (ok) ApplyDesired();
                return ok;
            }
            catch (...) { return false; }
        }

        bool RefreshEndpoint()
        {
            if (!enumerator) return false;
            winrt::com_ptr<IMMDevice> device;
            HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
            if (FAILED(hr) || !device) return false;

            LPWSTR rawId = nullptr;
            std::wstring id;
            if (SUCCEEDED(device->GetId(&rawId)) && rawId)
            {
                id = rawId;
                CoTaskMemFree(rawId);
            }

            // Keep endpoint/meter fresh for auto-volume peak detection.
            device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, endpoint.put_void());
            device->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, meter.put_void());

            endpointId = id;
            session = nullptr;
            winrt::com_ptr<IAudioSessionManager2> mgr;
            hr = device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, mgr.put_void());
            if (SUCCEEDED(hr) && mgr)
            {
                // Per-process session volume: affects only this app's audio (the
                // paired phones), not the whole system. That is the "container".
                hr = mgr->GetSimpleAudioVolume(nullptr, FALSE, session.put());
                if (FAILED(hr) || !session)
                {
                    // Fallback: find a session owned by this process.
                    winrt::com_ptr<IAudioSessionEnumerator> sessions;
                    if (SUCCEEDED(mgr->GetSessionEnumerator(sessions.put())) && sessions)
                    {
                        int count = 0;
                        sessions->GetCount(&count);
                        const DWORD pid = GetCurrentProcessId();
                        for (int i = 0; i < count && !session; ++i)
                        {
                            winrt::com_ptr<IAudioSessionControl> ctl;
                            if (FAILED(sessions->GetSession(i, ctl.put())) || !ctl) continue;
                            winrt::com_ptr<IAudioSessionControl2> ctl2;
                            if (FAILED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), ctl2.put_void())) || !ctl2) continue;
                            DWORD sid = 0;
                            if (FAILED(ctl2->GetProcessId(&sid)) || sid != pid) continue;
                            ctl2->QueryInterface(__uuidof(::ISimpleAudioVolume), session.put_void());
                        }
                    }
                }
            }

            const bool ok = session != nullptr;
            if (ok) ApplyDesired();
            return ok;
        }

        void ApplyDesired()
        {
            if (!session || !hasDesired) return;
            const float scalar = ClampPercent(desiredPercent) / 100.0f;
            session->SetMasterVolume(scalar, nullptr);
            session->SetMute(desiredMute ? TRUE : FALSE, nullptr);
        }

        int GetPercent()
        {
            if (!session) RefreshEndpoint();
            if (session)
            {
                float scalar = 1.0f;
                if (SUCCEEDED(session->GetMasterVolume(&scalar)))
                    return ClampPercent(static_cast<int>(scalar * 100.0f + 0.5f));
            }
            return hasDesired ? ClampPercent(desiredPercent) : 100;
        }

        void SetPercent(int percent)
        {
            desiredPercent = ClampPercent(percent);
            hasDesired = true;
            if (!session) RefreshEndpoint();
            if (!session) return;
            const float scalar = desiredPercent / 100.0f;
            session->SetMasterVolume(scalar, nullptr);
        }

        float GetPeak()
        {
            if (!meter) RefreshEndpoint();
            if (!meter) return 0.0f;
            float peak = 0.0f;
            if (SUCCEEDED(meter->GetPeakValue(&peak))) return peak;
            return 0.0f;
        }

        bool GetMuted()
        {
            if (!session) RefreshEndpoint();
            if (!session) return hasDesired ? desiredMute : false;
            BOOL mute = FALSE;
            if (SUCCEEDED(session->GetMute(&mute))) return mute != FALSE;
            return hasDesired ? desiredMute : false;
        }

        void SetMuted(bool muted)
        {
            desiredMute = muted;
            hasDesired = true;
            if (!session) RefreshEndpoint();
            if (!session) return;
            session->SetMute(muted ? TRUE : FALSE, nullptr);
        }
    };

    // Real system output volume (Windows master). Only used when "System Audio"
    // control is enabled; "All" remains the BTAR container volume.
    struct SystemVolumeController
    {
        winrt::com_ptr<IMMDeviceEnumerator> enumerator;
        winrt::com_ptr<IAudioEndpointVolume> endpoint;
        std::wstring endpointId;

        bool Init()
        {
            try
            {
                if (!enumerator)
                {
                    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                                  __uuidof(IMMDeviceEnumerator), enumerator.put_void());
                    if (FAILED(hr) || !enumerator) return false;
                }
                return RefreshEndpoint();
            }
            catch (...) { return false; }
        }

        bool RefreshEndpoint()
        {
            if (!enumerator) return false;
            winrt::com_ptr<IMMDevice> device;
            HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
            if (FAILED(hr) || !device) return false;
            LPWSTR rawId = nullptr;
            std::wstring id;
            if (SUCCEEDED(device->GetId(&rawId)) && rawId) { id = rawId; CoTaskMemFree(rawId); }
            if (endpoint && id == endpointId) return true;
            endpointId = id;
            endpoint = nullptr;
            hr = device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, endpoint.put_void());
            return SUCCEEDED(hr) && endpoint != nullptr;
        }

        int GetPercent()
        {
            if (!endpoint) RefreshEndpoint();
            if (!endpoint) return 100;
            float scalar = 1.0f;
            if (SUCCEEDED(endpoint->GetMasterVolumeLevelScalar(&scalar)))
                return ClampPercent(static_cast<int>(scalar * 100.0f + 0.5f));
            return 100;
        }

        void SetPercent(int percent)
        {
            if (!endpoint) RefreshEndpoint();
            if (!endpoint) return;
            const float scalar = ClampPercent(percent) / 100.0f;
            endpoint->SetMasterVolumeLevelScalar(scalar, nullptr);
        }
    };
    // Incoming A2DP audio from each phone is exposed by Windows as an audio
    // endpoint. Its endpoint volume lets us balance phones independently, which
    // the AudioPlaybackConnection API does not expose directly.
    //
    // Endpoint ids are GUID-based, so the only stable links back to a phone are
    // its display name and the Bluetooth MAC buried in the device id. Both are
    // matched here after normalisation, and the resolved endpoint is cached so
    // dragging the slider does not enumerate devices on every frame.
    struct DeviceVolumeController
    {
        struct Endpoint
        {
            winrt::com_ptr<IMMDevice> device;
            winrt::com_ptr<IAudioEndpointVolume> volume;
            std::wstring friendly;
            std::wstring id;
            EDataFlow flow = eRender;
            int score = 0;
        };

        winrt::com_ptr<IMMDeviceEnumerator> enumerator;
        std::unordered_map<std::wstring, std::vector<Endpoint>> cache;
        std::unordered_map<std::wstring, std::wstring> lastDiag;

        bool Init()
        {
            if (enumerator) return true;
            try
            {
                HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                              __uuidof(IMMDeviceEnumerator), enumerator.put_void());
                return SUCCEEDED(hr) && enumerator;
            }
            catch (...) { return false; }
        }

        static std::wstring Property(IMMDevice* device, const PROPERTYKEY& key)
        {
            winrt::com_ptr<IPropertyStore> store;
            if (FAILED(device->OpenPropertyStore(STGM_READ, store.put())) || !store) return {};
            PROPVARIANT value;
            PropVariantInit(&value);
            std::wstring result;
            if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
                result = value.pwszVal;
            PropVariantClear(&value);
            return result;
        }

        static std::wstring DeviceId(IMMDevice* device)
        {
            LPWSTR raw = nullptr;
            std::wstring result;
            if (SUCCEEDED(device->GetId(&raw)) && raw)
            {
                result = raw;
                CoTaskMemFree(raw);
            }
            return result;
        }

        // Lowercase alphanumerics only, so "Line (Pixel 7)" and "pixel 7"
        // collapse to the same comparable form.
        static std::wstring Normalize(const std::wstring& text)
        {
            std::wstring out;
            out.reserve(text.size());
            for (wchar_t c : text)
                if (std::iswalnum(c)) out.push_back(static_cast<wchar_t>(std::towlower(c)));
            return out;
        }

        // Every hex character, in order. A Bluetooth id such as
        // "Bluetooth#Bluetooth00:11:22:33:44:55-AA:BB:CC:DD:EE:FF" becomes one
        // 24-character run containing both the radio and phone MACs.
        static std::wstring HexOnly(const std::wstring& text)
        {
            std::wstring out;
            out.reserve(text.size());
            for (wchar_t c : text)
                if (std::iswxdigit(c)) out.push_back(static_cast<wchar_t>(std::towlower(c)));
            return out;
        }

        static bool SharesMac(const std::wstring& phoneId, const std::wstring& haystack)
        {
            const std::wstring want = HexOnly(phoneId);
            const std::wstring have = HexOnly(haystack);
            if (want.size() < 12 || have.size() < 12) return false;
            for (size_t i = 0; i + 12 <= want.size(); ++i)
                if (have.find(want.substr(i, 12)) != std::wstring::npos)
                    return true;
            return false;
        }

        static int Score(const std::wstring& phoneId, const std::wstring& phoneName, IMMDevice* device)
        {
            const std::wstring friendly = Property(device, PKEY_Device_FriendlyName);
            const std::wstring desc = Property(device, PKEY_Device_DeviceDesc);
            const std::wstring iface = Property(device, PKEY_DeviceInterface_FriendlyName);
            const std::wstring instance = Property(device, PKEY_Device_InstanceId);
            const std::wstring id = DeviceId(device);

            int score = 0;
            const std::wstring wanted = Normalize(phoneName);
            const std::wstring hay = Normalize(friendly + L" " + desc + L" " + iface);
            if (wanted.size() >= 3 && hay.find(wanted) != std::wstring::npos)
                score = std::max(score, 2);

            // The endpoint name is often shorter or longer than the phone name
            // ("Pixel 7" vs "Line (Pixel 7)"), so test containment both ways.
            for (const std::wstring* part : { &friendly, &desc })
            {
                const std::wstring shortName = Normalize(*part);
                if (shortName.size() >= 4 && wanted.find(shortName) != std::wstring::npos)
                    score = std::max(score, 1);
            }

            if (SharesMac(phoneId, id) || SharesMac(phoneId, instance) ||
                SharesMac(phoneId, friendly) || SharesMac(phoneId, desc))
                score = std::max(score, 3);
            return score;
        }

        static std::wstring FlowName(EDataFlow flow)
        {
            return flow == eCapture ? L"capture" : (flow == eRender ? L"render" : L"unknown");
        }

        bool Resolve(const std::wstring& phoneId, const std::wstring& phoneName,
                     std::vector<Endpoint>& out, std::wstring* diag = nullptr)
        {
            out.clear();
            if (!Init())
            {
                if (diag) *diag = L"MMDeviceEnumerator init failed";
                return false;
            }

            struct Candidate
            {
                int score = 0;
                EDataFlow flow = eRender;
                winrt::com_ptr<IMMDevice> device;
                std::wstring friendly;
                std::wstring id;
            };
            std::vector<Candidate> candidates;
            std::wstring scan;

            for (EDataFlow flow : { eCapture, eRender })
            {
                winrt::com_ptr<IMMDeviceCollection> collection;
                if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, collection.put())) || !collection)
                    continue;

                UINT count = 0;
                if (FAILED(collection->GetCount(&count))) continue;

                for (UINT i = 0; i < count; ++i)
                {
                    winrt::com_ptr<IMMDevice> device;
                    if (FAILED(collection->Item(i, device.put())) || !device) continue;
                    const int score = Score(phoneId, phoneName, device.get());
                    const std::wstring friendly = Property(device.get(), PKEY_Device_FriendlyName);
                    const std::wstring id = DeviceId(device.get());
                    if (diag)
                    {
                        scan += L"[" + FlowName(flow) + L" score=" + std::to_wstring(score) + L"] " +
                                (friendly.empty() ? L"(no name)" : friendly) + L" | " + id + L"\n";
                    }
                    if (score <= 0) continue;
                    candidates.push_back(Candidate{ score, flow, device, friendly, id });
                }
            }

            bool usedFallback = false;
            if (candidates.empty())
            {
                // Last resort: some A2DP sink endpoints don't expose the phone
                // name/MAC in a way we recognize. If we can find Bluetooth endpoints,
                // apply to them (best effort) rather than doing nothing.
                for (EDataFlow flow : { eCapture, eRender })
                {
                    winrt::com_ptr<IMMDeviceCollection> collection;
                    if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, collection.put())) || !collection)
                        continue;
                    UINT count = 0;
                    if (FAILED(collection->GetCount(&count))) continue;
                    for (UINT i = 0; i < count; ++i)
                    {
                        winrt::com_ptr<IMMDevice> device;
                        if (FAILED(collection->Item(i, device.put())) || !device) continue;
                        const std::wstring id = Normalize(DeviceId(device.get()));
                        const std::wstring inst = Normalize(Property(device.get(), PKEY_Device_InstanceId));
                        const std::wstring friendlyRaw = Property(device.get(), PKEY_Device_FriendlyName);
                        const std::wstring desc = Property(device.get(), PKEY_Device_DeviceDesc);
                        const std::wstring friendly = Normalize(friendlyRaw);
                        const std::wstring descN = Normalize(desc);
                        const bool isBt = id.find(L"bthenum") != std::wstring::npos ||
                                          id.find(L"bthhfenum") != std::wstring::npos ||
                                          inst.find(L"bthenum") != std::wstring::npos ||
                                          inst.find(L"bthhfenum") != std::wstring::npos ||
                                          friendly.find(L"bluetooth") != std::wstring::npos ||
                                          descN.find(L"bluetooth") != std::wstring::npos;
                        if (isBt)
                        {
                            usedFallback = true;
                            candidates.push_back(Candidate{ 0, flow, device, friendlyRaw, DeviceId(device.get()) });
                        }
                    }
                }
            }

            if (candidates.empty())
            {
                if (diag)
                {
                    *diag = L"No matching active audio endpoint found for '" + phoneName + L"'.\nActive endpoints scanned:\n" +
                            (scan.empty() ? L"(none)\n" : scan);
                }
                return false;
            }

            std::stable_sort(candidates.begin(), candidates.end(),
                             [](const Candidate& a, const Candidate& b)
                             {
                                 if (a.score != b.score) return a.score > b.score;
                                 // Prefer capture over render for the same score.
                                 return a.flow == eCapture && b.flow != eCapture;
                             });

            const int best = candidates.front().score;
            for (auto& c : candidates)
            {
                // When we only have the single-endpoint fallback, apply it;
                // otherwise require the best real match score.
                if (best > 0 && c.score < best) continue;
                Endpoint ep;
                ep.device = c.device;
                ep.friendly = c.friendly;
                ep.id = c.id;
                ep.flow = c.flow;
                ep.score = c.score;
                if (FAILED(ep.device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                               ep.volume.put_void())) || !ep.volume)
                {
                    if (diag) *diag += L"Activate(IAudioEndpointVolume) failed for " + c.friendly + L"\n";
                    continue;
                }
                out.push_back(std::move(ep));
            }
            if (out.empty())
            {
                if (diag && diag->empty()) *diag = L"Matched endpoints found but could not activate IAudioEndpointVolume.";
                return false;
            }
            if (diag)
            {
                *diag = L"Resolved " + std::to_wstring(out.size()) + L" endpoint(s)" +
                        (usedFallback ? L" (bluetooth fallback)" : L"") + L" for '" + phoneName + L"'.\n" + scan;
            }
            return true;
        }

        bool Set(const std::wstring& phoneId, const std::wstring& phoneName, int percent, std::wstring* diag = nullptr)
        {
            if (!Init())
            {
                if (diag) *diag = L"MMDeviceEnumerator init failed";
                lastDiag[phoneId] = diag ? *diag : L"MMDeviceEnumerator init failed";
                return false;
            }

            const float scalar = ClampPercent(percent) / 100.0f;
            auto& eps = cache[phoneId];
            std::wstring resolveDiag;
            if (eps.empty() && !Resolve(phoneId, phoneName, eps, &resolveDiag))
            {
                lastDiag[phoneId] = resolveDiag;
                if (diag) *diag = resolveDiag;
                return false;
            }

            bool any = false;
            bool needRefresh = false;
            std::wstring applyDiag;
            for (auto& ep : eps)
            {
                if (!ep.volume) { needRefresh = true; continue; }
                HRESULT hr = ep.volume->SetMasterVolumeLevelScalar(scalar, nullptr);
                if (SUCCEEDED(hr))
                {
                    any = true;
                    applyDiag += L"OK " + FlowName(ep.flow) + L" score=" + std::to_wstring(ep.score) +
                                 L" '" + ep.friendly + L"' -> " + std::to_wstring(ClampPercent(percent)) + L"%\n";
                }
                else
                {
                    needRefresh = true;
                    applyDiag += L"FAIL(0x" + std::to_wstring((unsigned long)hr) + L") " + FlowName(ep.flow) +
                                 L" '" + ep.friendly + L"'\n";
                }
            }

            if (needRefresh)
            {
                std::vector<Endpoint> fresh;
                std::wstring refreshDiag;
                if (Resolve(phoneId, phoneName, fresh, &refreshDiag))
                {
                    eps = std::move(fresh);
                    for (auto& ep : eps)
                    {
                        if (!ep.volume) continue;
                        HRESULT hr = ep.volume->SetMasterVolumeLevelScalar(scalar, nullptr);
                        if (SUCCEEDED(hr))
                        {
                            any = true;
                            applyDiag += L"OK(refresh) " + FlowName(ep.flow) + L" score=" + std::to_wstring(ep.score) +
                                         L" '" + ep.friendly + L"' -> " + std::to_wstring(ClampPercent(percent)) + L"%\n";
                        }
                        else
                        {
                            applyDiag += L"FAIL(refresh 0x" + std::to_wstring((unsigned long)hr) + L") '" + ep.friendly + L"'\n";
                        }
                    }
                    if (!resolveDiag.empty()) applyDiag += L"Resolve: " + resolveDiag;
                    applyDiag += L"Refresh: " + refreshDiag;
                }
                else if (!any)
                {
                    eps.clear();
                    applyDiag += L"Refresh resolve failed: " + refreshDiag;
                }
            }

            if (applyDiag.empty()) applyDiag = resolveDiag;
            lastDiag[phoneId] = applyDiag;
            if (diag) *diag = applyDiag;
            return any;
        }

        void Forget(const std::wstring& phoneId)
        {
            cache.erase(phoneId);
        }

        void Clear()
        {
            cache.clear();
        }    };
}

class App
{
public:
    int Run(HINSTANCE hInstance, int nCmdShow, bool startMinimized);

private:
    struct Session
    {
        std::wstring id;
        std::wstring name;
        ConnState state = ConnState::Disconnected;
        std::unique_ptr<AudioConnection> audio;
    };

    void LoadSettings();
    void WireCallbacks();
    void RefreshDevices();
    void ApplyDevices();
    void ConnectDevice(std::wstring deviceId);
    void DisconnectDevice(std::wstring deviceId);
    void ToggleDevice(std::wstring deviceId);
    void DisconnectAll();
    void ShutdownSessions();
    void TogglePause();
    void FinishResumePulse();
    void UpdateTray();
    void UpdateHint();
    void EnsureTray();
    void HideTray();
    void Notify(const std::wstring& title, const std::wstring& text);
    void MaybeNotifyStartup();
    void ToastVolume(ToastKind kind, int percent);
    void ToastMute(bool muted);
    void ToastConnection(bool connected, const std::wstring& name);
    void SetStatus(StatusKind kind, const std::wstring& message);
    void ApplyAutoVolumeStep();
    void ApplyStartupRegistration(bool enabled);
    void RefreshHudTargets();
    void ShowMixerHud();
    int DeviceVolumeLevel(const std::wstring& deviceId) const;
    void SetDeviceVolume(const std::wstring& deviceId, int percent);
    void ApplyPendingDeviceVolumes();
    void ReapplyAllDeviceVolumes();
    int EffectiveDeviceVolume(const std::wstring& deviceId);
    void OnSessionOpenResult(const std::wstring& deviceId, bool ok, const std::wstring& message);
    void OnSessionStateChanged(const std::wstring& deviceId, bool open);
    void PersistLastDevice(const std::wstring& deviceId);
    void LoadRecentDevices();
    void SaveRecentDevices();
    void MarkDeviceUsed(const std::wstring& deviceId);

    void SyncProfilesToUi();
    void SaveProfiles();
    void ApplyProfile(int index, bool showHint = true);
    std::vector<std::wstring> ProfileNames() const;
    void CaptureProfileVolumes(VolumeProfileEntry& profile);
    void ApplyProfileToDevice(const std::wstring& deviceId);

    void UnregisterHotkeys();
    int RegisterHotkeys();
    void RefreshHotkeyLabels();

    Session* FindSession(const std::wstring& deviceId);
    const Session* FindSession(const std::wstring& deviceId) const;
    ConnState StateOf(const std::wstring& deviceId) const;
    int ActiveCount() const;
    int ConnectedCount() const;
    std::wstring DeviceName(const std::wstring& deviceId) const;
    std::wstring ConnectedNames() const;

    MainWindow m_window;
    DeviceManager m_devices;
    TrayIcon m_tray;
    MixerHud m_hud;
    CornerToast m_toast;
    VolumeController m_volume;
    SystemVolumeController m_systemVolume;
    DeviceVolumeController m_deviceVolumes;
    std::vector<Session> m_sessions;
    std::unordered_map<std::wstring, int> m_deviceVolumeLevels;
    std::unordered_set<std::wstring> m_deviceVolumePending;
    std::unordered_map<std::wstring, ULONGLONG> m_deviceVolumeRetryAt;
    std::unordered_map<std::wstring, int> m_deviceVolumeModifyScore; // for HUD "most modified" ordering
    std::unordered_map<std::wstring, ULONGLONG> m_deviceLastUsedTick; // tray recency (connect/disconnect)

    StatusKind m_status = StatusKind::Idle;
    bool m_autoVolumeEnabled = false;
    bool m_paused = false;
    bool m_alwaysOnTop = false;
    int m_themeMode = 0;

    bool m_autoReconnect = false;
    bool m_launchOnStartup = false;
    bool m_overrideMediaKey = false;
    bool m_mediaKeyRegistered = false;
    bool m_autoReconnectPending = false;
    int m_hudCorner = 3;
    bool m_hudInvert = false;
    bool m_notifyConnect = true;
    bool m_notifyVolume = true;
    bool m_notifyMute = true;
    int m_notifyLimit = 1;
    bool m_profilesEnabled = true;
    std::vector<VolumeProfileEntry> m_profiles;
    int m_activeProfile = -1;
    bool m_systemAudioEnabled = false;
    bool m_startupNotifyPending = false;
    bool m_startupNotifyAfterConnect = false;
    bool m_trayWanted = false;
    std::wstring m_autoReconnectId;

    UINT m_hkMuteMod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    UINT m_hkMuteVk = 'M';
    UINT m_hkVolUpMod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    UINT m_hkVolUpVk = VK_UP;
    UINT m_hkVolDownMod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    UINT m_hkVolDownVk = VK_DOWN;
    UINT m_hkConnMod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    UINT m_hkConnVk = 'D';
    UINT m_hkHudMod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    UINT m_hkHudVk = 'H';
};

static std::wstring EscapeTok(const std::wstring& s)
{
    std::wstring out; out.reserve(s.size());
    for (wchar_t c : s)
    {
        switch (c)
        {
        case L'\\': out += L"\\\\"; break;
        case L'\n': out += L"\\n"; break;
        case L'\r': out += L"\\r"; break;
        case L'\t': out += L"\\t"; break;
        case L';':  out += L"\\;"; break;
        case L'=':  out += L"\\="; break;
        default: out += c; break;
        }
    }
    return out;
}

static std::wstring UnescapeTok(const std::wstring& s)
{
    std::wstring out; out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == L'\\' && i + 1 < s.size())
        {
            wchar_t n = s[++i];
            if (n == L'n') out += L'\n';
            else if (n == L'r') out += L'\r';
            else if (n == L't') out += L'\t';
            else out += n; // includes \ ; =
        }
        else out += s[i];
    }
    return out;
}

static std::wstring SerializeProfiles(const std::vector<VolumeProfileEntry>& profiles)
{
    std::wstring out;
    for (size_t i = 0; i < profiles.size(); ++i)
    {
        const auto& p = profiles[i];
        if (i) out += L'\n';
        out += EscapeTok(p.name);
        out += L'\t';
        out += std::to_wstring(std::clamp(p.allVolume, 0, 100));
        out += L'\t';
        out += p.autoAdjust ? L"1" : L"0";
        out += L'\t';
        bool first = true;
        for (const auto& kv : p.deviceVolumes)
        {
            if (!first) out += L';';
            first = false;
            out += EscapeTok(kv.first);
            out += L'=';
            out += std::to_wstring(std::clamp(kv.second, 0, 100));
        }
    }
    return out;
}

static std::vector<VolumeProfileEntry> DeserializeProfiles(const std::wstring& text)
{
    std::vector<VolumeProfileEntry> out;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find(L'\n', start);
        std::wstring line = text.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (end == std::wstring::npos) start = text.size() + 1; else start = end + 1;
        if (line.empty()) continue;

        // split by tabs
        std::vector<std::wstring> fields;
        size_t fs = 0;
        while (fs <= line.size())
        {
            size_t fe = line.find(L'\t', fs);
            fields.push_back(line.substr(fs, fe == std::wstring::npos ? std::wstring::npos : fe - fs));
            if (fe == std::wstring::npos) break;
            fs = fe + 1;
        }
        if (fields.size() < 3) continue;
        VolumeProfileEntry p;
        p.name = UnescapeTok(fields[0]);
        try { p.allVolume = std::clamp(std::stoi(fields[1]), 0, 100); } catch (...) { p.allVolume = 100; }
        p.autoAdjust = (fields[2] == L"1");
        if (fields.size() >= 4)
        {
            const std::wstring& devs = fields[3];
            size_t ds = 0;
            while (ds <= devs.size() && !devs.empty())
            {
                size_t de = devs.find(L';', ds);
                std::wstring pair = devs.substr(ds, de == std::wstring::npos ? std::wstring::npos : de - ds);
                if (de == std::wstring::npos) ds = devs.size() + 1; else ds = de + 1;
                if (pair.empty()) continue;
                size_t eq = pair.find(L'=');
                if (eq == std::wstring::npos) continue;
                std::wstring id = UnescapeTok(pair.substr(0, eq));
                int vol = 100;
                try { vol = std::clamp(std::stoi(pair.substr(eq + 1)), 0, 100); } catch (...) { vol = 100; }
                if (!id.empty()) p.deviceVolumes[id] = vol;
            }
        }
        if (!p.name.empty()) out.push_back(std::move(p));
    }
    return out;
}

void App::LoadSettings()
{
    m_themeMode = std::clamp(static_cast<int>(ReadRegDword(L"Theme", 0)), 0, 2);
    m_autoReconnect = ReadRegDword(L"AutoReconnect", 0) != 0;
    m_autoVolumeEnabled = ReadRegDword(L"AutoVolume", 0) != 0;
    m_alwaysOnTop = ReadRegDword(L"AlwaysOnTop", 0) != 0;
    m_autoReconnectId = ReadRegString(L"LastDevice");
    m_launchOnStartup = IsRunAtStartup();
    m_overrideMediaKey = ReadRegDword(L"OverrideMediaKey", 0) != 0;
    m_hudCorner = std::clamp(static_cast<int>(ReadRegDword(L"HudCorner", 3)), 0, 3);
    m_hudInvert = ReadRegDword(L"HudInvert", 0) != 0;
    m_notifyConnect = ReadRegDword(L"NotifyConnect", 1) != 0;
    m_notifyVolume = ReadRegDword(L"NotifyVolume", 1) != 0;
    m_notifyMute = ReadRegDword(L"NotifyMute", 1) != 0;
    m_notifyLimit = std::clamp(static_cast<int>(ReadRegDword(L"NotifyLimit", 1)), 1, 5);
    m_profilesEnabled = ReadRegDword(L"ProfilesEnabled", 1) != 0;
    m_systemAudioEnabled = ReadRegDword(L"SystemAudioEnabled", 0) != 0;
    m_profiles = DeserializeProfiles(ReadRegString(L"VolumeProfiles"));
    m_activeProfile = -1;
    const std::wstring activeName = ReadRegString(L"ActiveProfile");
    if (!activeName.empty())
    {
        for (size_t i = 0; i < m_profiles.size(); ++i)
            if (m_profiles[i].name == activeName) { m_activeProfile = static_cast<int>(i); break; }
    }
}

static bool IsDarkThemePref()
{
    DWORD v = ReadRegDword(L"Theme", 0);
    if (v == 1) return false;
    if (v == 2)
    {
        DWORD useLight = 1; DWORD sz = sizeof(useLight);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &useLight, &sz) == ERROR_SUCCESS)
            return useLight == 0;
        return true;
    }
    return true;
}

static bool ThemedConfirm(HWND owner, const wchar_t* title, const wchar_t* message)
{
    // Simple modern themed modal (matches app palette). Kept compact.
    const bool dark = IsDarkThemePref();
    const COLORREF bg = dark ? RGB(24,24,27) : RGB(246,246,248);
    const COLORREF card = dark ? RGB(39,39,42) : RGB(255,255,255);
    const COLORREF text = dark ? RGB(244,244,245) : RGB(24,24,27);
    const COLORREF mut = dark ? RGB(161,161,170) : RGB(82,82,91);
    struct State { bool ok=false; COLORREF bg,card,text,mut; std::wstring title,message; bool dark; } st{false,bg,card,text,mut,title?title:L"",message?message:L"",dark};
    static const wchar_t* kCls = L"BTAR.ThemedConfirm";
    WNDCLASSEXW wc{}; wc.cbSize=sizeof(wc);
    wc.lpfnWndProc=[](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)->LRESULT{
        auto* s=(State*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
        switch(msg){
        case WM_NCCREATE:{ auto* cs=(CREATESTRUCTW*)lp; SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)cs->lpCreateParams); return TRUE; }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:{
            if(!s) break;
            PAINTSTRUCT ps; HDC hdc=BeginPaint(hwnd,&ps);
            RECT rc; GetClientRect(hwnd,&rc);
            HDC mem=CreateCompatibleDC(hdc); HBITMAP bmp=CreateCompatibleBitmap(hdc,rc.right,rc.bottom); auto old=SelectObject(mem,bmp);
            HBRUSH bgB=CreateSolidBrush(s->bg); FillRect(mem,&rc,bgB); DeleteObject(bgB);
            RECT card{16,16,rc.right-16,rc.bottom-16}; HBRUSH cB=CreateSolidBrush(s->card); HPEN cP=CreatePen(PS_SOLID,1,s->dark?RGB(63,63,70):RGB(228,228,231));
            auto oB=SelectObject(mem,cB); auto oP=SelectObject(mem,cP); RoundRect(mem,card.left,card.top,card.right,card.bottom,14,14); SelectObject(mem,oP); SelectObject(mem,oB); DeleteObject(cP); DeleteObject(cB);
            SetBkMode(mem,TRANSPARENT);
            HFONT titleF=CreateFontW(-20,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");
            HFONT bodyF=CreateFontW(-15,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");
            auto of=SelectObject(mem,titleF); SetTextColor(mem,s->text); RECT tr{32,30,rc.right-32,58}; DrawTextW(mem,s->title.c_str(),-1,&tr,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS);
            SelectObject(mem,bodyF); SetTextColor(mem,s->mut); RECT mr{32,62,rc.right-32,110}; DrawTextW(mem,s->message.c_str(),-1,&mr,DT_LEFT|DT_WORDBREAK);
            SelectObject(mem,of); DeleteObject(titleF); DeleteObject(bodyF);
            // buttons
            RECT del{rc.right-196,rc.bottom-56,rc.right-112,rc.bottom-24}; RECT can{rc.right-100,rc.bottom-56,rc.right-32,rc.bottom-24};
            HBRUSH delB=CreateSolidBrush(RGB(220,38,38)); HPEN delP=CreatePen(PS_SOLID,1,RGB(220,38,38)); auto ob=SelectObject(mem,delB); auto op=SelectObject(mem,delP); RoundRect(mem,del.left,del.top,del.right,del.bottom,8,8); SelectObject(mem,op); SelectObject(mem,ob); DeleteObject(delP); DeleteObject(delB);
            HBRUSH canB=CreateSolidBrush(s->dark?RGB(63,63,70):RGB(244,244,245)); HPEN canP=CreatePen(PS_SOLID,1,s->dark?RGB(82,82,91):RGB(212,212,216)); ob=SelectObject(mem,canB); op=SelectObject(mem,canP); RoundRect(mem,can.left,can.top,can.right,can.bottom,8,8); SelectObject(mem,op); SelectObject(mem,ob); DeleteObject(canP); DeleteObject(canB);
            HFONT btnF=CreateFontW(-14,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");
            of=SelectObject(mem,btnF); SetTextColor(mem,RGB(255,255,255)); DrawTextW(mem,L"Delete",-1,&del,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            SetTextColor(mem,s->text); DrawTextW(mem,L"Cancel",-1,&can,DT_CENTER|DT_VCENTER|DT_SINGLELINE); SelectObject(mem,of); DeleteObject(btnF);
            BitBlt(hdc,0,0,rc.right,rc.bottom,mem,0,0,SRCCOPY);
            SelectObject(mem,old); DeleteObject(bmp); DeleteDC(mem);
            EndPaint(hwnd,&ps); return 0;
        }
        case WM_LBUTTONDOWN:{
            if(!s) break; POINT p{(short)LOWORD(lp),(short)HIWORD(lp)}; RECT rc; GetClientRect(hwnd,&rc);
            RECT del{rc.right-196,rc.bottom-56,rc.right-112,rc.bottom-24}; RECT can{rc.right-100,rc.bottom-56,rc.right-32,rc.bottom-24};
            if(PtInRect(&del,p)){ s->ok=true; DestroyWindow(hwnd); return 0; }
            if(PtInRect(&can,p)){ DestroyWindow(hwnd); return 0; }
            // drag
            ReleaseCapture(); SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0); return 0;
        }
        case WM_KEYDOWN: if(wp==VK_ESCAPE){ DestroyWindow(hwnd); return 0;} if(wp==VK_RETURN){ if(s) s->ok=true; DestroyWindow(hwnd); return 0;} break;
        case WM_CLOSE: DestroyWindow(hwnd); return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    };
    wc.hInstance=GetModuleHandleW(nullptr); wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hbrBackground=CreateSolidBrush(bg); wc.lpszClassName=kCls; RegisterClassExW(&wc);
    const int W=460,H=190; RECT ro{0,0,0,0}; if(owner) GetWindowRect(owner,&ro);
    int x=owner? ro.left+((ro.right-ro.left)-W)/2 : (GetSystemMetrics(SM_CXSCREEN)-W)/2;
    int y=owner? ro.top +((ro.bottom-ro.top)-H)/2 : (GetSystemMetrics(SM_CYSCREEN)-H)/2;
    HWND hwnd=CreateWindowExW(WS_EX_DLGMODALFRAME,kCls,title,WS_POPUP|WS_VISIBLE,x,y,W,H,owner,nullptr,wc.hInstance,&st);
    if(!hwnd) return false;
    // rounded corners
    const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND; DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    BOOL darkMode = dark ? TRUE : FALSE; DwmSetWindowAttribute(hwnd, 20, &darkMode, sizeof(darkMode));
    EnableWindow(owner,FALSE); ShowWindow(hwnd,SW_SHOW); SetForegroundWindow(hwnd);
    MSG msg; while(IsWindow(hwnd) && GetMessageW(&msg,nullptr,0,0)){ if(!IsDialogMessageW(hwnd,&msg)){ TranslateMessage(&msg); DispatchMessageW(&msg);} }
    EnableWindow(owner,TRUE); if(owner) SetForegroundWindow(owner);
    return st.ok;
}

static bool ThemedPrompt(HWND owner, const wchar_t* title, const wchar_t* label, std::wstring& out, bool& ok)
{
    ok = false;
    out.clear();
    const bool dark = IsDarkThemePref();
    const COLORREF bg = dark ? RGB(20, 20, 20) : RGB(246, 246, 246);
    const COLORREF surface = dark ? RGB(34, 34, 34) : RGB(255, 255, 255);
    const COLORREF text = dark ? RGB(240, 240, 240) : RGB(20, 20, 20);
    const COLORREF border = dark ? RGB(70, 70, 70) : RGB(200, 200, 200);
    const COLORREF accent = dark ? RGB(96, 165, 250) : RGB(37, 99, 235);

    struct State { std::wstring* out; bool* ok; bool dark; COLORREF bg,surface,text,border,accent; HWND edit=nullptr; } st{ &out, &ok, dark,bg,surface,text,border,accent,nullptr };

    static const wchar_t* kCls = L"BTAR.ThemedPrompt";
    WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_NCCREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return TRUE;
        }
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        {
            if (!s) break;
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, s->text);
            SetBkColor(hdc, s->bg);
            static HBRUSH b = nullptr; if (b) DeleteObject(b); b = CreateSolidBrush(s->bg); return (LRESULT)b;
        }
        case WM_CTLCOLOREDIT:
        {
            if (!s) break;
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, s->text);
            SetBkColor(hdc, s->surface);
            static HBRUSH b2 = nullptr; if (b2) DeleteObject(b2); b2 = CreateSolidBrush(s->surface); return (LRESULT)b2;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDOK)
            {
                if (s && s->edit && s->out) { wchar_t t[128]{}; GetWindowTextW(s->edit, t, 128); *s->out = t; *s->ok = true; }
                DestroyWindow(hwnd); return 0;
            }
            if (LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
            break;
        case WM_CLOSE: DestroyWindow(hwnd); return 0;
        case WM_KEYDOWN: if (wp == VK_ESCAPE) { DestroyWindow(hwnd); return 0; } break;
        case WM_NCDESTROY: return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    };
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(bg);
    wc.lpszClassName = kCls;
    RegisterClassExW(&wc);

    const int W = 420, H = 170;
    RECT rcOwner{0,0,0,0}; if (owner) GetWindowRect(owner, &rcOwner);
    int x = rcOwner.left + ((rcOwner.right-rcOwner.left)-W)/2;
    int y = rcOwner.top + ((rcOwner.bottom-rcOwner.top)-H)/2;
    if (!owner) { x = (GetSystemMetrics(SM_CXSCREEN)-W)/2; y = (GetSystemMetrics(SM_CYSCREEN)-H)/2; }

    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kCls, title, WS_POPUP | WS_CAPTION | WS_SYSMENU,
                                x, y, W, H, owner, nullptr, wc.hInstance, &st);
    if (!hwnd) return false;

    HFONT font = CreateFontW(-15, 0,0,0, FW_NORMAL, FALSE,FALSE,FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH|FF_DONTCARE, L"Segoe UI");
    HWND lbl = CreateWindowExW(0, L"STATIC", label, WS_CHILD|WS_VISIBLE, 20, 18, 360, 24, hwnd, (HMENU)101, wc.hInstance, nullptr);
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL, 20, 48, 364, 30, hwnd, (HMENU)100, wc.hInstance, nullptr);
    HWND okBtn = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON, 214, 96, 80, 30, hwnd, (HMENU)IDOK, wc.hInstance, nullptr);
    HWND cancelBtn = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD|WS_VISIBLE|WS_TABSTOP, 304, 96, 80, 30, hwnd, (HMENU)IDCANCEL, wc.hInstance, nullptr);
    st.edit = edit;
    for (HWND c : {lbl, edit, okBtn, cancelBtn}) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);

    EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetFocus(edit);

    MSG msg;
    while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0))
    {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) { SendMessageW(hwnd, WM_COMMAND, IDOK, 0); continue; }
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(owner, TRUE);
    if (owner) SetForegroundWindow(owner);
    DeleteObject(font);
    while (!out.empty() && (out.front() == L' ' || out.front() == L'\t')) out.erase(out.begin());
    while (!out.empty() && (out.back() == L' ' || out.back() == L'\t')) out.pop_back();
    return ok && !out.empty();
}

std::vector<std::wstring> App::ProfileNames() const
{
    std::vector<std::wstring> names;
    names.reserve(m_profiles.size());
    for (const auto& p : m_profiles) names.push_back(p.name);
    return names;
}

void App::SaveProfiles()
{
    WriteRegDword(L"ProfilesEnabled", m_profilesEnabled ? 1 : 0);
    WriteRegString(L"VolumeProfiles", SerializeProfiles(m_profiles));
    const std::wstring active = (m_activeProfile >= 0 && m_activeProfile < static_cast<int>(m_profiles.size()))
        ? m_profiles[static_cast<size_t>(m_activeProfile)].name : L"";
    WriteRegString(L"ActiveProfile", active);
}

void App::SyncProfilesToUi()
{
    m_window.SetProfilesEnabled(m_profilesEnabled);
    m_window.SetProfiles(ProfileNames(), m_activeProfile);
    m_hud.SetProfilesEnabled(m_profilesEnabled);
    m_hud.SetProfiles(ProfileNames(), m_activeProfile);
}

void App::CaptureProfileVolumes(VolumeProfileEntry& profile)
{
    profile.allVolume = m_volume.GetPercent();
    profile.autoAdjust = m_autoVolumeEnabled;
    profile.deviceVolumes.clear();
    for (const auto& d : m_devices.Phones())
        profile.deviceVolumes[d.id] = std::clamp(DeviceVolumeLevel(d.id), 0, 100);
}

void App::ApplyProfileToDevice(const std::wstring& deviceId)
{
    if (!m_profilesEnabled) return;
    if (m_activeProfile < 0 || m_activeProfile >= static_cast<int>(m_profiles.size())) return;
    const auto& p = m_profiles[static_cast<size_t>(m_activeProfile)];
    auto it = p.deviceVolumes.find(deviceId);
    if (it == p.deviceVolumes.end()) return;
    SetDeviceVolume(deviceId, std::clamp(it->second, 0, 100));
    m_window.SetDeviceVolumePercent(deviceId, std::clamp(it->second, 0, 100));
}

void App::ApplyProfile(int index, bool showHint)
{
    if (!m_profilesEnabled) return;
    if (index < 0 || index >= static_cast<int>(m_profiles.size())) return;
    m_activeProfile = index;
    const auto& p = m_profiles[static_cast<size_t>(index)];

    m_volume.SetPercent(p.allVolume);
    m_window.SetVolumePercent(p.allVolume);

    m_autoVolumeEnabled = p.autoAdjust;
    m_window.SetAutoVolumeEnabled(m_autoVolumeEnabled);
    WriteRegDword(L"AutoVolume", m_autoVolumeEnabled ? 1 : 0);

    for (const auto& kv : p.deviceVolumes)
    {
        bool exists = false;
        for (const auto& d : m_devices.Phones()) { if (d.id == kv.first) { exists = true; break; } }
        if (!exists) continue;
        SetDeviceVolume(kv.first, std::clamp(kv.second, 0, 100));
        m_window.SetDeviceVolumePercent(kv.first, std::clamp(kv.second, 0, 100));
    }

    SaveProfiles();
    SyncProfilesToUi();
    ApplyDevices();
    if (showHint)
        m_window.SetHint(L"Profile applied: " + p.name);
}

int App::Run(HINSTANCE hInstance, int nCmdShow, bool startMinimized)
{
    LoadSettings();
    LoadRecentDevices();

    if (!m_window.Create(hInstance, startMinimized ? SW_HIDE : nCmdShow))
    {
        MessageBoxW(nullptr, L"Could not create the app window.", APP_NAME, MB_OK | MB_ICONERROR);
        return 1;
    }

    m_devices.SetPost(m_window.GetPost());
    m_volume.Init();
    m_deviceVolumes.Init();
    m_systemVolume.Init();

#if BTAR_VOLUME_FEATURES
    m_hud.Create(hInstance);
    m_hud.SetCorner(m_hudCorner);
    m_hud.SetInverted(m_hudInvert);
    m_hud.SetDark(m_window.IsDarkTheme());
#endif
    m_toast.Create(hInstance);
    m_toast.SetCorner(m_hudCorner);
    m_toast.SetDark(m_window.IsDarkTheme());
    m_toast.SetLimit(m_notifyLimit);
#if BTAR_VOLUME_FEATURES
    m_hud.SetOnVisibilityChanged([this](bool visible) { m_toast.SetHudVisible(visible); });
#endif
    m_window.SetThemeChangedHandler([this](bool dark)
    {
#if BTAR_VOLUME_FEATURES
        m_hud.SetDark(dark);
#endif
        m_toast.SetDark(dark);
    });
#if BTAR_VOLUME_FEATURES
    m_hud.SetOnVolumeChanged([this](const std::wstring& deviceId, int percent)
    {
        if (deviceId == L"__system__")
        {
            m_systemVolume.SetPercent(percent);
            m_window.SetSystemVolumePercent(percent);
        }
        else if (deviceId.empty())
        {
            m_volume.SetPercent(percent);
            m_window.SetVolumePercent(percent);
            if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
        }
        else
        {
            m_deviceVolumeModifyScore[deviceId] += 1; // user modified
            SetDeviceVolume(deviceId, percent);
            m_window.SetDeviceVolumePercent(deviceId, percent);
            if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
            RefreshHudTargets(); // re-order by most modified
        }
    });
    m_hud.SetOnProfileCycle([this](int delta)
    {
        if (!m_profilesEnabled || m_profiles.empty()) return;
        if (m_activeProfile < 0 || m_activeProfile >= static_cast<int>(m_profiles.size()))
            m_activeProfile = 0;
        else
        {
            const int count = static_cast<int>(m_profiles.size());
            m_activeProfile = (m_activeProfile + delta) % count;
            if (m_activeProfile < 0) m_activeProfile += count;
        }
        ApplyProfile(m_activeProfile, false);
    });
#endif

    m_window.SetThemeMode(m_themeMode);
    m_window.SetAutoReconnect(m_autoReconnect);
    m_window.SetLaunchOnStartup(m_launchOnStartup);
    m_window.SetAutoVolumeEnabled(m_autoVolumeEnabled);
    m_window.SetAlwaysOnTopEnabled(m_alwaysOnTop);
    m_window.SetOverrideMediaKey(m_overrideMediaKey);
    m_window.SetMixerCorner(m_hudCorner);
    m_window.SetMixerInvert(m_hudInvert);
    m_window.SetNotificationPrefs(m_notifyConnect, m_notifyVolume, m_notifyMute);
    m_window.SetNotificationLimit(m_notifyLimit);
    SyncProfilesToUi();
    m_window.SetSystemAudioEnabled(m_systemAudioEnabled);
    m_window.SetSystemVolumePercent(m_systemVolume.GetPercent());
    m_window.SetVolumePercent(m_volume.GetPercent());

    m_tray.SetOnOpen([this]() { m_window.ShowFromTray(); });
    m_tray.SetOnRefresh([this]() { RefreshDevices(); });
    m_tray.SetOnToggleDevice([this](const std::wstring& id) { ToggleDevice(id); });
    m_tray.SetOnDisconnectAll([this]() { DisconnectAll(); });
    m_tray.SetOnTogglePause([this]() { TogglePause(); });
    m_tray.SetOnExit([this]() { PostMessageW(m_window.Hwnd(), WM_CLOSE, 0, 0); });

    m_window.SetTrayHandler([this](WPARAM wParam, LPARAM lParam)
    {
        m_tray.HandleMessage(m_window.Hwnd(), wParam, lParam);
    });
    m_window.SetTaskbarCreatedHandler([this]()
    {
        // Explorer restarted (or only just became ready). Re-add the icon only
        // if the app is meant to be living in the tray right now.
        if (m_trayWanted) m_tray.Recreate();
    });
    m_window.SetMinimizeHandler([this]() { EnsureTray(); });
    m_window.SetShowHandler([this]() { HideTray(); });
    m_window.SetCloseHandler([this]()
    {
        // Failsafe shutdown: stop hotkeys/timers, close every audio connection,
        // remove the tray icon, then destroy the window.
        UnregisterHotkeys();
        KillTimer(m_window.Hwnd(), kTimerAutoVolume);
        KillTimer(m_window.Hwnd(), kTimerResumePulse);
        KillTimer(m_window.Hwnd(), kTimerHudPoll);
        m_hud.Destroy();
        m_toast.Destroy();
        m_devices.StopWatcher();
        ShutdownSessions();
        m_tray.Destroy();
        DestroyWindow(m_window.Hwnd());
    });

    WireCallbacks();

    m_window.SetHint(kDefaultHint);

    if (startMinimized)
    {
        m_startupNotifyPending = true;
        EnsureTray();
    }

    try
    {
        m_devices.StartWatcher();
    }
    catch (...)
    {
        // The initial scan below still runs, so the app stays usable without
        // live pairing updates; Refresh picks up changes.
        SetStatus(StatusKind::Error, L"Could not watch Bluetooth devices. Use Refresh after pairing.");
    }
    RefreshDevices();

    // Timer for auto-volume, and for keeping the slider in sync with system volume.
    SetTimer(m_window.Hwnd(), kTimerAutoVolume, kAutoVolumeIntervalMs, nullptr);

    MigrateLegacyHotkeys();
    m_hkMuteMod = ReadRegDword(L"HotkeyMuteMod", m_hkMuteMod);
    m_hkMuteVk = ReadRegDword(L"HotkeyMuteVk", m_hkMuteVk);
    m_hkVolUpMod = ReadRegDword(L"HotkeyVolUpMod", m_hkVolUpMod);
    m_hkVolUpVk = ReadRegDword(L"HotkeyVolUpVk", m_hkVolUpVk);
    m_hkVolDownMod = ReadRegDword(L"HotkeyVolDownMod", m_hkVolDownMod);
    m_hkVolDownVk = ReadRegDword(L"HotkeyVolDownVk", m_hkVolDownVk);
    m_hkConnMod = ReadRegDword(L"HotkeyConnMod", m_hkConnMod);
    m_hkConnVk = ReadRegDword(L"HotkeyConnVk", m_hkConnVk);
    m_hkHudMod = ReadRegDword(L"HotkeyHudMod", m_hkHudMod);
    m_hkHudVk = ReadRegDword(L"HotkeyHudVk", m_hkHudVk);
    m_hud.SetHoldKey(m_hkHudVk);
    const int hotkeysReady = RegisterHotkeys();
    RefreshHotkeyLabels();
    if (hotkeysReady < kActiveHotkeyCount)
        SetStatus(StatusKind::Error, L"One or more shortcuts are already in use. Rebind them in Settings.");

    // Auto-reconnect waits for the first device scan to finish.
    m_autoReconnectPending = m_autoReconnect && !m_autoReconnectId.empty();

    MSG message{};
    int getResult = 0;
    while ((getResult = GetMessageW(&message, nullptr, 0, 0)) > 0)
    {
        if (message.message == WM_HOTKEY)
        {
            switch (static_cast<int>(message.wParam))
            {
#if BTAR_VOLUME_FEATURES
            case kHotkeyToggleMute:
                TogglePause();
                break;
            case kHotkeyVolumeUp:
            {
                const int v = std::min(100, m_volume.GetPercent() + 5);
                m_volume.SetPercent(v);
                m_window.SetVolumePercent(v);
                ReapplyAllDeviceVolumes();
                if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
                if (m_hud.IsVisible()) RefreshHudTargets();
                ToastVolume(ToastKind::VolumeUp, v);
                break;
            }
            case kHotkeyVolumeDown:
            {
                const int v = std::max(0, m_volume.GetPercent() - 5);
                m_volume.SetPercent(v);
                m_window.SetVolumePercent(v);
                ReapplyAllDeviceVolumes();
                if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
                if (m_hud.IsVisible()) RefreshHudTargets();
                ToastVolume(ToastKind::VolumeDown, v);
                break;
            }
#endif
            case kHotkeyConnectToggle:
                if (ActiveCount() > 0)
                {
                    DisconnectAll();
                }
                else
                {
                    for (const auto& phone : m_devices.Phones())
                    {
                        if (!FindSession(phone.id))
                        {
                            ConnectDevice(phone.id);
                            break;
                        }
                    }
                }
                break;
#if BTAR_VOLUME_FEATURES
            case kHotkeyMediaOverride:
                TogglePause();
                break;
            case kHotkeyHudHold:
                ShowMixerHud();
                break;
#endif
            default:
                break;
            }
            continue;
        }

        if (message.message == WM_TIMER && message.wParam == kTimerAutoVolume)
        {
            ApplyPendingDeviceVolumes();
            if (m_autoVolumeEnabled && ConnectedCount() > 0 && !m_paused)
                ApplyAutoVolumeStep();
            if (!m_autoVolumeEnabled)
                m_window.SetVolumePercent(m_volume.GetPercent());
            continue;
        }

        if (message.message == WM_TIMER && message.wParam == kTimerResumePulse)
        {
            FinishResumePulse();
            continue;
        }

        if (message.message == WM_TIMER && message.wParam == kTimerHudPoll)
        {
            // Hold-to-open: as soon as the hotkey's main key comes up, fade the
            // overlay away. Modifiers may still be held.
            if ((GetAsyncKeyState(static_cast<int>(m_hkHudVk)) & 0x8000) == 0)
            {
                m_hud.Hide();
                KillTimer(m_window.Hwnd(), kTimerHudPoll);
            }
            continue;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    UnregisterHotkeys();
    if (HWND hwnd = m_window.Hwnd())
    {
        KillTimer(hwnd, kTimerAutoVolume);
        KillTimer(hwnd, kTimerResumePulse);
        KillTimer(hwnd, kTimerHudPoll);
    }
    m_devices.StopWatcher();
    ShutdownSessions();
    m_tray.Destroy();
    m_hud.Destroy();
    m_toast.Destroy();
    return getResult == 0 ? static_cast<int>(message.wParam) : 0;
}

void App::WireCallbacks()
{
    m_window.SetCallbacks(
        [this](const std::wstring& deviceId) { ToggleDevice(deviceId); },
        [this]() { RefreshDevices(); });

    m_window.SetDeviceVolumeCallback([this](const std::wstring& deviceId, int percent)
    {
        m_deviceVolumeModifyScore[deviceId] += 1;
        SetDeviceVolume(deviceId, percent);
        if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
        if (m_hud.IsVisible()) RefreshHudTargets();
    });

    m_window.SetNotificationCallback([this](int which, bool enabled)
    {
        switch (which)
        {
        case 0:
            m_notifyConnect = enabled;
            WriteRegDword(L"NotifyConnect", enabled ? 1 : 0);
            break;
        case 1:
            m_notifyVolume = enabled;
            WriteRegDword(L"NotifyVolume", enabled ? 1 : 0);
            break;
        case 2:
        default:
            m_notifyMute = enabled;
            WriteRegDword(L"NotifyMute", enabled ? 1 : 0);
            break;
        }
    });

    m_window.SetNotificationLimitCallback([this](int limit)
    {
        m_notifyLimit = std::clamp(limit, 1, 5);
        WriteRegDword(L"NotifyLimit", static_cast<DWORD>(m_notifyLimit));
        m_toast.SetLimit(m_notifyLimit);
    });

    m_window.SetSystemAudioCallbacks(
        [this](bool enabled)
        {
            m_systemAudioEnabled = enabled;
            WriteRegDword(L"SystemAudioEnabled", enabled ? 1 : 0);
            if (m_systemAudioEnabled)
            {
                m_systemVolume.Init();
                m_window.SetSystemVolumePercent(m_systemVolume.GetPercent());
            }
            m_window.SetSystemAudioEnabled(m_systemAudioEnabled);
            RefreshHudTargets();
        },
        [this](int percent)
        {
            m_systemVolume.SetPercent(percent);
            if (m_hud.IsVisible()) RefreshHudTargets();
        });

    m_window.SetProfilesCallbacks(
        [this](bool enabled)
        {
            m_profilesEnabled = enabled;
            if (!m_profilesEnabled) { /* profiles are kept, just hidden */ }
            SaveProfiles();
            SyncProfilesToUi();
            RefreshHudTargets();
        },
        [this](int index)
        {
            ApplyProfile(index);
        },
        [this]()
        {
            std::wstring name;
            bool ok = false;
            if (!ThemedPrompt(m_window.Hwnd(), L"New volume profile", L"Profile name:", name, ok)) return;
            // "Custom" is reserved (shown when no profile / manual changes)
            {
                std::wstring lower = name;
                for (auto& c : lower) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
                if (lower == L"custom")
                {
                    MessageBoxW(m_window.Hwnd(), L"\"Custom\" is reserved. Please choose a different name.", APP_NAME, MB_OK | MB_ICONINFORMATION);
                    return;
                }
            }
            VolumeProfileEntry p;
            p.name = name;
            CaptureProfileVolumes(p);
            int found = -1;
            for (size_t i = 0; i < m_profiles.size(); ++i)
                if (m_profiles[i].name == name) { found = static_cast<int>(i); break; }
            if (found >= 0) m_profiles[static_cast<size_t>(found)] = p;
            else { m_profiles.push_back(p); found = static_cast<int>(m_profiles.size()) - 1; }
            m_activeProfile = found;
            SaveProfiles();
            SyncProfilesToUi();
            m_window.SetHint(L"Profile saved: " + name);
        },
        [this](int index)
        {
            if (index < 0 || index >= static_cast<int>(m_profiles.size())) return;
            CaptureProfileVolumes(m_profiles[static_cast<size_t>(index)]);
            m_activeProfile = index;
            SaveProfiles();
            SyncProfilesToUi();
            m_window.SetHint(L"Profile updated: " + m_profiles[static_cast<size_t>(index)].name);
        },
        [this](int index)
        {
            if (index < 0 || index >= static_cast<int>(m_profiles.size())) return;
            const std::wstring name = m_profiles[static_cast<size_t>(index)].name;
            if (!ThemedConfirm(m_window.Hwnd(), APP_NAME, (L"Delete volume profile \"" + name + L"\"?").c_str()))
                return;
            m_profiles.erase(m_profiles.begin() + index);
            if (m_profiles.empty()) m_activeProfile = -1;
            else if (m_activeProfile == index) m_activeProfile = std::min(index, static_cast<int>(m_profiles.size()) - 1);
            else if (m_activeProfile > index) m_activeProfile--;
            SaveProfiles();
            SyncProfilesToUi();
            m_window.SetHint(L"Profile deleted: " + name);
        });

    m_window.SetSettingsFilesCallback([this](int action)
    {
        const std::wstring dir = ConfigFolder(); // default location hint only (no folder created)
        if (action == 0)
        {
            wchar_t file[MAX_PATH] = L"btar-settings.ini";
            OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = m_window.Hwnd();
            ofn.lpstrFilter = L"BTAR Settings (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
            ofn.lpstrDefExt = L"ini";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (GetSaveFileNameW(&ofn))
            {
                if (ExportSettingsFile(file)) m_window.SetHint(L"Settings exported.");
                else m_window.SetHint(L"Could not export settings.");
            }
            return;
        }

        if (action == 1)
        {
            wchar_t file[MAX_PATH] = L"";
            OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = m_window.Hwnd();
            ofn.lpstrFilter = L"BTAR Settings (*.ini)\0*.ini\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn))
            {
                if (ImportSettingsFile(file))
                {
                    LoadSettings();
                    LoadRecentDevices();
                    m_hkMuteMod = ReadRegDword(L"HotkeyMuteMod", m_hkMuteMod);
                    m_hkMuteVk = ReadRegDword(L"HotkeyMuteVk", m_hkMuteVk);
                    m_hkVolUpMod = ReadRegDword(L"HotkeyVolUpMod", m_hkVolUpMod);
                    m_hkVolUpVk = ReadRegDword(L"HotkeyVolUpVk", m_hkVolUpVk);
                    m_hkVolDownMod = ReadRegDword(L"HotkeyVolDownMod", m_hkVolDownMod);
                    m_hkVolDownVk = ReadRegDword(L"HotkeyVolDownVk", m_hkVolDownVk);
                    m_hkConnMod = ReadRegDword(L"HotkeyConnMod", m_hkConnMod);
                    m_hkConnVk = ReadRegDword(L"HotkeyConnVk", m_hkConnVk);
                    m_hkHudMod = ReadRegDword(L"HotkeyHudMod", m_hkHudMod);
                    m_hkHudVk = ReadRegDword(L"HotkeyHudVk", m_hkHudVk);
                    m_hud.SetHoldKey(m_hkHudVk);
                    RefreshHotkeyLabels();
                    m_window.SetThemeMode(m_themeMode);
                    m_window.SetAutoReconnect(m_autoReconnect);
                    m_window.SetLaunchOnStartup(m_launchOnStartup);
                    m_window.SetAutoVolumeEnabled(m_autoVolumeEnabled);
                    m_window.SetAlwaysOnTopEnabled(m_alwaysOnTop);
                    m_window.SetOverrideMediaKey(m_overrideMediaKey);
                    m_window.SetMixerCorner(m_hudCorner);
                    m_window.SetMixerInvert(m_hudInvert);
                    m_window.SetNotificationPrefs(m_notifyConnect, m_notifyVolume, m_notifyMute);
                    m_window.SetNotificationLimit(m_notifyLimit);
                    SyncProfilesToUi();
                    m_window.SetSystemAudioEnabled(m_systemAudioEnabled);
                    if (m_systemAudioEnabled) { m_systemVolume.Init(); m_window.SetSystemVolumePercent(m_systemVolume.GetPercent()); }
                    m_hud.SetCorner(m_hudCorner);
                    m_hud.SetInverted(m_hudInvert);
                    m_toast.SetCorner(m_hudCorner);
                    m_toast.SetLimit(m_notifyLimit);
                    UnregisterHotkeys();
                    const int hk = RegisterHotkeys();
                    if (hk < kActiveHotkeyCount)
                        m_window.SetHint(L"Settings imported (some hotkeys could not be registered).");
                    else
                        m_window.SetHint(L"Settings imported.");
                }
                else
                {
                    m_window.SetHint(L"Could not import settings.");
                }
            }
        }
    });

    m_window.SetOptionCallbacks(
        [this](int percent)
        {
            m_volume.SetPercent(percent);
            ReapplyAllDeviceVolumes();
            if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
            if (m_hud.IsVisible()) RefreshHudTargets();
        },
        [this](bool enabled)
        {
            m_autoVolumeEnabled = enabled;
            WriteRegDword(L"AutoVolume", enabled ? 1 : 0);
            if (m_activeProfile != -1) { m_activeProfile = -1; SaveProfiles(); SyncProfilesToUi(); }
            UpdateHint();
        },
        [this](bool enabled)
        {
            m_alwaysOnTop = enabled;
            WriteRegDword(L"AlwaysOnTop", enabled ? 1 : 0);
        },
        [this](int index)
        {
            // Release the global shortcuts so pressing an already-bound combo
            // is captured by the window instead of firing its action.
            UnregisterHotkeys();
            m_window.SetHotkeyCapture(index, true);
        },
        [this](int index, UINT mods, UINT vk)
        {
            struct HK { int id; UINT* mod; UINT* vk; const wchar_t* modName; const wchar_t* vkName; };
            HK map[] = {
#if BTAR_VOLUME_FEATURES
                { kHotkeyToggleMute, &m_hkMuteMod, &m_hkMuteVk, L"HotkeyMuteMod", L"HotkeyMuteVk" },
                { kHotkeyVolumeUp, &m_hkVolUpMod, &m_hkVolUpVk, L"HotkeyVolUpMod", L"HotkeyVolUpVk" },
                { kHotkeyVolumeDown, &m_hkVolDownMod, &m_hkVolDownVk, L"HotkeyVolDownMod", L"HotkeyVolDownVk" },
#endif
                { kHotkeyConnectToggle, &m_hkConnMod, &m_hkConnVk, L"HotkeyConnMod", L"HotkeyConnVk" },
#if BTAR_VOLUME_FEATURES
                { kHotkeyHudHold, &m_hkHudMod, &m_hkHudVk, L"HotkeyHudMod", L"HotkeyHudVk" },
#endif
            };
            if (index < 0 || static_cast<size_t>(index) >= sizeof(map) / sizeof(map[0])) return;
            HK& hk = map[index];
            const UINT oldMod = *hk.mod;
            const UINT oldVk = *hk.vk;

            UnregisterHotkeys();

            bool applied = false;
            *hk.mod = mods;
            *hk.vk = vk;
            if (RegisterHotKey(m_window.Hwnd(), hk.id, mods, vk))
            {
                applied = true;
                WriteRegDword(hk.modName, static_cast<DWORD>(mods));
                WriteRegDword(hk.vkName, static_cast<DWORD>(vk));
            }
            else
            {
                // Roll back to the previous binding and restore it.
                *hk.mod = oldMod;
                *hk.vk = oldVk;
                RegisterHotKey(m_window.Hwnd(), hk.id, oldMod, oldVk);
            }

            int ready = applied ? 1 : 0;
            for (auto& other : map)
            {
                if (other.id == hk.id) continue;
                if (RegisterHotKey(m_window.Hwnd(), other.id, *other.mod, *other.vk))
                    ++ready;
            }

            if (!applied)
                SetStatus(StatusKind::Error, L"That shortcut is already in use. Kept the previous one.");
            else if (ready < kActiveHotkeyCount)
                SetStatus(StatusKind::Error, L"Shortcut saved, but another shortcut is already in use.");
            else
                SetStatus(StatusKind::Idle, L"Shortcut updated.");

            RefreshHotkeyLabels();
            m_hud.SetHoldKey(m_hkHudVk);
            m_window.SetHotkeyCapture(-1, false);
        },
        [this](int mode)
        {
            m_themeMode = std::clamp(mode, 0, 2);
            WriteRegDword(L"Theme", static_cast<DWORD>(m_themeMode));
        },
        [this](bool enabled)
        {
            m_autoReconnect = enabled;
            WriteRegDword(L"AutoReconnect", enabled ? 1 : 0);
            if (enabled && m_autoReconnectId.empty())
                SetStatus(StatusKind::Idle, L"Connect a phone once so it can be remembered next launch.");
        },
        [this](bool enabled)
        {
            ApplyStartupRegistration(enabled);
        },
        [this](bool enabled)
        {
            m_overrideMediaKey = enabled;
            WriteRegDword(L"OverrideMediaKey", enabled ? 1 : 0);
            UnregisterHotkeys();
            RegisterHotkeys();
            if (!enabled)
                SetStatus(StatusKind::Idle, L"Play/pause key released.");
            else if (m_mediaKeyRegistered)
                SetStatus(StatusKind::Idle, L"Play/pause key now mutes the global volume.");
            else
                SetStatus(StatusKind::Error, L"Could not claim the play/pause key. Another app may be using it.");
        },
        [this](int corner)
        {
            m_hudCorner = std::clamp(corner, 0, 3);
            WriteRegDword(L"HudCorner", static_cast<DWORD>(m_hudCorner));
            m_hud.SetCorner(m_hudCorner);
            m_toast.SetCorner(m_hudCorner);
        },
        [this](bool inverted)
        {
            m_hudInvert = inverted;
            WriteRegDword(L"HudInvert", inverted ? 1 : 0);
            m_hud.SetInverted(inverted);
        });

    m_window.SetHotkeyCancelHandler([this]()
    {
        if (RegisterHotkeys() < kActiveHotkeyCount)
            SetStatus(StatusKind::Error, L"One or more shortcuts are already in use.");
    });

    m_devices.SetOnListChanged([this]() { ApplyDevices(); });
}

void App::UnregisterHotkeys()
{
    HWND hwnd = m_window.Hwnd();
    if (!hwnd) return;
#if BTAR_VOLUME_FEATURES
    UnregisterHotKey(hwnd, kHotkeyToggleMute);
    UnregisterHotKey(hwnd, kHotkeyVolumeUp);
    UnregisterHotKey(hwnd, kHotkeyVolumeDown);
    UnregisterHotKey(hwnd, kHotkeyConnectToggle);
    UnregisterHotKey(hwnd, kHotkeyMediaOverride);
    UnregisterHotKey(hwnd, kHotkeyHudHold);
    m_mediaKeyRegistered = false;
#else
    UnregisterHotKey(hwnd, kHotkeyConnectToggle);
    m_mediaKeyRegistered = false;
#endif
}

int App::RegisterHotkeys()
{
    HWND hwnd = m_window.Hwnd();
    if (!hwnd) return 0;
#if BTAR_VOLUME_FEATURES
    int ready = 0;
    if (RegisterHotKey(hwnd, kHotkeyToggleMute, m_hkMuteMod, m_hkMuteVk)) ++ready;
    if (RegisterHotKey(hwnd, kHotkeyVolumeUp, m_hkVolUpMod, m_hkVolUpVk)) ++ready;
    if (RegisterHotKey(hwnd, kHotkeyVolumeDown, m_hkVolDownMod, m_hkVolDownVk)) ++ready;
    if (RegisterHotKey(hwnd, kHotkeyConnectToggle, m_hkConnMod, m_hkConnVk)) ++ready;
    if (RegisterHotKey(hwnd, kHotkeyHudHold, m_hkHudMod, m_hkHudVk)) ++ready;

    m_mediaKeyRegistered = false;
    if (m_overrideMediaKey)
        m_mediaKeyRegistered = RegisterHotKey(hwnd, kHotkeyMediaOverride, MOD_NOREPEAT, VK_MEDIA_PLAY_PAUSE) != FALSE;
    return ready;
#else
    m_mediaKeyRegistered = false;
    int ready = 0;
    if (RegisterHotKey(hwnd, kHotkeyConnectToggle, m_hkConnMod, m_hkConnVk)) ++ready;
    return ready;
#endif
}

void App::RefreshHotkeyLabels()
{
#if BTAR_VOLUME_FEATURES
    m_window.SetHotkeys({
        {L"Pause / resume (mute)", HotkeyLabel(m_hkMuteMod, m_hkMuteVk)},
        {L"Volume up", HotkeyLabel(m_hkVolUpMod, m_hkVolUpVk)},
        {L"Volume down", HotkeyLabel(m_hkVolDownMod, m_hkVolDownVk)},
        {L"Connect / disconnect", HotkeyLabel(m_hkConnMod, m_hkConnVk)},
        {L"Hold for HUD", HotkeyLabel(m_hkHudMod, m_hkHudVk)},
    });
#else
    m_window.SetHotkeys({
        {L"Connect / disconnect", HotkeyLabel(m_hkConnMod, m_hkConnVk)},
    });
#endif
}

App::Session* App::FindSession(const std::wstring& deviceId)
{
    for (auto& session : m_sessions)
        if (session.id == deviceId) return &session;
    return nullptr;
}

const App::Session* App::FindSession(const std::wstring& deviceId) const
{
    for (const auto& session : m_sessions)
        if (session.id == deviceId) return &session;
    return nullptr;
}

ConnState App::StateOf(const std::wstring& deviceId) const
{
    const Session* session = FindSession(deviceId);
    return session ? session->state : ConnState::Disconnected;
}

int App::ActiveCount() const
{
    int count = 0;
    for (const auto& session : m_sessions)
        if (ConnStateActive(session.state)) ++count;
    return count;
}

int App::ConnectedCount() const
{
    int count = 0;
    for (const auto& session : m_sessions)
        if (ConnStateStreaming(session.state)) ++count;
    return count;
}

std::wstring App::DeviceName(const std::wstring& deviceId) const
{
    for (const auto& phone : m_devices.Phones())
        if (phone.id == deviceId) return phone.name;
    return deviceId;
}

std::wstring App::ConnectedNames() const
{
    std::wstring names;
    for (const auto& session : m_sessions)
    {
        if (!ConnStateStreaming(session.state)) continue;
        if (!names.empty()) names += L", ";
        names += session.name;
    }
    return names;
}

void App::RefreshHudTargets()
{
    std::vector<HudTarget> targets;
    targets.reserve(m_sessions.size() + 2);

    if (m_systemAudioEnabled)
    {
        HudTarget sys;
        sys.id = L"__system__";
        sys.name = L"Global";
        sys.percent = m_systemVolume.GetPercent();
        targets.push_back(std::move(sys));
    }

    HudTarget all;
    all.id = L"";
    all.name = L"All";
    all.percent = m_volume.GetPercent();
    targets.push_back(std::move(all));

    // Devices ordered by "most modified" (desc). Stable for equal scores.
    std::vector<const Session*> active;
    for (const auto& session : m_sessions)
        if (ConnStateActive(session.state)) active.push_back(&session);
    std::stable_sort(active.begin(), active.end(), [&](const Session* a, const Session* b) {
        const int sa = m_deviceVolumeModifyScore.count(a->id) ? m_deviceVolumeModifyScore[a->id] : 0;
        const int sb = m_deviceVolumeModifyScore.count(b->id) ? m_deviceVolumeModifyScore[b->id] : 0;
        return sa > sb;
    });

    for (const auto* session : active)
    {
        HudTarget target;
        target.id = session->id;
        target.name = session->name;
        target.percent = DeviceVolumeLevel(session->id);
        targets.push_back(std::move(target));
    }

    m_hud.SetTargets(std::move(targets));
}

void App::ShowMixerHud()
{
#if BTAR_VOLUME_FEATURES
    if (m_hud.IsVisible()) return;
    m_hud.SetHoldKey(m_hkHudVk);
    RefreshHudTargets();
    m_hud.Show();
    SetTimer(m_window.Hwnd(), kTimerHudPoll, kHudPollMs, nullptr);
#else
    return;
#endif
}

void App::RefreshDevices()
{
    m_window.SetScanning(true);
    SetStatus(StatusKind::Scanning, L"Scanning for paired phones...");
    m_devices.RefreshAsync();
}

void App::ApplyDevices()
{
    std::vector<DeviceRow> rows;
    rows.reserve(m_devices.Phones().size());
    for (const auto& phone : m_devices.Phones())
    {
        DeviceRow row;
        row.id = phone.id;
        row.name = phone.name;
        row.state = StateOf(phone.id);
        row.volume = DeviceVolumeLevel(phone.id);
        row.previousVolume = row.volume > 0 ? row.volume : 100;
        rows.push_back(std::move(row));
    }

    m_window.SetDevices(std::move(rows));
    m_window.SetScanning(m_devices.IsScanning());
    RefreshHudTargets();

    if (!m_devices.IsScanning() && m_status == StatusKind::Scanning)
    {
        const int connected = ConnectedCount();
        if (connected > 0)
        {
            if (connected == 1)
                SetStatus(StatusKind::Connected, L"Connected to " + ConnectedNames() + L".");
            else
                SetStatus(StatusKind::Connected, L"Connected to " + std::to_wstring(connected) + L" devices.");
        }
        else if (ActiveCount() > 0)
        {
            SetStatus(StatusKind::Connecting, L"Connecting...");
        }
        else if (m_devices.Phones().empty())
        {
            SetStatus(StatusKind::Idle, L"No paired phones found. Pair a phone in Windows Settings, then Refresh.");
        }
        else
        {
            SetStatus(StatusKind::Idle, L"Select a phone, then press Connect.");
        }
    }

    if (m_autoReconnectPending && !m_devices.IsScanning())
    {
        m_autoReconnectPending = false;
        bool found = false;
        for (const auto& phone : m_devices.Phones())
        {
            if (phone.id == m_autoReconnectId)
            {
                found = true;
                break;
            }
        }

        if (found)
        {
            m_startupNotifyAfterConnect = m_startupNotifyPending;
            ConnectDevice(m_autoReconnectId);
            return;
        }
    }

    if (m_trayWanted && !m_tray.IsCreated())
        EnsureTray();

    MaybeNotifyStartup();
    UpdateTray();
    UpdateHint();
}

void App::ConnectDevice(std::wstring deviceId)
{
    if (FindSession(deviceId)) return;
    MarkDeviceUsed(deviceId);

    Session session;
    session.id = deviceId;
    session.name = DeviceName(deviceId);
    session.state = ConnState::Connecting;
    session.audio = std::make_unique<AudioConnection>();
    session.audio->SetPost(m_window.GetPost());
    session.audio->SetOnOpenResult(
        [this, deviceId](bool ok, const std::wstring& message)
        {
            OnSessionOpenResult(deviceId, ok, message);
        });
    session.audio->SetOnStateChanged(
        [this, deviceId](bool open)
        {
            OnSessionStateChanged(deviceId, open);
        });

    m_sessions.push_back(std::move(session));

    // Apply current effective gain before open (AudioGraph path uses this).
    m_sessions.back().audio->SetGain(EffectiveDeviceVolume(m_sessions.back().id) / 100.0);

    SetStatus(StatusKind::Connecting, L"Connecting to " + m_sessions.back().name + L"...");
    m_window.SetHint(kDefaultHint);
    UpdateTray();
    ApplyDevices();

    m_sessions.back().audio->OpenAsync(deviceId);
}

void App::DisconnectDevice(std::wstring deviceId)
{
    auto it = std::find_if(m_sessions.begin(), m_sessions.end(),
                           [&](const Session& s) { return s.id == deviceId; });
    if (it == m_sessions.end()) return;
    MarkDeviceUsed(deviceId);

    const std::wstring name = it->name;
    if (it->audio) it->audio->Close();
    m_sessions.erase(it);
    m_deviceVolumes.Forget(deviceId);
    m_deviceVolumePending.erase(deviceId);
    m_deviceVolumeRetryAt.erase(deviceId);

    if (m_paused && ConnectedCount() == 0)
    {
        m_paused = false;
        m_volume.SetMuted(false);
        KillTimer(m_window.Hwnd(), kTimerResumePulse);
    }

    SetStatus(StatusKind::Idle, L"Disconnected from " + name + L".");
    ToastConnection(false, name);
    UpdateHint();
    UpdateTray();
    ApplyDevices();
}

void App::ToggleDevice(std::wstring deviceId)
{
    if (FindSession(deviceId)) DisconnectDevice(deviceId);
    else ConnectDevice(deviceId);
}

void App::DisconnectAll()
{
    if (m_sessions.empty())
    {
        SetStatus(StatusKind::Idle, L"No active connections.");
        return;
    }

    for (auto& session : m_sessions)
        if (session.audio) session.audio->Close();
    m_sessions.clear();
    m_deviceVolumes.Clear();
    m_deviceVolumePending.clear();
    m_deviceVolumeRetryAt.clear();

    if (m_paused)
    {
        m_paused = false;
        m_volume.SetMuted(false);
    }
    KillTimer(m_window.Hwnd(), kTimerResumePulse);

    SetStatus(StatusKind::Idle, L"All devices disconnected.");
    ToastConnection(false, L"All devices");
    UpdateHint();
    UpdateTray();
    ApplyDevices();
}

void App::ShutdownSessions()
{
    for (auto& session : m_sessions)
        if (session.audio) session.audio->Close();
    m_sessions.clear();
    m_deviceVolumes.Clear();
    m_deviceVolumePending.clear();
    m_deviceVolumeRetryAt.clear();
    if (m_paused)
    {
        m_paused = false;
        m_volume.SetMuted(false);
    }
}

void App::TogglePause()
{
    if (ConnectedCount() == 0)
    {
        SetStatus(StatusKind::Idle, L"No device to pause yet. Connect a phone first.");
        return;
    }

    m_paused = !m_paused;
    m_volume.SetMuted(m_paused);
    ReapplyAllDeviceVolumes();

    if (m_paused)
    {
        KillTimer(m_window.Hwnd(), kTimerResumePulse);
        for (auto& session : m_sessions)
            if (ConnStateStreaming(session.state)) session.state = ConnState::Paused;
        SetStatus(StatusKind::Connected, L"Paused (muted). Resume from the tray menu or Ctrl+Alt+M.");
    }
    else
    {
        for (auto& session : m_sessions)
            if (session.state == ConnState::Paused) session.state = ConnState::Resumed;
        SetTimer(m_window.Hwnd(), kTimerResumePulse, kResumePulseMs, nullptr);
        SetStatus(StatusKind::Connected, L"Resumed.");
    }

    UpdateHint();
    UpdateTray();
    ApplyDevices();
    ToastMute(m_paused);
}

void App::FinishResumePulse()
{
    KillTimer(m_window.Hwnd(), kTimerResumePulse);
    for (auto& session : m_sessions)
        if (session.state == ConnState::Resumed) session.state = ConnState::Connected;
    UpdateTray();
    ApplyDevices();
}

void App::UpdateTray()
{
    const int connected = ConnectedCount();
    const int active = ActiveCount();

    std::wstring tooltip = APP_NAME;
    if (connected > 0)
    {
        if (m_paused)
            tooltip += L" - paused";
        else if (connected == 1)
            tooltip += L" - 1 device connected";
        else
            tooltip += L" - " + std::to_wstring(connected) + L" devices connected";
    }
    else if (active > 0)
    {
        tooltip += L" - connecting";
    }
    else
    {
        tooltip += L" - idle";
    }

    m_tray.Update(tooltip);
    if (m_paused && connected > 0)
        m_tray.SetStatus(TrayStatus::Muted);
    else if (connected > 0)
        m_tray.SetStatus(TrayStatus::Active);
    else if (active > 0)
        m_tray.SetStatus(TrayStatus::Connecting);
    else
        m_tray.SetStatus(TrayStatus::Idle);

    std::vector<TrayDevice> devices;
    devices.reserve(m_devices.Phones().size());
    for (const auto& phone : m_devices.Phones())
    {
        TrayDevice d;
        d.id = phone.id;
        d.name = phone.name;
        d.state = StateOf(phone.id);
        auto it = m_deviceLastUsedTick.find(phone.id);
        // Include only devices that have been used (connected/disconnected) recently.
        // Currently active sessions also count.
        const bool used = (it != m_deviceLastUsedTick.end() && it->second > 0) || ConnStateActive(d.state);
        if (!used) continue;
        devices.push_back(std::move(d));
    }
    std::sort(devices.begin(), devices.end(), [&](const TrayDevice& a, const TrayDevice& b) {
        auto ta = m_deviceLastUsedTick.find(a.id);
        auto tb = m_deviceLastUsedTick.find(b.id);
        const ULONGLONG va = (ta == m_deviceLastUsedTick.end()) ? 0 : ta->second;
        const ULONGLONG vb = (tb == m_deviceLastUsedTick.end()) ? 0 : tb->second;
        if (va != vb) return va > vb;
        if (ConnStateActive(a.state) != ConnStateActive(b.state)) return ConnStateActive(a.state);
        return a.name < b.name;
    });
    if (devices.size() > kTrayRecentLimit) devices.resize(kTrayRecentLimit);
    m_tray.SetDevices(std::move(devices));
    m_tray.SetGlobalState(connected > 0, m_paused);
}

void App::UpdateHint()
{
    if (m_autoVolumeEnabled && ConnectedCount() > 0 && !m_paused)
        m_window.SetHint(L"Auto-adjust is on: volume nudges up/down with the output level.");
    else if (m_paused && ConnectedCount() > 0)
        m_window.SetHint(L"Audio is paused (muted). Resume from the tray menu or Ctrl+Alt+M.");
    else if (ConnectedCount() > 0)
        m_window.SetHint(kConnectedHint);
    else
        m_window.SetHint(kDefaultHint);
}

void App::EnsureTray()
{
    m_trayWanted = true;
    if (m_tray.IsCreated()) return;
    // The tray shows the small (shell-sized) variant so it stays crisp on the
    // taskbar at every DPI instead of being downscaled from the 32px icon.
    m_tray.Create(m_window.Hwnd(), m_window.SmallIcon(), APP_NAME);
    UpdateTray();
}

void App::HideTray()
{
    m_trayWanted = false;
    m_tray.Destroy();
}

void App::Notify(const std::wstring& title, const std::wstring& text)
{
    if (m_tray.IsCreated()) m_tray.Notify(title, text);
}

void App::ToastVolume(ToastKind kind, int percent)
{
    if (!m_notifyVolume) return;
    const int p = std::clamp(percent, 0, 100);
    m_toast.Show(kind, std::to_wstring(p) + L"%", L"Paired devices volume", p);
}

void App::ToastMute(bool muted)
{
    if (!m_notifyMute) return;
    const int p = m_volume.GetPercent();
    m_toast.Show(muted ? ToastKind::Mute : ToastKind::Unmute,
                 muted ? L"Muted" : L"Unmuted", L"Paired devices volume",
                 muted ? 0 : p);
}

void App::ToastConnection(bool connected, const std::wstring& name)
{
    if (!m_notifyConnect) return;
    m_toast.Show(connected ? ToastKind::Connect : ToastKind::Disconnect,
                 connected ? L"Connected" : L"Disconnected", name);
}

void App::MaybeNotifyStartup()
{
    if (!m_startupNotifyPending || m_startupNotifyAfterConnect) return;
    if (m_devices.IsScanning() || m_autoReconnectPending) return;

    m_startupNotifyPending = false;
    std::wstring text = L"Running in the background.";
    const std::wstring names = ConnectedNames();
    if (!names.empty()) text += L" Connected to " + names + L".";
    Notify(APP_NAME, text);
}

void App::SetStatus(StatusKind kind, const std::wstring& message)
{
    m_status = kind;
    m_window.SetStatus(kind, message);
}

void App::ApplyAutoVolumeStep()
{
#if BTAR_VOLUME_FEATURES
    const float peak = m_volume.GetPeak();
    int vol = m_volume.GetPercent();
    int newVol = vol;
    if (peak > 0.92f) newVol = vol - 2;
    else if (peak > 0.0f && peak < 0.02f) newVol = vol + 2;
    else return;

    newVol = ClampPercent(newVol);
    if (newVol == vol) return;
    m_volume.SetPercent(newVol);
    m_window.SetVolumePercent(newVol);
    ReapplyAllDeviceVolumes();
    if (m_hud.IsVisible()) RefreshHudTargets();
#else
    return;
#endif
}

void App::ApplyStartupRegistration(bool enabled)
{
    const bool wrote = SetRunAtStartup(enabled);
    m_launchOnStartup = IsRunAtStartup();
    m_window.SetLaunchOnStartup(m_launchOnStartup);

    if (!wrote)
        SetStatus(StatusKind::Error, L"Could not update Windows startup. Try again.");
    else if (m_launchOnStartup)
        SetStatus(StatusKind::Idle, L"Will start minimized with Windows.");
    else
        SetStatus(StatusKind::Idle, L"Removed from Windows startup.");
}

int App::DeviceVolumeLevel(const std::wstring& deviceId) const
{
    auto it = m_deviceVolumeLevels.find(deviceId);
    return it == m_deviceVolumeLevels.end() ? 100 : it->second;
}

int App::EffectiveDeviceVolume(const std::wstring& deviceId)
{
    // "All" is the BTAR container/master. Per-device is a secondary modifier.
    // Effective endpoint volume = All * Device / 100. Muted/pause forces 0.
    if (m_paused) return 0;
    const int all = ClampPercent(m_volume.GetPercent());
    const int dev = DeviceVolumeLevel(deviceId);
    return ClampPercent(static_cast<int>(std::lround((all * dev) / 100.0)));
}

void App::ReapplyAllDeviceVolumes()
{
    for (const auto& s : m_sessions)
    {
        if (s.id.empty()) continue;
        // Mark pending so we retry if endpoint wasn't ready yet.
        m_deviceVolumePending.insert(s.id);
    }
    // Apply immediately for any endpoints we can resolve now.
    const ULONGLONG now = GetTickCount64();
    std::wstring firstFail;
    bool anyFallback = false;
    for (auto& s : m_sessions)
    {
        if (s.id.empty()) continue;
        std::wstring name = s.name.empty() ? DeviceName(s.id) : s.name;
        const int effective = EffectiveDeviceVolume(s.id);
        if (s.audio) s.audio->SetGain(effective / 100.0);
        std::wstring diag;
        if (m_deviceVolumes.Set(s.id, name, effective, &diag))
        {
            m_deviceVolumePending.erase(s.id);
            m_deviceVolumeRetryAt.erase(s.id);
        }
        else
        {
            if (!m_systemAudioEnabled)
            {
                // No per-device BT endpoint exposed; fall back to default output so volume works.
                m_systemVolume.SetPercent(effective);
                m_deviceVolumePending.erase(s.id);
                m_deviceVolumeRetryAt.erase(s.id);
                anyFallback = true;
            }
            else
            {
                m_deviceVolumeRetryAt[s.id] = now;
                if (firstFail.empty())
                    firstFail = L"Volume endpoint not controlled for '" + name + L"' (effective " +
                               std::to_wstring(effective) + L"%). No BT endpoint; Global is enabled so fallback skipped. " + diag;
            }
        }
    }
    if (!firstFail.empty())
        SetStatus(StatusKind::Error, firstFail);
    else if (anyFallback)
        SetStatus(StatusKind::Idle, L"No per-device BT endpoint found; applied volume to default output (Global is off). Per-device independence unavailable on this system.");
}

void App::SetDeviceVolume(const std::wstring& deviceId, int percent)
{
    const int level = ClampPercent(percent);
    m_deviceVolumeLevels[deviceId] = level;

    // While a phone's endpoint has not appeared yet, keep the level queued and
    // avoid re-enumerating for every pixel of a slider drag.
    const ULONGLONG now = GetTickCount64();
    auto retry = m_deviceVolumeRetryAt.find(deviceId);
    if (m_deviceVolumePending.count(deviceId) &&
        retry != m_deviceVolumeRetryAt.end() && now - retry->second < 800)
        return;

    std::wstring name = DeviceName(deviceId);
    if (const Session* session = FindSession(deviceId))
        name = session->name;

    const int effective = EffectiveDeviceVolume(deviceId);
    if (auto* s = FindSession(deviceId); s && s->audio) s->audio->SetGain(effective / 100.0);
    std::wstring diag;
    if (m_deviceVolumes.Set(deviceId, name, effective, &diag))
    {
        m_deviceVolumePending.erase(deviceId);
        m_deviceVolumeRetryAt.erase(deviceId);
    }
    else
    {
        // No per-device BT endpoint exposed (common with AudioPlaybackConnection on some systems).
        // Fallback: if Global/system-audio control is disabled, control default render endpoint so volume still works.
        // (This is not per-device independent when multiple devices share the default endpoint.)
        if (!m_systemAudioEnabled)
        {
            m_systemVolume.SetPercent(effective);
            m_deviceVolumePending.erase(deviceId);
            m_deviceVolumeRetryAt.erase(deviceId);
            SetStatus(StatusKind::Idle,
                L"No per-device BT endpoint found for '" + name + L"'; applied volume to default output (Global is off).");
        }
        else
        {
            m_deviceVolumePending.insert(deviceId);
            m_deviceVolumeRetryAt[deviceId] = now;
            // Show debug info (auto-copied to clipboard by SetStatus on Error).
            SetStatus(StatusKind::Error,
                L"Volume endpoint not controlled for '" + name + L"'. No BT endpoint; Global is enabled so default-endpoint fallback was skipped. " + diag);
        }
    }
}

void App::ApplyPendingDeviceVolumes()
{
    const ULONGLONG now = GetTickCount64();
    for (auto it = m_deviceVolumePending.begin(); it != m_deviceVolumePending.end(); )
    {
        const std::wstring id = *it;

        // Back off to one retry every two seconds while the stream is missing.
        auto retry = m_deviceVolumeRetryAt.find(id);
        if (retry != m_deviceVolumeRetryAt.end() && now - retry->second < 2000)
        {
            ++it;
            continue;
        }

        std::wstring name = DeviceName(id);
        if (const Session* session = FindSession(id))
            name = session->name;

        const int effective = EffectiveDeviceVolume(id);
        if (auto* s = FindSession(id); s && s->audio) s->audio->SetGain(effective / 100.0);
        if (m_deviceVolumes.Set(id, name, effective))
        {
            m_deviceVolumeRetryAt.erase(id);
            it = m_deviceVolumePending.erase(it);
        }
        else
        {
            m_deviceVolumeRetryAt[id] = now;
            ++it;
        }
    }
}

void App::OnSessionOpenResult(const std::wstring& deviceId, bool ok, const std::wstring& message)
{
    auto it = std::find_if(m_sessions.begin(), m_sessions.end(),
                           [&](const Session& s) { return s.id == deviceId; });
    if (it == m_sessions.end()) return;

    // The connection may have closed while OpenAsync was still completing.
    // StateChanged ignores that case while Connecting, so confirm it here.
    bool connected = ok;
    std::wstring failure = message;
    if (connected && (!it->audio || !it->audio->IsOpen()))
    {
        connected = false;
        failure = L"The phone closed the connection.";
    }

    if (connected)
    {
        it->state = m_paused ? ConnState::Paused : ConnState::Connected;
        PersistLastDevice(it->id);
        ApplyProfileToDevice(it->id); // apply active profile's saved volume if present
        m_deviceVolumePending.insert(it->id);
        ApplyPendingDeviceVolumes();

        const int count = ConnectedCount();
        if (count > 1)
            SetStatus(StatusKind::Connected, L"Connected to " + it->name + L" (" + std::to_wstring(count) + L" devices).");
        else
            SetStatus(StatusKind::Connected, L"Connected to " + it->name + L".");
        ToastConnection(true, it->name);
    }
    else
    {
        const std::wstring name = it->name;
        if (it->audio) it->audio->Close();
        m_sessions.erase(it);
        m_deviceVolumes.Forget(deviceId);
        m_deviceVolumePending.erase(deviceId);
        m_deviceVolumeRetryAt.erase(deviceId);
        SetStatus(StatusKind::Error, failure.empty() ? (L"Could not connect to " + name + L".") : failure);
    }

    if (m_startupNotifyAfterConnect)
        m_startupNotifyAfterConnect = false;

    UpdateHint();
    ApplyDevices();
    UpdateTray();
    MaybeNotifyStartup();
}

void App::OnSessionStateChanged(const std::wstring& deviceId, bool open)
{
    if (open) return;

    auto it = std::find_if(m_sessions.begin(), m_sessions.end(),
                           [&](const Session& s) { return s.id == deviceId; });
    if (it == m_sessions.end() || it->state == ConnState::Connecting) return;

    const std::wstring name = it->name;
    if (it->audio) it->audio->Close();
    m_sessions.erase(it);
    m_deviceVolumes.Forget(deviceId);
    m_deviceVolumePending.erase(deviceId);
    m_deviceVolumeRetryAt.erase(deviceId);

    if (m_paused && ConnectedCount() == 0)
    {
        m_paused = false;
        m_volume.SetMuted(false);
        KillTimer(m_window.Hwnd(), kTimerResumePulse);
    }

    SetStatus(StatusKind::Idle, name + L" disconnected.");
    ToastConnection(false, name);
    UpdateHint();
    ApplyDevices();
    UpdateTray();
}

void App::LoadRecentDevices()
{
    m_deviceLastUsedTick.clear();

    const std::vector<std::wstring> ids = SplitRecentDevices(ReadRegString(kRecentDevicesName));
    const ULONGLONG base = std::max<ULONGLONG>(1000, GetTickCount64());
    for (size_t i = 0; i < ids.size() && i < kTrayRecentLimit; ++i)
        m_deviceLastUsedTick[ids[i]] = base - static_cast<ULONGLONG>(i);
}

void App::SaveRecentDevices()
{
    std::vector<std::pair<ULONGLONG, std::wstring>> ordered;
    ordered.reserve(m_deviceLastUsedTick.size());
    for (const auto& entry : m_deviceLastUsedTick)
    {
        if (entry.second == 0 || entry.first.empty()) continue;
        ordered.emplace_back(entry.second, entry.first);
    }

    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return a.second < b.second;
    });

    std::wstring joined;
    for (size_t i = 0; i < ordered.size() && i < kTrayRecentLimit; ++i)
    {
        if (!joined.empty()) joined += kRecentDevicesSeparator;
        joined += ordered[i].second;
    }
    WriteRegString(kRecentDevicesName, joined);
}

void App::MarkDeviceUsed(const std::wstring& deviceId)
{
    if (deviceId.empty()) return;
    m_deviceLastUsedTick[deviceId] = GetTickCount64();
    SaveRecentDevices();
}

void App::PersistLastDevice(const std::wstring& deviceId)
{
    m_autoReconnectId = deviceId;
    WriteRegString(L"LastDevice", deviceId);
}

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        if (HWND existing = FindWindowW(MainWindow::ClassName, nullptr))
        {
            PostMessageW(existing, WM_APP_SHOW, 0, 0);
            SetForegroundWindow(existing);
        }
        CloseHandle(mutex);
        return 0;
    }

    const bool startMinimized = CommandLineHasStartupFlag();

    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
    }
    catch (...)
    {
        MessageBoxW(nullptr, L"Windows Runtime could not start on this PC.",
                    APP_NAME, MB_ICONERROR | MB_OK);
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    if (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr) != Gdiplus::Ok)
    {
        MessageBoxW(nullptr, L"Drawing could not start on this PC.",
                    APP_NAME, MB_ICONERROR | MB_OK);
        winrt::uninit_apartment();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    int exitCode = 0;
    try
    {
        App app;
        exitCode = app.Run(hInstance, nCmdShow, startMinimized);
    }
    catch (const winrt::hresult_error& error)
    {
        MessageBoxW(nullptr, error.message().c_str(), APP_NAME, MB_ICONERROR | MB_OK);
        exitCode = 1;
    }
    catch (...)
    {
        MessageBoxW(nullptr, L"An unexpected error stopped the app.",
                    APP_NAME, MB_ICONERROR | MB_OK);
        exitCode = 1;
    }

    Gdiplus::GdiplusShutdown(gdiplusToken);
    winrt::uninit_apartment();

    if (mutex) CloseHandle(mutex);
    return exitCode;
}
