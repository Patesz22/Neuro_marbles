#pragma once
#include <iostream>
#include <fstream>
#include <mutex>
#include <filesystem>
#include <cstdarg>

class Logger
{
public:
	static void Init();
	static void Shutdown();
	static void Printf(const char* format, ...);

private:
	static std::ofstream logFile;
	static std::mutex logMutex;
	static std::streambuf* originalCoutBuffer;

	// Custom stream buffer that writes to both the console and file
	class DualStreamBuf : public std::streambuf
	{
	public:
		DualStreamBuf(std::streambuf* original, std::ofstream& file);
	protected:
		virtual int overflow(int c) override;
		virtual std::streamsize xsputn(const char* s, std::streamsize n) override;
		virtual int sync() override;
	private:
		void writeRawLocked(const char* s, std::streamsize n);
		void writePrefixIfNeededLocked();

		std::streambuf* originalBuffer;
		std::ofstream& outFile;
		bool atLineStart;
	};

	static DualStreamBuf* customBuf;
};