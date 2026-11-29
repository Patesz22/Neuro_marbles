#include "NeuroConfig.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

std::map<std::string, std::string> GlobalConfig;

namespace
{
    std::filesystem::path g_ConfigBaseDir;

    std::string TrimWhitespace(const std::string& input)
    {
        const size_t first = input.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return "";
        const size_t last = input.find_last_not_of(" \t\r\n");
        return input.substr(first, last - first + 1);
    }

    std::filesystem::path GetModuleDirectory()
    {
        HMODULE hModule = nullptr;
        if (!GetModuleHandleExA(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCSTR>(&LoadConfig),
                &hModule) || !hModule)
        {
            return {};
        }

        std::wstring buffer(MAX_PATH, L'\0');
        while (true)
        {
            const DWORD copied = GetModuleFileNameW(hModule, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (copied == 0)
                return {};
            if (copied < buffer.size())
            {
                buffer.resize(copied);
                return std::filesystem::path(buffer).parent_path();
            }
            if (buffer.size() >= 32768)
                return {};
            buffer.resize(buffer.size() * 2);
        }
    }

    std::filesystem::path FindConfigFile()
    {
        std::vector<std::filesystem::path> candidates;
        const std::filesystem::path dllDir = GetModuleDirectory();
        if (!dllDir.empty())
        {
            candidates.push_back(dllDir / "config.txt");
            if (dllDir.has_parent_path())
            {
                candidates.push_back(dllDir.parent_path() / "config.txt");
            }
        }
        candidates.push_back(std::filesystem::path("config.txt"));

        std::error_code ec;
        for (const auto& candidate : candidates)
        {
            if (std::filesystem::exists(candidate, ec) && std::filesystem::is_regular_file(candidate, ec))
            {
                return candidate;
            }
        }
        return {};
    }
}

void LoadConfig()
{
    GlobalConfig.clear();

    std::error_code ec;
    const std::filesystem::path configPath = FindConfigFile();
    if (configPath.empty())
    {
        const std::filesystem::path dllDir = GetModuleDirectory();
        g_ConfigBaseDir = (!dllDir.empty() && dllDir.has_parent_path())
            ? dllDir.parent_path()
            : std::filesystem::current_path(ec);
        Logger::Printf("[WARNING] Could not open config.txt! Falling back to default settings.\n");
        return;
    }

    const std::filesystem::path absPath = std::filesystem::absolute(configPath, ec);
    g_ConfigBaseDir = (!ec && !absPath.empty()) ? absPath.parent_path() : configPath.parent_path();

    std::ifstream file(configPath);
    if (!file.is_open())
    {
        Logger::Printf("[WARNING] Could not open config.txt at %s! Falling back to default settings.\n", configPath.string().c_str());
        return;
    }

    Logger::Printf("[DEBUG] Loading config from: %s\n", configPath.string().c_str());

    std::string line;
    bool bFirstLine = true;
    while (std::getline(file, line))
    {
        if (bFirstLine)
        {
            bFirstLine = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF)
            {
                line.erase(0, 3);
            }
        }

        // Strip # lines
        const size_t commentPos = line.find('#');
        if (commentPos != std::string::npos)
        {
            line = line.substr(0, commentPos);
        }

        line = TrimWhitespace(line);
        if (line.empty()) continue;

        const size_t delimiterPos = line.find('=');
        if (delimiterPos != std::string::npos)
        {
            const std::string key = TrimWhitespace(line.substr(0, delimiterPos));
            const std::string value = TrimWhitespace(line.substr(delimiterPos + 1));

            if (key.empty()) continue;

            GlobalConfig[key] = value;
            Logger::Printf("[DEBUG] Config Loaded: %s = %s\n", key.c_str(), value.c_str());
        }
    }
    file.close();
}

std::string GetConfigString(const std::string& key, const std::string& defaultVal)
{
    auto it = GlobalConfig.find(key);
    return (it != GlobalConfig.end()) ? it->second : defaultVal;
}

std::vector<std::string> GetConfigStringList(const std::string& key, const std::string& defaultVal)
{
    const std::string raw = GetConfigString(key, defaultVal);
    std::vector<std::string> items;

    size_t start = 0;
    while (start <= raw.size())
    {
        const size_t commaPos = raw.find(',', start);
        const std::string token = (commaPos == std::string::npos)
            ? raw.substr(start)
            : raw.substr(start, commaPos - start);

        std::string trimmed = TrimWhitespace(token);
        if (!trimmed.empty())
        {
            items.push_back(std::move(trimmed));
        }

        if (commaPos == std::string::npos)
            break;
        start = commaPos + 1;
    }

    return items;
}

int GetConfigInt(const std::string& key, int defaultVal)
{
    auto it = GlobalConfig.find(key);
    if (it != GlobalConfig.end())
    {
        try { return std::stoi(it->second); }
        catch (...) {}
    }
    return defaultVal;
}

float GetConfigFloat(const std::string& key, float defaultVal)
{
    auto it = GlobalConfig.find(key);
    if (it != GlobalConfig.end())
    {
        try { return std::stof(it->second); }
        catch (...) {}
    }
    return defaultVal;
}

std::filesystem::path GetConfigBaseDirectory()
{
    return g_ConfigBaseDir;
}

std::filesystem::path ResolvePathRelativeToConfig(const std::string& pathStr)
{
    const std::string trimmed = TrimWhitespace(pathStr);
    if (trimmed.empty())
        return g_ConfigBaseDir;

    std::filesystem::path p(trimmed);
    if (p.is_absolute() || g_ConfigBaseDir.empty())
        return p.lexically_normal();

    return (g_ConfigBaseDir / p).lexically_normal();
}

