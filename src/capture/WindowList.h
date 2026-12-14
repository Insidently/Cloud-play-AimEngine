#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace capture {

struct WindowTarget
{
	HWND hwnd = nullptr;
	std::wstring title;
	std::wstring process;
	DWORD pid = 0;
	int width = 0;
	int height = 0;
};

std::vector<WindowTarget> EnumerateWindows();
RECT ClientScreenRect(HWND window);

}
