#include "app/App.h"
#include "util/Log.h"
#include "util/Runtime.h"

#include <windows.h>
#include <shellapi.h>

#include <cstdlib>
#include <string>

#include <winrt/base.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
	try
	{
		winrt::init_apartment(winrt::apartment_type::multi_threaded);
	}
	catch (...)
	{
		// An existing apartment is fine; window capture falls back if needed.
	}

	util::LogInit();
	util::Log(L"Assistance starting");

	// Pick the ONNX Runtime build before anything loads it (delay-loaded).
	{
		std::wstring runtimeStatus;
		if (util::PrepareOnnxRuntime(runtimeStatus))
			util::Log(L"%ls", runtimeStatus.c_str());
		else
			util::Log(L"Runtime selection failed: %ls", runtimeStatus.c_str());
	}

	App::Options options;

	int argumentCount = 0;
	LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
	if (arguments != nullptr)
	{
		for (int i = 1; i < argumentCount; ++i)
		{
			const std::wstring argument = arguments[i];

			if (argument == L"--capture" && i + 1 < argumentCount)
				options.captureTitle = arguments[++i];
			else if (argument == L"--profile" && i + 1 < argumentCount)
				options.profilePath = arguments[++i];
			else if (argument == L"--pad" && i + 1 < argumentCount)
				options.padSlot = _wtoi(arguments[++i]);
			else if (argument == L"--observe")
				options.observeOnly = true;
		}

		LocalFree(arguments);
	}

	App app;
	if (!app.Initialize(instance, options))
	{
		util::Log(L"Initialisation failed");
		return 1;
	}

	return app.Run();
}
