#include "util/Log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <share.h>
#include <string>

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;

}

void util::LogInit()
{
	wchar_t dir[MAX_PATH]{};
	DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);

	std::wstring base = (len > 0 && len < MAX_PATH) ? std::wstring(dir) : std::wstring(L".");
	base += L"\\Assistance";
	CreateDirectoryW(base.c_str(), nullptr);

	std::wstring path = base + L"\\assistance.log";

	// Allow other processes to read the log while it is open; only writes are
	// exclusive, so a second instance cannot interleave lines.
	g_file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
}

void util::Log(const wchar_t* fmt, ...)
{
	wchar_t buf[2048]{};

	va_list args;
	va_start(args, fmt);
	_vsnwprintf_s(buf, 2048, _TRUNCATE, fmt, args);
	va_end(args);

	SYSTEMTIME st{};
	GetLocalTime(&st);

	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_file)
	{
		fwprintf(g_file, L"[%02d:%02d:%02d.%03d] %ls\n",
			st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
		fflush(g_file);
	}

	OutputDebugStringW(buf);
	OutputDebugStringW(L"\n");
}
