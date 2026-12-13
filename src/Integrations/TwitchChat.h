#pragma once

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

#include "Core/GameState.h"

class TwitchChatClient
{
public:
    void Start(const std::string& channel);
    void Stop();

private:
    static std::string_view TrimWhitespaceView(std::string_view input);
    static bool EqualsIgnoreCase(std::string_view a, std::string_view b);
    static std::string NormalizeChannel(std::string_view channel);
    static std::string SanitizeInput(std::string_view input);

    bool IsAuthorizedAdmin(std::string_view sender) const;
    void HandleIrcLine(std::string_view line);
    void SetupCallbacks();

    ix::WebSocket m_webSocket;
    std::string m_channel;
    std::vector<std::string> m_adminUsers;
    std::atomic<bool> m_started{ false };
};
