#include "DeviceManager.h"

#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Audio.h>

#include <unordered_set>
#include <utility>

using namespace winrt;
using namespace winrt::Windows::Devices::Enumeration;
using winrt::Windows::Media::Audio::AudioPlaybackConnection;

struct DeviceManager::State
{
    Post post;
    std::function<void()> onChanged;
    std::vector<PairedPhone> phones;
    bool scanning = false;
    bool queued = false;
    bool alive = true;
};

DeviceManager::DeviceManager()
    : m_state(std::make_shared<State>())
{
}

DeviceManager::~DeviceManager()
{
    StopWatcher();
    m_state->alive = false;
}

void DeviceManager::SetPost(Post post)
{
    m_state->post = std::move(post);
}

void DeviceManager::SetOnListChanged(std::function<void()> callback)
{
    m_state->onChanged = std::move(callback);
}

const std::vector<PairedPhone>& DeviceManager::Phones() const
{
    return m_state->phones;
}

bool DeviceManager::IsScanning() const
{
    return m_state->scanning;
}

winrt::fire_and_forget DeviceManager::RefreshAsync()
{
    Scan(m_state);
    co_return;
}

winrt::fire_and_forget DeviceManager::Scan(std::shared_ptr<State> state)
{
    if (!state->alive)
        co_return;

    if (state->scanning)
    {
        state->queued = true;
        co_return;
    }
    state->scanning = true;

    std::vector<PairedPhone> found;
    bool ok = true;
    try
    {
        // AudioPlaybackConnection::GetDeviceSelector() returns only devices
        // that can stream audio to this PC, so no name-based guessing is
        // needed (and headphones or mice never show up here).
        const auto selector = AudioPlaybackConnection::GetDeviceSelector();
        const DeviceInformationCollection devices = co_await DeviceInformation::FindAllAsync(selector);

        std::unordered_set<std::wstring> seen;
        for (const auto& info : devices)
        {
            const std::wstring name(info.Name().c_str());
            if (name.empty())
                continue;

            PairedPhone phone;
            phone.id = info.Id().c_str();
            phone.name = name;

            if (phone.id.empty() || !seen.insert(phone.id).second)
                continue;

            found.push_back(std::move(phone));
        }
    }
    catch (...)
    {
        // Keep the previous list if enumeration fails; the user can refresh.
        ok = false;
    }

    state->scanning = false;

    if (!state->alive)
        co_return;

    if (ok)
        state->phones = std::move(found);
    if (state->onChanged)
        state->onChanged();

    if (state->queued)
    {
        state->queued = false;
        Scan(state);
    }
}

void DeviceManager::StartWatcher()
{
    if (m_watcher)
        return;

    m_watcher = DeviceInformation::CreateWatcher(AudioPlaybackConnection::GetDeviceSelector());

    auto state = m_state;
    m_addedToken = m_watcher.Added([state](DeviceWatcher const&, DeviceInformation const&)
    {
        if (!state->alive || !state->post)
            return;
        state->post([state]()
        {
            if (state->alive)
                Scan(state);
        });
    });
    m_removedToken = m_watcher.Removed([state](DeviceWatcher const&, DeviceInformationUpdate const&)
    {
        if (!state->alive || !state->post)
            return;
        state->post([state]()
        {
            if (state->alive)
                Scan(state);
        });
    });
    m_updatedToken = m_watcher.Updated([state](DeviceWatcher const&, DeviceInformationUpdate const&)
    {
        if (!state->alive || !state->post)
            return;
        state->post([state]()
        {
            if (state->alive)
                Scan(state);
        });
    });

    m_watcher.Start();
}

void DeviceManager::StopWatcher()
{
    if (!m_watcher)
        return;

    try
    {
        m_watcher.Added(m_addedToken);
        m_watcher.Removed(m_removedToken);
        m_watcher.Updated(m_updatedToken);
        m_watcher.Stop();
    }
    catch (...)
    {
    }
    m_watcher = nullptr;
}
