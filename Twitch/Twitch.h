#pragma once

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include <string>
#include <string_view>
#include <vector>
#include <iostream>
#include <algorithm>
#include <atomic>
#include <cctype>

#include <json/json.hpp>
#include "GameState.h"
#include "Config/NeuroConfig.h"

class TwitchChatClient
{
private:
    ix::WebSocket m_webSocket;
    std::string m_channel;
    std::vector<std::string> m_adminUsers;
    std::atomic<bool> m_started{ false };

    static std::string_view TrimWhitespaceView(std::string_view input)
    {
        const size_t first = input.find_first_not_of(" \t\r\n");
        if (first == std::string_view::npos)
            return {};
        const size_t last = input.find_last_not_of(" \t\r\n");
        return input.substr(first, last - first + 1);
    }

    static bool EqualsIgnoreCase(std::string_view a, std::string_view b)
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        }
        return true;
    }

    static std::string NormalizeChannel(std::string_view channel)
    {
        std::string_view trimmed = TrimWhitespaceView(channel);
        while (!trimmed.empty() && trimmed.front() == '#')
        {
            trimmed.remove_prefix(1);
        }
        std::string normalized(trimmed);
        std::transform(normalized.begin(), normalized.end(), normalized.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return normalized;
    }

    static std::string SanitizeInput(std::string_view input)
    {
        std::string safe_str;
        safe_str.reserve((std::min)(input.size(), static_cast<size_t>(64)));

        for (unsigned char c : input)
        {
            if (std::isalnum(c) || c == '_')
            {
                safe_str.push_back(static_cast<char>(c));
                if (safe_str.size() >= 64)
                    break;
            }
        }

        return safe_str;
    }

    bool IsAuthorizedAdmin(std::string_view sender) const
    {
        if (sender.empty() || m_adminUsers.empty())
            return false;

        for (const auto& allowed : m_adminUsers)
        {
            if (EqualsIgnoreCase(allowed, sender))
                return true;
        }
        return false;
    }

    void HandleIrcLine(std::string_view line)
    {
        if (line.empty())
            return;

        // Handle Twitch Keep-Alive PINGs
        if (line.starts_with("PING"))
        {
            const std::string_view pongPayload = (line.size() > 5) ? line.substr(5) : std::string_view(":tmi.twitch.tv");
            std::string pongMsg;
            pongMsg.reserve(7 + pongPayload.size());
            pongMsg.append("PONG ");
            pongMsg.append(pongPayload);
            pongMsg.append("\r\n");
            m_webSocket.sendText(pongMsg);
            return;
        }

        if (m_adminUsers.empty())
            return;

        // Skip optional IRCv3 tags (@key=val;... )
        size_t prefixStart = 0;
        if (line.front() == '@')
        {
            const size_t tagEnd = line.find(' ');
            if (tagEnd == std::string_view::npos)
                return;
            prefixStart = tagEnd + 1;
        }

        if (prefixStart >= line.size() || line[prefixStart] != ':')
            return;

        const size_t prefixSpace = line.find(' ', prefixStart);
        if (prefixSpace == std::string_view::npos)
            return;

        // Format: :username!username@username.tmi.twitch.tv PRIVMSG #channel :text
        const size_t msgStart = line.find(" PRIVMSG #", prefixSpace);
        if (msgStart == std::string_view::npos)
            return;

        const size_t textStart = line.find(" :", msgStart);
        if (textStart == std::string_view::npos)
            return;

        // Fast-path exit: skip normal chat traffic with zero heap allocations or admin lookups
        const std::string_view text = TrimWhitespaceView(line.substr(textStart + 2));
        if (!text.starts_with("!#override_"))
            return;

        std::string_view sender;
        const size_t exclaimPos = line.find('!', prefixStart + 1);
        if (exclaimPos != std::string_view::npos && exclaimPos < prefixSpace)
        {
            sender = line.substr(prefixStart + 1, exclaimPos - (prefixStart + 1));
        }

        if (!IsAuthorizedAdmin(sender))
            return;

        const std::string senderStr(sender);
        if (text.starts_with("!#override_state "))
        {
            const std::string safeState = SanitizeInput(text.substr(17));
            if (!safeState.empty())
            {
                std::cout << "[Twitch] Incoming !#override_state from " << senderStr << std::endl;
                PushOverride("STATE", safeState);
            }
        }
        else if (text.starts_with("!#override_button "))
        {
            const std::string safeButton = SanitizeInput(text.substr(18));
            if (!safeButton.empty())
            {
                std::cout << "[Twitch] Incoming !#override_button from " << senderStr << std::endl;
                PushOverride("BUTTON", safeButton);
            }
        }
        else if (text.starts_with("!#override_action "))
        {
            const std::string_view rawArgs = TrimWhitespaceView(text.substr(18));
            if (rawArgs.empty())
                return;

            const size_t spacePos = rawArgs.find_first_of(" \t");
            const std::string_view actionToken = (spacePos == std::string_view::npos) ? rawArgs : rawArgs.substr(0, spacePos);
            const std::string safeActionName = SanitizeInput(actionToken);
            if (safeActionName.empty())
                return;

            std::string validatedJsonArgs;
            if (spacePos != std::string_view::npos)
            {
                const std::string_view jsonPart = TrimWhitespaceView(rawArgs.substr(spacePos + 1));
                if (!jsonPart.empty())
                {
                    if (jsonPart.size() > 512)
                    {
                        std::cout << "[Twitch] Ignoring !#override_action: JSON payload too long." << std::endl;
                        return;
                    }
                    try
                    {
                        nlohmann::json parsed = nlohmann::json::parse(jsonPart.begin(), jsonPart.end());
                        if (!parsed.is_object())
                        {
                            std::cout << "[Twitch] Ignoring !#override_action: JSON arguments must be an object." << std::endl;
                            return;
                        }
                        validatedJsonArgs = parsed.dump();
                    }
                    catch (const std::exception& e)
                    {
                        std::cout << "[Twitch] Ignoring !#override_action with invalid JSON args: " << e.what() << std::endl;
                        return;
                    }
                }
            }

            std::cout << "[Twitch] Incoming !#override_action from " << senderStr << ": " << safeActionName << std::endl;
            PushOverride("ACTION", safeActionName, validatedJsonArgs);
        }
    }

    void SetupCallbacks()
    {
        // Executed on IXWebSocket's dedicated background thread (separate from MainThread & UE GameThread).
        m_webSocket.setOnMessageCallback([this](const ix::WebSocketMessagePtr& msg)
            {
                if (msg->type == ix::WebSocketMessageType::Open)
                {
                    std::cout << "[Twitch] Connected to IRC WSS (#" << m_channel << ")!" << std::endl;

                    m_webSocket.sendText("PASS SCHMOOPIIE\r\n");
                    m_webSocket.sendText("NICK justinfan12345\r\n");
                    m_webSocket.sendText("JOIN #" + m_channel + "\r\n");
                }
                else if (msg->type == ix::WebSocketMessageType::Close)
                {
                    std::cout << "[Twitch] Connection Closed! Code: " << msg->closeInfo.code
                        << " Reason: " << msg->closeInfo.reason << std::endl;
                }
                else if (msg->type == ix::WebSocketMessageType::Error)
                {
                    std::cout << "[Twitch] Connection Error: " << msg->errorInfo.reason << std::endl;
                }
                else if (msg->type == ix::WebSocketMessageType::Message)
                {
                    const std::string_view payload(msg->str);
                    size_t start = 0;
                    while (start < payload.size())
                    {
                        const size_t end = payload.find('\n', start);
                        std::string_view line = (end == std::string_view::npos)
                            ? payload.substr(start)
                            : payload.substr(start, end - start);
                        start = (end == std::string_view::npos) ? payload.size() : end + 1;

                        if (!line.empty() && line.back() == '\r')
                            line.remove_suffix(1);

                        HandleIrcLine(line);
                    }
                }
            });
    }

public:
    void Start(const std::string& channel)
    {
        if (m_started.load(std::memory_order_acquire))
            return;

        m_channel = NormalizeChannel(channel);
        if (m_channel.empty())
        {
            std::cout << "[Twitch] Channel name is empty; Twitch IRC client not started." << std::endl;
            return;
        }

        // Cache AdminUsers once at startup so incoming chat messages never parse config.txt per message.
        m_adminUsers = GetConfigStringList("AdminUsers", "");

        // Initialize Windows networking systems for IXWebSocket
        ix::initNetSystem();
        m_started.store(true, std::memory_order_release);

        m_webSocket.setUrl("wss://irc-ws.chat.twitch.tv:443");
        m_webSocket.enableAutomaticReconnection();

        SetupCallbacks();
        m_webSocket.start();
    }

    void Stop()
    {
        if (!m_started.exchange(false, std::memory_order_acq_rel))
            return;

        m_webSocket.stop();
        ix::uninitNetSystem();
    }
};