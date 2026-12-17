#pragma once
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// One paired Bluetooth device that Windows can open an audio playback
// connection to (phones and tablets: devices that stream audio to us).
struct PairedPhone
{
    std::wstring id;   // Device Information Id used by AudioPlaybackConnection
    std::wstring name; // Display name, e.g. "Aroosh's iPhone"
};

// Lists the devices that support AudioPlaybackConnection - this is the exact
// selector Windows documents for this feature - and watches for devices being
// paired, unpaired or removed while the app is open.
//
// Threading: construct and read on the UI thread. DeviceWatcher events arrive
// on a thread-pool thread, so they only post a refresh back to the UI. All
// state is owned by a shared block that pending scans keep alive, so closing
// the app mid-scan is safe.
class DeviceManager
{
public:
    using Post = std::function<void(std::function<void()>)>;

    DeviceManager();
    ~DeviceManager();

    void SetPost(Post post);
    void SetOnListChanged(std::function<void()> callback);

    // Starts a scan. Call on the UI thread; the result arrives through the
    // OnListChanged callback.
    winrt::fire_and_forget RefreshAsync();

    void StartWatcher();
    void StopWatcher();

    const std::vector<PairedPhone>& Phones() const;
    bool IsScanning() const;

private:
    struct State;

    static winrt::fire_and_forget Scan(std::shared_ptr<State> state);

    std::shared_ptr<State> m_state;

    winrt::Windows::Devices::Enumeration::DeviceWatcher m_watcher{ nullptr };
    winrt::event_token m_addedToken{};
    winrt::event_token m_removedToken{};
    winrt::event_token m_updatedToken{};
};
