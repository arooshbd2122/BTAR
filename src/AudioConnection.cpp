#include "AudioConnection.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Audio.h>

#include <utility>

using namespace winrt;
using winrt::Windows::Media::Audio::AudioPlaybackConnection;
using winrt::Windows::Media::Audio::AudioPlaybackConnectionOpenResultStatus;
using winrt::Windows::Media::Audio::AudioPlaybackConnectionState;

struct AudioConnection::State
{
    Post post;
    OpenResult onOpenResult;
    StateResult onStateChanged;

    AudioPlaybackConnection connection{ nullptr };
    winrt::event_token token{};

    uint64_t generation = 0;
    bool open = false;
};

AudioConnection::AudioConnection()
    : m_state(std::make_shared<State>())
{
}

AudioConnection::~AudioConnection()
{
    Close();
}

void AudioConnection::SetPost(Post post) { m_state->post = std::move(post); }
void AudioConnection::SetOnOpenResult(OpenResult callback) { m_state->onOpenResult = std::move(callback); }
void AudioConnection::SetOnStateChanged(StateResult callback) { m_state->onStateChanged = std::move(callback); }
bool AudioConnection::IsOpen() const { return m_state->open; }
void AudioConnection::SetGain(double) { /* no-op: AudioPlaybackConnection transport */ }

winrt::fire_and_forget AudioConnection::OpenAsync(std::wstring deviceId)
{
    Close();

    auto state = m_state;
    const uint64_t generation = ++state->generation;
    state->open = false;

    bool ok = false;
    std::wstring message;

    try
    {
        auto connection = AudioPlaybackConnection::TryCreateFromId(winrt::hstring(deviceId));
        if (!connection)
        {
            message = L"This device cannot stream audio to a PC. Re-pair it and try again.";
        }
        else
        {
            state->connection = connection;
            state->token = connection.StateChanged(
                [state, generation](AudioPlaybackConnection const& sender, winrt::Windows::Foundation::IInspectable const&)
                {
                    const bool opened = sender.State() == AudioPlaybackConnectionState::Opened;
                    auto post = state->post;
                    if (!post) return;
                    post([state, generation, opened]()
                    {
                        if (state->generation != generation) return;
                        state->open = opened;
                        if (state->onStateChanged) state->onStateChanged(opened);
                    });
                });

            co_await connection.StartAsync();
            auto result = co_await connection.OpenAsync();
            if (state->generation != generation) co_return;

            switch (result.Status())
            {
            case AudioPlaybackConnectionOpenResultStatus::Success:
                ok = true;
                state->open = true;
                message = L"Audio from the phone now plays on this PC's speakers.";
                break;
            case AudioPlaybackConnectionOpenResultStatus::RequestTimedOut:
                message = L"The phone did not answer. Keep it unlocked and near the PC, then try again.";
                break;
            default:
                message = L"Windows could not open the audio connection. Re-pair the phone and try again.";
                break;
            }
        }
    }
    catch (winrt::hresult_error const& error)
    {
        message = L"Connection failed: " + std::wstring(error.message().c_str());
    }
    catch (...)
    {
        message = L"Connection failed with an unknown error.";
    }

    if (state->generation != generation) co_return;

    if (!ok && state->connection)
    {
        try { state->connection.StateChanged(state->token); } catch (...) {}
        try { state->connection.as<winrt::Windows::Foundation::IClosable>().Close(); } catch (...) {}
        state->connection = nullptr;
        state->open = false;
    }

    if (state->onOpenResult)
    {
        auto callback = state->onOpenResult;
        if (state->post)
        {
            state->post([state, generation, callback, ok, message]()
            {
                if (state->generation != generation) return;
                callback(ok, message);
            });
        }
        else
        {
            callback(ok, message);
        }
    }
}

void AudioConnection::Close()
{
    auto state = m_state;
    ++state->generation;
    state->open = false;

    if (!state->connection) return;
    try { state->connection.StateChanged(state->token); } catch (...) {}
    try { state->connection.as<winrt::Windows::Foundation::IClosable>().Close(); } catch (...) {}
    state->connection = nullptr;
}
