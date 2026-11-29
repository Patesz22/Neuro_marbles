#pragma once

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>

#include <string>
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
    std::atomic<bool> m_started{ false };

    static std::string TrimWhitespace(const std::string& input)
    {
        const size_t first = input.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return "";
        const size_t last = input.find_last_not_of(" \t\r\n");
        return input.substr(first, last - first + 1);
    }

    static bool EqualsIgnoreCase(const std::string& a, const std::string& b)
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

    static std::string NormalizeChannel(const std::string& channel)
    {
        std::string normalized = TrimWhitespace(channel);
        while (!normalized.empty() && normalized.front() == '#')
        {
            normalized.erase(normalized.begin());
        }
        std::transform(normalized.begin(), normalized.end(), normalized.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return normalized;
    }

    static std::string SanitizeInput(const std::string& input)
    {
        std::string safe_str = input;

        // Erase anything that is NOT a letter, number, or underscore
        safe_str.erase(std::remove_if(safe_str.begin(), safe_str.end(), [](unsigned char c)
            {
                return !std::isalnum(c) && c != '_';
            }), safe_str.end());

        // Limit the maximum length to prevent memory exhaustion
        if (safe_str.length() > 64)
        {
            safe_str = safe_str.substr(0, 64);
        }

        return safe_str;
    }

    static bool IsAuthorizedAdmin(const std::string& sender)
    {
        if (sender.empty())
            return false;

        const std::vector<std::string> allowedUsers = GetConfigStringList("AdminUsers", "");
        for (const auto& allowed : allowedUsers)
        {
            if (EqualsIgnoreCase(allowed, sender))
                return true;
        }
        return false;
    }

    void HandleIrcLine(const std::string& line)
    {
        if (line.empty())
            return;

        // Handle Twitch Keep-Alive PINGs
        if (line.rfind("PING", 0) == 0)
        {
            const std::string pongPayload = (line.size() > 5) ? line.substr(5) : ":tmi.twitch.tv";
            m_webSocket.sendText("PONG " + pongPayload + "\r\n");
            return;
        }

        // Skip optional IRCv3 tags (@key=val;... )
        size_t prefixStart = 0;
        if (line[0] == '@')
        {
            const size_t tagEnd = line.find(' ');
            if (tagEnd == std::string::npos)
                return;
            prefixStart = tagEnd + 1;
        }

        if (prefixStart >= line.size() || line[prefixStart] != ':')
            return;

        const size_t prefixSpace = line.find(' ', prefixStart);
        if (prefixSpace == std::string::npos)
            return;

        // Format: :username!username@username.tmi.twitch.tv PRIVMSG #channel :text
        std::string sender;
        const size_t exclaimPos = line.find('!', prefixStart + 1);
        if (exclaimPos != std::string::npos && exclaimPos < prefixSpace)
        {
            sender = line.substr(prefixStart + 1, exclaimPos - (prefixStart + 1));
        }

        const size_t msgStart = line.find("PRIVMSG #", prefixSpace);
        if (msgStart == std::string::npos)
            return;

        const size_t textStart = line.find(" :", msgStart);
        if (textStart == std::string::npos)
            return;

        if (!IsAuthorizedAdmin(sender))
            return;

        const std::string text = TrimWhitespace(line.substr(textStart + 2));
        if (text.rfind("!#override_state ", 0) == 0)
        {
            const std::string safeState = SanitizeInput(text.substr(17));
            if (!safeState.empty())
            {
                std::cout << "[Twitch] Incoming !#override_state from " << sender << std::endl;
                PushOverride("STATE", safeState);
            }
        }
        else if (text.rfind("!#override_button ", 0) == 0)
        {
            const std::string safeButton = SanitizeInput(text.substr(18));
            if (!safeButton.empty())
            {
                std::cout << "[Twitch] Incoming !#override_button from " << sender << std::endl;
                PushOverride("BUTTON", safeButton);
            }
        }
        else if (text.rfind("!#override_action ", 0) == 0)
        {
            const std::string rawArgs = TrimWhitespace(text.substr(18));
            if (rawArgs.empty())
                return;

            const size_t spacePos = rawArgs.find_first_of(" \t");
            const std::string actionToken = (spacePos == std::string::npos) ? rawArgs : rawArgs.substr(0, spacePos);
            const std::string safeActionName = SanitizeInput(actionToken);
            if (safeActionName.empty())
                return;

            std::string validatedJsonArgs;
            if (spacePos != std::string::npos)
            {
                std::string jsonPart = TrimWhitespace(rawArgs.substr(spacePos + 1));
                if (!jsonPart.empty())
                {
                    if (jsonPart.size() > 512)
                    {
                        std::cout << "[Twitch] Ignoring !#override_action: JSON payload too long." << std::endl;
                        return;
                    }
                    try
                    {
                        nlohmann::json parsed = nlohmann::json::parse(jsonPart);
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

            std::cout << "[Twitch] Incoming !#override_action from " << sender << ": " << safeActionName << std::endl;
            PushOverride("ACTION", safeActionName, validatedJsonArgs);
        }
    }

    void SetupCallbacks()
    {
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
                    const std::string& payload = msg->str;
                    size_t start = 0;
                    while (start < payload.size())
                    {
                        const size_t end = payload.find('\n', start);
                        std::string line = (end == std::string::npos)
                            ? payload.substr(start)
                            : payload.substr(start, end - start);
                        start = (end == std::string::npos) ? payload.size() : end + 1;

                        if (!line.empty() && line.back() == '\r')
                            line.pop_back();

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