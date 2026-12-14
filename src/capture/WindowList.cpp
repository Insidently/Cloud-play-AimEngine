#include "capture/WindowList.h"

#include <dwmapi.h>

#include <algorithm>

namespace {

std::wstring ProcessName(DWORD pid)
{
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (process == nullptr)
		return L"unknown";

	wchar_t buffer[MAX_PATH * 2]{};
	DWORD size = static_cast<DWORD>(std::size(buffer));
	std::wstring name = L"unknown";

	if (QueryFullProcessImageNameW(process, 0, buffer, &size))
	{
		const wchar_t* slash = wcsrchr(buffer, L'\\');
		name = slash != nullptr ? slash + 1 : buffer;
	}

	CloseHandle(process);
	return name;
}

BOOL CALLBACK EnumProc(HWND window, LPARAM param)
{
	auto* windows = reinterpret_cast<std::vector<capture::WindowTarget>*>(param);

	if (!IsWindowVisible(window))
		return TRUE;

	const int titleLength = GetWindowTextLengthW(window);
	if (titleLength == 0)
		return TRUE;

	const LONG exStyle = GetWindowLongW(window, GWL_EXSTYLE);
	if ((exStyle & WS_EX_TOOLWINDOW) != 0)
		return TRUE;

	DWORD pid = 0;
	GetWindowThreadProcessId(window, &pid);
	if (pid == GetCurrentProcessId())
		return TRUE;

	BOOL cloaked = FALSE;
	if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
		return TRUE;

	RECT client{};
	if (!GetClientRect(window, &client))
		return TRUE;
	if (client.right - client.left < 64 || client.bottom - client.top < 64)
		return TRUE;

	std::wstring title(static_cast<size_t>(titleLength) + 1, L'\0');
	const int copied = GetWindowTextW(window, title.data(), titleLength + 1);
	title.resize(static_cast<size_t>(copied));

	capture::WindowTarget target;
	target.hwnd = window;
	target.title = title;
	target.pid = pid;
	target.process = ProcessName(pid);
	target.width = client.right - client.left;
	target.height = client.bottom - client.top;

	windows->push_back(std::move(target));
	return TRUE;
}

}

std::vector<capture::WindowTarget> capture::EnumerateWindows()
{
	std::vector<WindowTarget> windows;
	windows.reserve(64);
	EnumWindows(&EnumProc, reinterpret_cast<LPARAM>(&windows));

	std::sort(windows.begin(), windows.end(), [](const WindowTarget& a, const WindowTarget& b) {
		return _wcsicmp(a.title.c_str(), b.title.c_str()) < 0;
	});

	return windows;
}

RECT capture::ClientScreenRect(HWND window)
{
	RECT client{};
	GetClientRect(window, &client);

	POINT origin{client.left, client.top};
	ClientToScreen(window, &origin);

	return RECT{origin.x, origin.y, origin.x + (client.right - client.left),
		origin.y + (client.bottom - client.top)};
}
