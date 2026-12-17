#pragma once
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Audio.h>
#include <functional>
#include <memory>
#include <string>

// Wraps Windows.Media.Audio.AudioPlaybackConnection (reliable A2DP transport).
class AudioConnection
{
public:
    using Post = std::function<void(std::function<void()>)>;
    using OpenResult = std::function<void(bool ok, const std::wstring& message)>;
    using StateResult = std::function<void(bool open)>;

    AudioConnection();
    ~AudioConnection();

    void SetPost(Post post);
    void SetOnOpenResult(OpenResult callback);
    void SetOnStateChanged(StateResult callback);

    winrt::fire_and_forget OpenAsync(std::wstring deviceId);
    void Close();

    // No-op for AudioPlaybackConnection transport (kept for API compatibility).
    void SetGain(double gain);

    bool IsOpen() const;

private:
    struct State;
    std::shared_ptr<State> m_state;
};
