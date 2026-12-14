#include "Core/Logging.h"
#include "Core/Config.h"
#include <chrono>
#include <iomanip>
#include <sstream>
#include <vector>

// Define static members
std::ofstream Logger::logFile;
std::mutex Logger::logMutex;
std::streambuf* Logger::originalCoutBuffer = nullptr;
Logger::DualStreamBuf* Logger::customBuf = nullptr;

// --- DualStreamBuf Implementation ---
Logger::DualStreamBuf::DualStreamBuf(std::streambuf* original, std::ofstream& file)
	: originalBuffer(original), outFile(file), atLineStart(true)
{}

void Logger::DualStreamBuf::writeRawLocked(const char* s, std::streamsize n)
{
	if (n <= 0)
		return;
	if (originalBuffer) originalBuffer->sputn(s, n);
	if (outFile.is_open()) outFile.write(s, n);
}

void Logger::DualStreamBuf::writePrefixIfNeededLocked()
{
	if (!atLineStart)
		return;

	const auto now = std::chrono::system_clock::now();
	const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
	const std::time_t now_c = std::chrono::system_clock::to_time_t(now);
	std::tm timeInfo{};
	localtime_s(&timeInfo, &now_c);

	char prefix[32];
	const int len = std::snprintf(prefix, sizeof(prefix), "[%02d:%02d:%02d.%03lld] ",
		timeInfo.tm_hour,
		timeInfo.tm_min,
		timeInfo.tm_sec,
		static_cast<long long>(ms.count()));
	if (len > 0)
	{
		writeRawLocked(prefix, static_cast<std::streamsize>(len));
	}
	atLineStart = false;
}

int Logger::DualStreamBuf::overflow(int c)
{
	if (c != EOF)
	{
		std::lock_guard<std::mutex> lock(Logger::logMutex);
		const char ch = static_cast<char>(c);
		if (ch != '\n' && ch != '\r')
		{
			writePrefixIfNeededLocked();
		}
		if (originalBuffer) originalBuffer->sputc(ch);
		if (outFile.is_open())
		{
			outFile.put(ch);
			if (ch == '\n') outFile.flush();
		}
		if (ch == '\n')
		{
			atLineStart = true;
		}
	}
	return c;
}

std::streamsize Logger::DualStreamBuf::xsputn(const char* s, std::streamsize n)
{
	if (!s || n <= 0)
		return 0;

	std::lock_guard<std::mutex> lock(Logger::logMutex);
	std::streamsize i = 0;
	while (i < n)
	{
		if (s[i] == '\n' || s[i] == '\r')
		{
			const char ch = s[i];
			writeRawLocked(&ch, 1);
			if (ch == '\n')
			{
				atLineStart = true;
			}
			++i;
			continue;
		}

		writePrefixIfNeededLocked();

		const std::streamsize start = i;
		while (i < n && s[i] != '\n' && s[i] != '\r')
		{
			++i;
		}
		writeRawLocked(s + start, i - start);
	}

	if (outFile.is_open())
	{
		outFile.flush(); // Ensure real-time logging for crash debugging
	}
	return n;
}

int Logger::DualStreamBuf::sync()
{
	std::lock_guard<std::mutex> lock(Logger::logMutex);
	if (originalBuffer) originalBuffer->pubsync();
	if (outFile.is_open()) outFile.flush();
	return 0;
}

// --- Logger Core Implementation ---
void Logger::Init()
{
	if (logFile.is_open())
		return;

	// Generate Timestamp (e.g., 2026-07-21_18-30-23)
	auto now = std::chrono::system_clock::now();
	std::time_t now_c = std::chrono::system_clock::to_time_t(now);
	std::tm timeInfo;
	localtime_s(&timeInfo, &now_c); // Use localtime_s for thread safety on Windows

	std::string logDirStr = GetConfigString("LogDirectory", "logs/");
	if (logDirStr.empty())
		logDirStr = "logs/";

	std::filesystem::path logDirPath = ResolvePathRelativeToConfig(logDirStr);
	if (logDirPath.empty())
		logDirPath = std::filesystem::path("logs");

	std::error_code ec;
	std::filesystem::create_directories(logDirPath, ec);
	if (ec)
	{
		std::cerr << "[Logger] Failed to create log directory '" << logDirPath.string() << "': " << ec.message() << "\n";
	}

	std::stringstream fileName;
	fileName << "Log_" << std::put_time(&timeInfo, "%Y-%m-%d_%H-%M-%S") << ".txt";
	const std::filesystem::path fullLogPath = logDirPath / fileName.str();

	logFile.open(fullLogPath, std::ios::out | std::ios::app);

	// 4. Hijack std::cout
	if (logFile.is_open())
	{
		originalCoutBuffer = std::cout.rdbuf();
		customBuf = new DualStreamBuf(originalCoutBuffer, logFile);
		std::cout.rdbuf(customBuf);

		std::cout << "[Logger] Initialized successfully. File: " << fullLogPath.string() << "\n";
	}
	else
	{
		std::cerr << "[Logger] Failed to open log file: " << fullLogPath.string() << "\n";
	}
}

void Logger::Shutdown()
{
	std::lock_guard<std::mutex> lock(logMutex);

	// Restore original cout buffer so the game doesn't crash on exit
	if (originalCoutBuffer)
	{
		std::cout.rdbuf(originalCoutBuffer);
		originalCoutBuffer = nullptr;
	}

	if (customBuf)
	{
		delete customBuf;
		customBuf = nullptr;
	}

	if (logFile.is_open())
	{
		logFile.flush();
		logFile.close();
	}
}

// custom printf wrapper
void Logger::Printf(const char* format, ...)
{
	// Process the varargs
	va_list args;
	va_start(args, format);

	// Determine required length
	int len = std::vsnprintf(nullptr, 0, format, args);
	va_end(args);

	if (len > 0)
	{
		std::vector<char> buffer(len + 1);
		va_start(args, format);
		std::vsnprintf(&buffer[0], buffer.size(), format, args);
		va_end(args);

		std::cout << &buffer[0];
	}
}