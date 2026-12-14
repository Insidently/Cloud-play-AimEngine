#include "app/App.h"

#include <commdlg.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

#pragma comment(lib, "comdlg32.lib")

#include "util/Log.h"

#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

constexpr wchar_t kWindowClass[] = L"AssistanceMainWindow";
constexpr wchar_t kWindowTitle[] = L"ASSISTANCE";

constexpr float kPad = 18.0f;
constexpr float kHeaderHeight = 54.0f;
constexpr float kFooterHeight = 30.0f;
constexpr float kLeftPanelWidth = 292.0f;
constexpr float kRightPanelWidth = 460.0f;
constexpr float kPickerRowHeight = 46.0f;

std::wstring Fmt(const wchar_t* format, ...)
{
	wchar_t buffer[512]{};
	va_list args;
	va_start(args, format);
	_vsnwprintf_s(buffer, 512, _TRUNCATE, format, args);
	va_end(args);
	return buffer;
}

std::wstring LowerWide(std::wstring value)
{
	std::transform(value.begin(), value.end(), value.begin(),
		[](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
	return value;
}

bool SameRect(const RECT& a, const RECT& b)
{
	return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

bool Contains(const D2D1_RECT_F& rect, const POINT& point)
{
	return point.x >= rect.left && point.x <= rect.right &&
		point.y >= rect.top && point.y <= rect.bottom;
}

D2D1_RECT_F PickerCard(float width, float height, int rowCount)
{
	const int rows = std::clamp(rowCount, 1, 10);
	const float cardWidth = (std::min)(880.0f, width - 120.0f);
	float cardHeight = 84.0f + rows * kPickerRowHeight + 52.0f;
	cardHeight = (std::min)(cardHeight, height - 140.0f);

	const float left = (width - cardWidth) * 0.5f;
	const float top = (height - cardHeight) * 0.5f;
	return D2D1::RectF(left, top, left + cardWidth, top + cardHeight);
}

std::wstring PercentText(uint8_t value)
{
	return Fmt(L"%d%%", (value * 100) / 255);
}

std::wstring ToWide(const std::string& value)
{
	if (value.empty())
		return {};

	const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
		nullptr, 0);
	if (size <= 0)
		return {};

	std::wstring result(static_cast<size_t>(size), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), result.data(), size);
	return result;
}

struct AimKeyChoice
{
	const wchar_t* label;
	uint32_t mask;
};

const AimKeyChoice kAimKeyChoices[] = {
	{ L"Always on", 0 },
	{ L"RS - right stick click", XINPUT_GAMEPAD_RIGHT_THUMB },
	{ L"LS - left stick click", XINPUT_GAMEPAD_LEFT_THUMB },
	{ L"LB", XINPUT_GAMEPAD_LEFT_SHOULDER },
	{ L"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER },
	{ L"RT - hold trigger", input::kMaskRightTrigger },
	{ L"LT - hold trigger", input::kMaskLeftTrigger },
	{ L"A", XINPUT_GAMEPAD_A },
	{ L"B", XINPUT_GAMEPAD_B },
	{ L"X", XINPUT_GAMEPAD_X },
	{ L"Y", XINPUT_GAMEPAD_Y },
	{ L"View", XINPUT_GAMEPAD_BACK },
	{ L"Menu", XINPUT_GAMEPAD_START },
	{ L"D-pad up", XINPUT_GAMEPAD_DPAD_UP },
	{ L"D-pad down", XINPUT_GAMEPAD_DPAD_DOWN },
	{ L"D-pad left", XINPUT_GAMEPAD_DPAD_LEFT },
	{ L"D-pad right", XINPUT_GAMEPAD_DPAD_RIGHT },
};

}

bool App::Initialize(HINSTANCE instance, const Options& options)
{
	instance_ = instance;
	options_ = options;

	WNDCLASSEXW windowClass{};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.style = CS_HREDRAW | CS_VREDRAW;
	windowClass.lpfnWndProc = &App::WndProc;
	windowClass.hInstance = instance;
	windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	windowClass.lpszClassName = kWindowClass;

	if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
	{
		util::Log(L"Window class registration failed (%lu)", GetLastError());
		return false;
	}

	RECT workArea{};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);

	const int availableWidth = workArea.right - workArea.left;
	const int availableHeight = workArea.bottom - workArea.top;

	int width = 1170;
	int height = 690;

	// Resizable window, still opening at 1170x690.
	const DWORD style = WS_OVERLAPPEDWINDOW;

	RECT frame{0, 0, width, height};
	AdjustWindowRectEx(&frame, style, FALSE, 0);

	const int frameWidth = frame.right - frame.left;
	const int frameHeight = frame.bottom - frame.top;
	const int x = workArea.left + (std::max)(0, (availableWidth - frameWidth) / 2);
	const int y = workArea.top + (std::max)(0, (availableHeight - frameHeight) / 2);

	window_ = CreateWindowExW(0, kWindowClass, kWindowTitle, style,
		x, y, frameWidth, frameHeight, nullptr, nullptr, instance, this);
	if (window_ == nullptr)
	{
		util::Log(L"Window creation failed (%lu)", GetLastError());
		return false;
	}

	RECT client{};
	GetClientRect(window_, &client);

	std::wstring error;
	if (!dx_.Init(window_, static_cast<UINT>(client.right), static_cast<UINT>(client.bottom), error))
	{
		util::Log(L"DirectX init failed: %ls", error.c_str());
		MessageBoxW(window_, error.c_str(), L"Assistance", MB_ICONERROR | MB_OK);
		return false;
	}

	if (!painter_.Init(dx_.D2D(), dx_.Text()))
	{
		util::Log(L"Painter init failed");
		MessageBoxW(window_, L"UI resources could not be created.", L"Assistance", MB_ICONERROR | MB_OK);
		return false;
	}

	std::filesystem::path profilePath = options_.profilePath;
	if (profilePath.empty())
	{
		wchar_t exePath[MAX_PATH]{};
		GetModuleFileNameW(nullptr, exePath, MAX_PATH);
		profilePath = std::filesystem::path(exePath).parent_path() / "profiles" / "default.ini";
	}

	profile_ = input::Profile::LoadOrDefault(profilePath);
	transformer_.SetProfile(profile_);
	aim_.SetSettings(profile_.aim);
	util::Log(L"Profile loaded from %ls", profilePath.wstring().c_str());

	// OSH GUI menu. If it cannot start, the hand-drawn panel stays as the
	// fallback so the app is never left without settings.
	{
		ui::MenuCallbacks callbacks;
		callbacks.changed = [this] { settingsDirty_ = true; };
		callbacks.saveConfig = [this] { SaveConfigDialog(); };
		callbacks.loadConfig = [this] { LoadConfigDialog(); };
		callbacks.browseModel = [this] { BrowseForModel(); };
		callbacks.loadModel = [this](int index)
		{
			if (index >= 0 && index < static_cast<int>(models_.size()))
				LoadModel(models_[index].path);
		};
		callbacks.refreshPads = [this]
		{
			ScanModels();
			padListTimer_ = 0.0f;
		};
		callbacks.setMergeSlot = [this](int slot)
		{
			profile_.mergeSlots.clear();
			if (slot >= 0)
				profile_.mergeSlots.push_back(slot);
			settingsDirty_ = true;
			SaveSettingsNow();
		};
		callbacks.togglePreview = [this] { TogglePreview(); };
		callbacks.accentChanged = [this](unsigned argb)
		{
			painter_.SetAccent(argb);
			if (previewPainterReady_)
				previewPainter_.SetAccent(argb);
		};

		menu_.SetProfile(&profile_);
		menu_.SetCallbacks(std::move(callbacks));

		if (menu_.Init(dx_.Device(), dx_.Context(), error))
		{
			menuReady_ = true;
			util::Log(L"OSHGui menu ready");
		}
		else
		{
			util::Log(L"OSHGui menu unavailable: %ls", error.c_str());
		}
	}

	wchar_t exePath[MAX_PATH]{};
	GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	modelDir_ = std::filesystem::path(exePath).parent_path() / L"models";
	std::error_code ec;
	std::filesystem::create_directories(modelDir_, ec);
	ScanModels();

	if (!profile_.modelPath.empty())
	{
		const std::filesystem::path saved(profile_.modelPath);
		if (std::filesystem::is_regular_file(saved, ec))
			LoadModel(saved, true);
		else
			util::Log(L"Saved model missing: %ls", profile_.modelPath.c_str());
	}

	xinput_.SetPreferredSlot(options_.padSlot >= 0 ? options_.padSlot : -1);
	xinput_.SetEnabledSlots(profile_.mergeSlots);

	if (!options_.observeOnly)
	{
		// Snapshot the pads that exist before the virtual one is plugged in, so
		// the virtual pad can never be mistaken for the physical controller.
		bool presentBefore[XUSER_MAX_COUNT]{};
		for (int i = 0; i < XUSER_MAX_COUNT; ++i)
		{
			XINPUT_STATE probe{};
			presentBefore[i] = XInputGetState(static_cast<DWORD>(i), &probe) == ERROR_SUCCESS;
		}

		if (!virtualPad_.Start())
		{
			util::Log(L"Virtual pad unavailable: %ls", virtualPad_.Status().c_str());
			SetToast(L"Virtual pad unavailable: " + virtualPad_.Status(), 6.0f);
		}
		else
		{
			for (int i = 0; i < XUSER_MAX_COUNT; ++i)
			{
				XINPUT_STATE probe{};
				const bool presentNow = XInputGetState(static_cast<DWORD>(i), &probe) == ERROR_SUCCESS;
				if (presentNow && !presentBefore[i])
				{
					xinput_.SetExcludedSlot(i);
					util::Log(L"Virtual pad occupies XInput slot %d", i);
				}
			}

			if (options_.padSlot < 0)
			{
				for (int i = 0; i < XUSER_MAX_COUNT; ++i)
				{
					if (presentBefore[i])
					{
						xinput_.SetPreferredSlot(i);
						break;
					}
				}
			}
		}
	}

	if (profile_.hidePhysicalPads && virtualPad_.Ready() && !options_.observeOnly)
	{
		std::wstring isolationStatus;
		if (padIsolation_.Apply(std::filesystem::path(exePath), isolationStatus))
			util::Log(L"%ls", isolationStatus.c_str());
		else
		{
			util::Log(L"Pad isolation failed: %ls", isolationStatus.c_str());
			SetToast(isolationStatus, 6.0f);
		}
	}

	if (!RegisterHotKey(window_, 1, MOD_NOREPEAT, VK_F8))
		util::Log(L"Could not register the F8 hotkey");
	if (!RegisterHotKey(window_, 2, MOD_NOREPEAT, VK_F10))
		util::Log(L"Could not register the F10 hotkey");

	windows_ = capture::EnumerateWindows();
	ApplyStartupTarget();

	ShowWindow(window_, SW_SHOW);
	UpdateWindow(window_);

	if (target_ == nullptr)
		OpenPicker();

	return true;
}

void App::ApplyStartupTarget()
{
	if (options_.captureTitle.empty())
		return;

	const std::wstring needle = LowerWide(options_.captureTitle);
	for (const auto& window : windows_)
	{
		if (LowerWide(window.title).find(needle) != std::wstring::npos)
		{
			AttachTarget(window);
			return;
		}
	}

	SetToast(L"No window matched \"" + options_.captureTitle + L"\"", 5.0f);
}

int App::Run()
{
	LARGE_INTEGER frequency{};
	LARGE_INTEGER previous{};
	QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&previous);

	MSG message{};
	while (running_)
	{
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			if (message.message == WM_QUIT)
			{
				running_ = false;
				break;
			}

			TranslateMessage(&message);
			DispatchMessageW(&message);
		}

		if (!running_)
			break;

		if (IsIconic(window_))
		{
			Sleep(16);
			continue;
		}

		LARGE_INTEGER now{};
		QueryPerformanceCounter(&now);
		float dt = static_cast<float>(static_cast<double>(now.QuadPart - previous.QuadPart) /
			static_cast<double>(frequency.QuadPart));
		previous = now;

		dt = std::clamp(dt, 0.0f, 0.1f);
		if (dt < 0.0005f)
		{
			Sleep(1);
			continue;
		}

		Tick(dt);
	}

	xinput_.ClearRumble();
	virtualPad_.Stop();
	padIsolation_.Release();

	UnregisterHotKey(window_, 1);
	UnregisterHotKey(window_, 2);

	painter_ = ui::Painter{};
	dx_.Shutdown();

	if (window_ != nullptr && IsWindow(window_))
		DestroyWindow(window_);

	return 0;
}

void App::Tick(float dt)
{
	animDt_ = std::clamp(dt, 0.001f, 0.1f);
	if (toastTimer_ > 0.0f)
	{
		toastTimer_ -= dt;
		if (toastTimer_ <= 0.0f)
			toast_.clear();
	}

	if (padListTimer_ > 0.0f)
		padListTimer_ -= dt;

	userIndexPoll_ -= dt;
	if (userIndexPoll_ <= 0.0f)
	{
		userIndexPoll_ = 2.0f;
		virtualPad_.RefreshUserIndex();

		// Keep the previous exclusion when the driver stops reporting an index,
		// otherwise the virtual pad could be mistaken for the physical one.
		if (virtualPad_.UserIndex() >= 0)
			xinput_.SetExcludedSlot(virtualPad_.UserIndex());
	}

	xinput_.Poll();

	uint8_t rumbleLeft = 0;
	uint8_t rumbleRight = 0;
	if (virtualPad_.ConsumeRumble(rumbleLeft, rumbleRight))
	{
		rumbleLeft_ = rumbleLeft;
		rumbleRight_ = rumbleRight;
		if (virtualPad_.HapticsEnabled())
			xinput_.SetRumble(rumbleLeft, rumbleRight);
	}

	if (!virtualPad_.Ready())
	{
		rumbleLeft_ = 0;
		rumbleRight_ = 0;
	}

	const input::PadState& raw = xinput_.State();
	const bool profileActive = profile_.enabled && !suspended_;

	if (profileActive)
		output_ = transformer_.Apply(raw, dt);
	else
		output_ = raw;

	// Consume the newest inference result.
	std::vector<detect::Box> fresh;
	if (detector_.PollResults(fresh))
	{
		detections_ = std::move(fresh);
		resultAge_ = 0.0f;
		++inferenceFrames_;
	}
	else
	{
		resultAge_ += dt;
		// The worker stopped producing results (model reload, GPU stall): drop
		// the boxes instead of steering at a frame that no longer exists.
		if (resultAge_ > 0.3f)
		{
			detections_.clear();
			smoothedDetections_.clear();
		}
	}

	// Keep a single target: only the best detection whose aim point sits
	// inside the FOV circle is handed to the overlay and the aim controller.
	if (!detections_.empty() && CaptureWidth() > 0 && CaptureHeight() > 0)
	{
		const float centerX = CaptureWidth() * 0.5f;
		const float centerY = CaptureHeight() * 0.5f;
		const float limit = profile_.aim.fovRadius * 1.05f;
		const float retention = profile_.aim.fovRadius * std::clamp(profile_.aim.reverseDeadzone, 1.0f, 1.6f);
		const float nearBand = profile_.aim.fovRadius * 0.45f;

		auto overlap = [](const detect::Box& a, const detect::Box& b)
		{
			const float left = (std::max)(a.x, b.x);
			const float top = (std::max)(a.y, b.y);
			const float right = (std::min)(a.x + a.w, b.x + b.w);
			const float bottom = (std::min)(a.y + a.h, b.y + b.h);
			const float intersection = (std::max)(0.0f, right - left) * (std::max)(0.0f, bottom - top);
			const float unionArea = a.w * a.h + b.w * b.h - intersection;
			return unionArea > 0.0f ? intersection / unionArea : 0.0f;
		};

		const detect::Box* previous = aim_.Target();
		int best = -1;
		int keep = -1;
		float bestScore = 0.0f;
		float bestDistance = 1.0e9f;

		for (int i = 0; i < static_cast<int>(detections_.size()); ++i)
		{
			const detect::Box& box = detections_[i];

			const float aimX = box.x + box.w * profile_.aim.aimPointX;
			const float aimY = box.y + box.h * profile_.aim.aimPointY;
			const float dx = aimX - centerX;
			const float dy = aimY - centerY;
			const float distanceSquared = dx * dx + dy * dy;

			// Confidence may be lower right at the crosshair, where a weak
			// detection is still very likely the intended target.
			const bool nearCrosshair = distanceSquared <= nearBand * nearBand;
			const float requiredConfidence = profile_.aim.minConfidence * (nearCrosshair ? 0.7f : 1.0f);
			if (box.score < requiredConfidence)
				continue;
			// A class id outside the model's label range means "any class":
			// a corrupt value here must never reject every detection.
			if (profile_.aim.targetClass >= 0
				&& profile_.aim.targetClass <= input::AmmBankConfig::MaxClassId
				&& box.classId != profile_.aim.targetClass)
				continue;

			// Strictly inside the FOV circle (or square), or slightly outside
			// while the current lock still overlaps it (edge-crossing hysteresis).
			const bool insideFov = profile_.aim.squareFov
				? (std::fabs(dx) <= limit && std::fabs(dy) <= limit)
				: distanceSquared <= limit * limit;
			const bool retainsLock = previous != nullptr
				&& distanceSquared <= retention * retention
				&& overlap(box, *previous) > 0.25f;
			if (!insideFov && !retainsLock)
				continue;

			// Class priority: earlier classes in the list win ties.
			float rankBonus = 1.0f;
			for (int rank = 0; rank < static_cast<int>(profile_.aim.classPriority.size()); ++rank)
			{
				if (profile_.aim.classPriority[rank] == box.classId)
				{
					rankBonus = (std::max)(0.4f, 1.0f - rank * 0.15f);
					break;
				}
			}
			const float ranking = box.score * rankBonus;

			if (previous != nullptr && overlap(box, *previous) > 0.3f)
				keep = i;

			// Targeting preference: closest to the crosshair, or the highest
			// ranked score.
			const bool better = profile_.aim.selectClosest
				? distanceSquared < bestDistance
				: ranking > bestScore;
			if (better)
			{
				bestScore = ranking;
				bestDistance = distanceSquared;
				best = i;
			}
		}

		const int pick = keep >= 0 ? keep : best;
		pendingTargetValid_ = pick >= 0;
		if (pick >= 0)
			pendingTarget_ = detections_[pick];
	}
	else
	{
		pendingTargetValid_ = false;
	}

	// Blend the new boxes toward the previous ones every frame: inference runs
	// at ~8-13 Hz, but the overlay and the aim target should move at the
	// render rate.
	{
		const float alpha = 1.0f - std::exp(-dt * 28.0f);
		std::vector<detect::Box> blended;
		blended.reserve(detections_.size());

		for (const auto& box : detections_)
		{
			const detect::Box* match = nullptr;
			float bestDistance = 120.0f * 120.0f;

			for (const auto& previous : smoothedDetections_)
			{
				if (previous.classId != box.classId)
					continue;

				const float dx = (previous.x + previous.w * 0.5f) - (box.x + box.w * 0.5f);
				const float dy = (previous.y + previous.h * 0.5f) - (box.y + box.h * 0.5f);
				const float distance = dx * dx + dy * dy;
				if (distance < bestDistance)
				{
					bestDistance = distance;
					match = &previous;
				}
			}

			if (match == nullptr)
			{
				blended.push_back(box);
				continue;
			}

			detect::Box smoothed = box;
			smoothed.x = match->x + (box.x - match->x) * alpha;
			smoothed.y = match->y + (box.y - match->y) * alpha;
			smoothed.w = match->w + (box.w - match->w) * alpha;
			smoothed.h = match->h + (box.h - match->h) * alpha;
			blended.push_back(smoothed);
		}

		smoothedDetections_ = std::move(blended);
	}

	// The menu writes straight into profile_, but the aim controller and the pad
	// transformer each hold their own copy. Push edits through before they are
	// used, otherwise a new setting only takes effect after a restart.
	if (settingsDirty_)
	{
		transformer_.SetProfile(profile_);
		aim_.SetSettings(profile_.aim);
		settingsDirty_ = false;
	}

	std::vector<detect::Box> target;
	if (pendingTargetValid_)
		target.push_back(pendingTarget_);
	aim_.OnDetections(target, CaptureWidth(), CaptureHeight(), dt);

	// Zero-resize detection: only crop when the whole FOV fits inside the
	// detection region, otherwise the outer ring of the circle would be unseen.
	{
		const float inputSize = static_cast<float>((std::min)(detector_.InputWidth(), detector_.InputHeight()));
		const float detectScale = std::clamp(profile_.aim.detectScale, 0.5f, 2.0f);

		// Acquisition uses a tighter zoom so distant targets are magnified;
		// once locked, the configured scale is used so the view is stable.
		const float acquireScale = (std::min)(detectScale, std::clamp(profile_.aim.farZoom, 0.5f, 1.0f));
		const float activeScale = aim_.Target() != nullptr ? detectScale : acquireScale;

		detector_.SetCropToModel(profile_.aim.cropToModel && inputSize > 0.0f);
		detector_.SetDetectionScale(activeScale);
		detector_.SetThresholds(profile_.aim.detectConfidence, profile_.aim.nmsIou);
		detector_.SetNightGain(std::clamp(profile_.aim.nightGain, 0.0f, 1.5f));
	}

	const bool aimLive = profile_.aim.enabled && !suspended_ && virtualPad_.Ready() && detector_.Loaded();
	if (aimLive)
	{
		// Predict from when the frame was actually captured, not from now:
		// capture age plus the inference time that produced the boxes.
		aim_.SetMeasuredLatencySeconds(
			(lastFrameAgeMs_ + static_cast<float>(detector_.LastInferenceMs())) / 1000.0f);
		output_ = aim_.Apply(output_, dt);
	}

	// A controller switched on after startup has to be hidden as well.
	if (profile_.hidePhysicalPads && !options_.observeOnly && virtualPad_.Ready())
	{
		padIsolationTimer_ -= dt;
		if (padIsolationTimer_ <= 0.0f)
		{
			padIsolationTimer_ = 5.0f;
			padIsolation_.Refresh();
		}
	}

	virtualPad_.Update(output_);

	UpdateCapture(dt);
	RunDetection(dt);
	Render();

	++frames_;
	statsClock_ += dt;
	if (statsClock_ >= 0.5)
	{
		renderFps_ = static_cast<float>(frames_ / statsClock_);
		captureFps_ = static_cast<float>(captures_ / statsClock_);
		inferenceFps_ = static_cast<float>(inferenceFrames_ / statsClock_);
		frames_ = 0;
		captures_ = 0;
		inferenceFrames_ = 0;
		statsClock_ = 0.0;

		if (detector_.Loaded())
		{
			static double statusClock = 0.0;
			statusClock += 0.5;
			if (statusClock >= 10.0)
			{
				statusClock = 0.0;

				std::wstring top;
				if (!detections_.empty())
				{
					const auto best = std::max_element(detections_.begin(), detections_.end(),
						[](const detect::Box& a, const detect::Box& b) { return a.score < b.score; });
					top = Fmt(L", top %.2f box[%.0f %.0f %.0f %.0f] at %dx%d",
						best->score, best->x, best->y, best->w, best->h, CaptureWidth(), CaptureHeight());
				}

				util::Log(L"aim: %.1f det/s, %.0f ms/infer, %d boxes, locked=%s%ls, stick [%.0f %.0f] (render %.0f fps, cap %.0f/s, age %.1f ms, fov %.0f, region %dx%d)",
					inferenceFps_, detector_.LastInferenceMs(), static_cast<int>(detections_.size()),
					aim_.Target() != nullptr ? L"yes" : L"no", top.c_str(),
					aim_.AimX(), aim_.AimY(), renderFps_, captureFps_, lastFrameAgeMs_,
					profile_.aim.fovRadius, frameReader_.Width(), frameReader_.Height());
			}
		}
	}
}

void App::RunDetection(float dt)
{
	if (!captureAttached_ || !detector_.Loaded() || !profile_.aim.enabled)
		return;

	// Exactly one frame is kept in flight. While the worker owns a frame the
	// next capture is still arriving, so queueing now would only make the
	// result describe an older screen and add a full inference of latency.
	if (detector_.Busy())
		return;

	detectTimer_ -= dt;
	if (detectTimer_ > 0.0f || !frameSinceRequest_)
		return;

	frameSinceRequest_ = false;
	detectTimer_ = profile_.aim.detectIntervalMs / 1000.0f;

	// Stage only the region the detector will look at, so the GPU->CPU readback
	// is model-sized instead of a full desktop frame.
	const float inputSize = static_cast<float>((std::min)(detector_.InputWidth(), detector_.InputHeight()));
	int regionX = 0;
	int regionY = 0;
	int regionW = CaptureWidth();
	int regionH = CaptureHeight();

	if (profile_.aim.cropToModel && inputSize > 0.0f)
	{
		const float detectScale = std::clamp(profile_.aim.detectScale, 0.5f, 2.0f);
		const float acquireScale = (std::min)(detectScale, std::clamp(profile_.aim.farZoom, 0.5f, 1.0f));
		const float activeScale = aim_.Target() != nullptr ? detectScale : acquireScale;

		// The region has to cover the whole FOV, otherwise raising the FOV
		// radius cannot reveal anything: the detector would still only see a
		// model-sized square around the crosshair.
		const float needed = profile_.aim.fovRadius * 2.15f;
		const int size = static_cast<int>(std::lround(
			(std::max)(inputSize * activeScale, needed)));

		regionW = (std::min)(regionW, size);
		regionH = (std::min)(regionH, size);
		regionX = (CaptureWidth() - regionW) / 2;
		regionY = (CaptureHeight() - regionH) / 2;
	}

	detector_.SetSourceOrigin(regionX, regionY, CaptureWidth(), CaptureHeight());

	// The mapped pixels are resampled straight into a pooled model tensor, so
	// nothing between the capture surface and the model copies the frame.
	detect::FrameReader::View view;
	if (!frameReader_.Lock(dx_.Device(), dx_.Context(), CaptureTexture(),
		regionX, regionY, regionW, regionH, view))
		return;

	detector_.RequestFrame(view.pixels, view.width, view.height, view.rowPitch);

	frameReader_.Unlock();
}

void App::UpdateCapture(float dt)
{
	if (target_ == nullptr)
		return;

	if (!IsWindow(target_))
	{
		ClearTarget();
		SetToast(L"Capture target closed", 4.0f);
		return;
	}

	// Window capture follows the window itself, so only duplication has to be
	// re-attached when the window is moved or resized.
	if (!usingWindowCapture_)
	{
		targetPoll_ -= dt;
		if (targetPoll_ <= 0.0f)
		{
			targetPoll_ = 0.2f;

			const RECT current = capture::ClientScreenRect(target_);
			if (!captureAttached_ || !SameRect(current, targetRect_))
			{
				DetachCapture();
				targetRect_ = current;
				attachRetry_ = 0.0f;
			}
		}
	}

	attachRetry_ -= dt;
	if (!captureAttached_ && attachRetry_ <= 0.0f)
	{
		attachRetry_ = 0.4f;

		std::wstring windowError;
		std::wstring duplicationError;

		if (windowCapture_.Attach(dx_.Device(), dx_.Context(), target_, windowError))
		{
			usingWindowCapture_ = true;
			captureAttached_ = true;
			dx_.ReleaseCaptureBitmap();
			targetRect_ = capture::ClientScreenRect(target_);
			util::Log(L"Capture attached to \"%ls\" (window capture)", targetTitle_.c_str());
		}
		else if (duplicator_.Attach(dx_.Device(), dx_.Context(), target_, duplicationError))
		{
			usingWindowCapture_ = false;
			captureAttached_ = true;
			dx_.ReleaseCaptureBitmap();
			targetRect_ = capture::ClientScreenRect(target_);
			util::Log(L"Capture attached to \"%ls\" (desktop duplication fallback)", targetTitle_.c_str());
		}
		else
		{
			SetToast(duplicationError.empty() ? windowError : duplicationError, 4.0f);
		}
	}

	if (!captureAttached_)
		return;

	bool newFrame = false;
	std::wstring error;

	const bool captured = usingWindowCapture_
		? windowCapture_.Capture(newFrame, error)
		: duplicator_.Capture(newFrame, error);

	if (!captured)
	{
		DetachCapture();
		attachRetry_ = 0.6f;
		frameSinceRequest_ = false;
		if (!error.empty())
			SetToast(error, 3.0f);
		return;
	}

	if (newFrame)
	{
		++captures_;
		frameSinceRequest_ = true;
		lastFrameAgeMs_ = usingWindowCapture_
			? static_cast<float>(windowCapture_.FrameAgeMs())
			: 0.0f;
	}
}

void App::DetachCapture()
{
	windowCapture_.Detach();
	duplicator_.Detach();
	dx_.ReleaseCaptureBitmap();
	captureAttached_ = false;
	usingWindowCapture_ = false;
}

ID3D11Texture2D* App::CaptureTexture() const
{
	return usingWindowCapture_ ? windowCapture_.Texture() : duplicator_.Texture();
}

int App::CaptureWidth() const
{
	return usingWindowCapture_ ? windowCapture_.Width() : duplicator_.Width();
}

int App::CaptureHeight() const
{
	return usingWindowCapture_ ? windowCapture_.Height() : duplicator_.Height();
}

void App::Render()
{
	if (!dx_.BeginFrame())
		return;

	painter_.Bind(dx_.D2D());
	painter_.Clear(ui::Ink::Bg);

	uiScale_ = std::clamp((std::min)(dx_.Width() / 1170.0f, dx_.Height() / 690.0f), 0.75f, 1.6f);
	logicalWidth_ = dx_.Width() / uiScale_;
	logicalHeight_ = dx_.Height() / uiScale_;
	painter_.SetScale(uiScale_);

	const float width = logicalWidth_;
	const float height = logicalHeight_;

	// No header or footer chrome: the window holds the menu and the preview.
	const float contentTop = kPad;
	const float contentBottom = height - kPad;

	// The menu owns the left column; the mirrored window with the FOV circle
	// and detection boxes stays visible beside it.
	const float contentWidth = width - kPad * 2.0f;
	const float menuWidth = std::clamp(contentWidth * 0.60f, 620.0f, 780.0f);

	const D2D1_RECT_F menuRect = D2D1::RectF(kPad, contentTop, kPad + menuWidth, contentBottom);
	const D2D1_RECT_F previewRect = D2D1::RectF(menuRect.right + 12.0f, contentTop,
		width - kPad, contentBottom);

	if (!menuReady_ && !pickerOpen_)
		DrawSettingsPanel(painter_, menuRect);

	if (menuReady_ && !pickerOpen_)
		DrawVideo(painter_, previewRect);

	if (pickerOpen_)
		DrawPicker(painter_);

	if (popupOpen_ && !pickerOpen_)
		DrawPopup(painter_);

	DrawToast(painter_);

	dx_.EndFrame();

	// The OSHGui menu draws with plain Direct3D11 on top of the Direct2D pass,
	// so the render target and viewport have to be re-bound after EndDraw.
	if (menuReady_)
	{
		menu_.SetVisible(!pickerOpen_);
		if (!pickerOpen_)
		{
			ui::MenuStatus status;
			status.captureTitle = captureAttached_ ? targetTitle_ : L"none";
			status.padState = virtualPad_.Ready()
				? (suspended_ ? L"paused" : L"passthrough")
				: L"observe only";
			status.modelName = detector_.Loaded() ? detector_.ModelName() : L"none";
			status.modelInfo = detector_.Loaded()
				? Fmt(L"%d x %d px, %d classes, %.0f ms",
					detector_.InputWidth(), detector_.InputHeight(),
					detector_.NumClasses(), detector_.LastInferenceMs())
				: L"no model loaded";
			status.aimState = aim_.Target() != nullptr
				? Fmt(L"locked, %.0f px", aim_.TargetDistancePx())
				: (aim_.HasTarget() ? L"reacquiring" : L"idle");
			status.hidHideState = padIsolation_.Available() ? L"ready" : L"not installed";
			status.previewState = previewWindow_.Visible() ? L"window" : L"inline";

			for (const auto& entry : models_)
				status.modelNames.push_back(entry.path.filename().wstring());

			status.currentModel = -1;
			for (int i = 0; i < static_cast<int>(models_.size()); ++i)
			{
				if (models_[i].path == profile_.modelPath)
					status.currentModel = i;
			}

			status.mergeIndex = profile_.mergeSlots.empty() ? 0 : profile_.mergeSlots.front() + 1;
			status.modelClasses = detector_.NumClasses();
			for (int c = 0; c < status.modelClasses; ++c)
				status.classNames.push_back(ClassLabel(c));

			status.leftX = output_.leftX / 32767.0f;
			status.leftY = output_.leftY / 32767.0f;
			status.rightX = output_.rightX / 32767.0f;
			status.rightY = output_.rightY / 32767.0f;
			status.leftTrigger = output_.leftTrigger / 255.0f;
			status.rightTrigger = output_.rightTrigger / 255.0f;

			menu_.SetDisplaySize(static_cast<float>(dx_.Width()), static_cast<float>(dx_.Height()));
			menu_.Layout(menuRect.left * uiScale_, menuRect.top * uiScale_,
				(menuRect.right - menuRect.left) * uiScale_,
				(menuRect.bottom - menuRect.top) * uiScale_);

			menu_.SetStatus(status);

			ID3D11RenderTargetView* rtv = dx_.BackBufferRtv();
			dx_.Context()->OMSetRenderTargets(1, &rtv, nullptr);

			D3D11_VIEWPORT viewport{};
			viewport.Width = static_cast<float>(dx_.Width());
			viewport.Height = static_cast<float>(dx_.Height());
			viewport.MinDepth = 0.0f;
			viewport.MaxDepth = 1.0f;
			dx_.Context()->RSSetViewports(1, &viewport);

			menu_.Render();
		}
	}

	RenderPreview();

	dx_.Present();
}

void App::TogglePreview()
{
	if (previewWindow_.Visible())
	{
		previewWindow_.Hide();
		return;
	}

	std::wstring error;
	if (!previewWindow_.Toggle(instance_, dx_.Device(), dx_.SwapFactory(), dx_.D2DDevice(),
		dx_.Text(), error))
	{
		util::Log(L"Preview window failed: %ls", error.c_str());
		SetToast(L"Preview window could not open", 3.0f);
		return;
	}

	if (!previewPainterReady_)
		previewPainterReady_ = previewPainter_.Init(previewWindow_.D2D(), dx_.Text());

	util::Log(L"Preview window opened");
}

// Mirror + aim overlay in the popped-out window, on its own swap chain.
void App::RenderPreview()
{
	if (!previewWindow_.Visible() || !previewPainterReady_)
		return;

	if (!previewWindow_.BeginFrame())
		return;

	ui::Painter& p = previewPainter_;
	p.Bind(previewWindow_.D2D());
	p.SetScale(1.0f);

	const D2D1_RECT_F rect = D2D1::RectF(0.0f, 0.0f,
		static_cast<float>(previewWindow_.Width()), static_cast<float>(previewWindow_.Height()));
	const float centerY = (rect.top + rect.bottom) * 0.5f;

	std::wstring error;
	ID2D1Bitmap1* bitmap = captureAttached_
		? previewWindow_.CaptureBitmap(CaptureTexture(), error)
		: nullptr;

	if (bitmap == nullptr)
	{
		const std::wstring heading = target_ != nullptr ? L"WAITING FOR FRAMES" : L"NO CAPTURE TARGET";
		const std::wstring hint = target_ != nullptr
			? L"The window is minimised, occluded, or protected"
			: L"Press F10 to choose a window to mirror";

		p.Text(heading, D2D1::RectF(rect.left, centerY - 30.0f, rect.right, centerY - 6.0f),
			ui::Font::Body, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
		p.Text(hint, D2D1::RectF(rect.left, centerY + 2.0f, rect.right, centerY + 26.0f),
			ui::Font::Small, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);

		previewWindow_.EndFrame();
		return;
	}

	const float availableWidth = (std::max)(1.0f, (rect.right - rect.left) - 2.0f);
	const float availableHeight = (std::max)(1.0f, (rect.bottom - rect.top) - 2.0f);
	const float textureWidth = static_cast<float>(CaptureWidth());
	const float textureHeight = static_cast<float>(CaptureHeight());

	if (textureWidth <= 0.0f || textureHeight <= 0.0f)
	{
		previewWindow_.EndFrame();
		return;
	}

	const float scale = (std::min)(availableWidth / textureWidth, availableHeight / textureHeight);
	const float drawWidth = textureWidth * scale;
	const float drawHeight = textureHeight * scale;

	const float centerX = (rect.left + rect.right) * 0.5f;
	const D2D1_RECT_F destination = D2D1::RectF(centerX - drawWidth * 0.5f, centerY - drawHeight * 0.5f,
		centerX + drawWidth * 0.5f, centerY + drawHeight * 0.5f);

	p.Context()->DrawBitmap(bitmap, &destination, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR, nullptr);
	p.StrokeRound(destination, 6.0f, ui::Ink::StrokeStrong, 1.0f);

	DrawAimOverlay(p, centerX, centerY, scale, destination.top);

	previewWindow_.EndFrame();
}

void App::DrawImGuiMenu()
{
	static int menuTab = 0;

	const ImVec2 windowSize(760.0f, 540.0f);
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowSize(windowSize, ImGuiCond_Always);
	ImGui::SetNextWindowPos(
		ImVec2(viewport->WorkPos.x + (viewport->WorkSize.x - windowSize.x) * 0.5f,
			viewport->WorkPos.y + (viewport->WorkSize.y - windowSize.y) * 0.5f),
		ImGuiCond_FirstUseEver);

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::Begin("##assistance_menu", nullptr,
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoResize);
	ImGui::PopStyleVar();

	const ImVec2 pos = ImGui::GetWindowPos();
	const ImVec2 size = ImGui::GetWindowSize();
	ImDrawList* draw = ImGui::GetWindowDrawList();

	// Same geometry as the reference menu: 50 px icon rail, 50 px header.
	draw->AddRectFilled(ImVec2(pos.x - 3.0f, pos.y - 3.0f), ImVec2(pos.x + size.x + 3.0f, pos.y + size.y + 3.0f),
		IM_COL32(57, 71, 159, 20), 4.0f);
	draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(18, 25, 35, 255), 4.0f);
	draw->AddRectFilled(pos, ImVec2(pos.x + 50.0f, pos.y + size.y), IM_COL32(28, 37, 54, 255), 4.0f,
		ImDrawFlags_RoundCornersLeft);
	draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + 50.0f), IM_COL32(28, 37, 54, 255), 4.0f,
		ImDrawFlags_RoundCornersTop);
	draw->AddRectFilled(pos, ImVec2(pos.x + 50.0f, pos.y + 50.0f), IM_COL32(7, 152, 245, 255), 4.0f,
		ImDrawFlags_RoundCornersTopLeft);
	draw->AddRectFilledMultiColor(ImVec2(pos.x + 5.0f, pos.y + 5.0f), ImVec2(pos.x + 48.0f, pos.y + 48.0f),
		IM_COL32(7, 152, 245, 255), IM_COL32(57, 71, 159, 255), IM_COL32(57, 71, 159, 255),
		IM_COL32(57, 71, 159, 255));
	draw->AddLine(ImVec2(pos.x, pos.y + 50.0f), ImVec2(pos.x + size.x, pos.y + 50.0f),
		IM_COL32(5, 25, 35, 120));
	draw->AddLine(ImVec2(pos.x + 50.0f, pos.y), ImVec2(pos.x + 50.0f, pos.y + size.y),
		IM_COL32(5, 25, 35, 120));

	draw->AddText(ImVec2(pos.x + 62.0f, pos.y + 13.0f), IM_COL32(235, 241, 250, 255), "ASSISTANCE");
	draw->AddText(ImVec2(pos.x + 62.0f, pos.y + 30.0f), IM_COL32(120, 136, 168, 255),
		"controller input layer");

	static const char* tabIcons[7] = { "V", "P", "A", "D", "+", "M", "C" };
	static const char* tabNames[7] = { "Live view", "Profile", "Aimbot", "Detection", "Aim tuning",
		"Models", "Pads" };

	for (int i = 0; i < 7; ++i)
	{
		const float top = pos.y + 50.0f + i * 46.0f;
		ImGui::SetCursorScreenPos(ImVec2(pos.x, top));
		ImGui::InvisibleButton(tabNames[i], ImVec2(50.0f, 46.0f));
		const bool hovered = ImGui::IsItemHovered();
		if (ImGui::IsItemClicked())
			menuTab = i;

		const bool active = menuTab == i;
		if (active)
		{
			draw->AddRectFilled(ImVec2(pos.x, top), ImVec2(pos.x + 50.0f, top + 46.0f),
				IM_COL32(18, 25, 35, 255));
			draw->AddRectFilled(ImVec2(pos.x, top + 12.0f), ImVec2(pos.x + 3.0f, top + 34.0f),
				IM_COL32(7, 152, 245, 255), 2.0f);
		}

		const ImVec2 textSize = ImGui::CalcTextSize(tabIcons[i]);
		draw->AddText(ImVec2(pos.x + 25.0f - textSize.x * 0.5f, top + 23.0f - textSize.y * 0.5f),
			active ? IM_COL32(7, 152, 245, 255)
				: (hovered ? IM_COL32(210, 220, 240, 255) : IM_COL32(90, 105, 140, 255)),
			tabIcons[i]);

		if (hovered)
			ImGui::SetTooltip("%s", tabNames[i]);
	}

	ImGui::SetCursorScreenPos(ImVec2(pos.x + 62.0f, pos.y + 60.0f));
	ImGui::BeginChild("content", ImVec2(size.x - 72.0f, size.y - 72.0f), false);

	const bool twoColumns = menuTab >= 1 && menuTab <= 4;
	if (twoColumns)
	{
		ImGui::Columns(2, nullptr, false);
		ImGui::SetColumnWidth(0, 332.0f);
	}

	auto utf8 = [](const std::wstring& text)
	{
		if (text.empty())
			return std::string();
		const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
		if (size <= 1)
			return std::string();
		std::string result(static_cast<size_t>(size - 1), '\0');
		WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size, nullptr, nullptr);
		return result;
	};

	auto dirty = [this] { settingsDirty_ = true; };
	auto slider = [&](const char* label, float& value, float low, float high, const char* format)
	{
		if (ImGui::SliderFloat(label, &value, low, high, format))
			dirty();
	};
	auto check = [&](const char* label, bool& value)
	{
		if (ImGui::Checkbox(label, &value))
			dirty();
	};

	input::AimSettings& aim = profile_.aim;

	if (menuTab == 0)
	{
		const float availW = ImGui::GetContentRegionAvail().x;
		const float previewH = availW * 0.52f;
		const ImVec2 origin = ImGui::GetCursorScreenPos();

		ID3D11Texture2D* texture = captureAttached_ ? CaptureTexture() : nullptr;
		std::wstring error;
		ID3D11ShaderResourceView* srv = texture != nullptr ? dx_.CaptureSrv(texture, error) : nullptr;

		if (srv != nullptr)
		{
			ImGui::Image(reinterpret_cast<ImTextureID>(srv), ImVec2(availW, previewH));

			const float capW = static_cast<float>(CaptureWidth());
			const float capH = static_cast<float>(CaptureHeight());
			if (capW > 0.0f && capH > 0.0f)
			{
				ImDrawList* dl = ImGui::GetWindowDrawList();
				const float scale = (std::min)(availW / capW, previewH / capH);
				const float offX = origin.x + (availW - capW * scale) * 0.5f;
				const float offY = origin.y + (previewH - capH * scale) * 0.5f;

				auto toScreen = [&](float x, float y)
				{
					return ImVec2(offX + x * scale, offY + y * scale);
				};

				const ImVec2 centre = toScreen(capW * 0.5f, capH * 0.5f);
				dl->AddCircle(centre, profile_.aim.fovRadius * scale, IM_COL32(7, 152, 245, 190), 64, 1.2f);
				dl->AddLine(ImVec2(centre.x - 6.0f, centre.y), ImVec2(centre.x + 6.0f, centre.y),
					IM_COL32(7, 152, 245, 220));
				dl->AddLine(ImVec2(centre.x, centre.y - 6.0f), ImVec2(centre.x, centre.y + 6.0f),
					IM_COL32(7, 152, 245, 220));

				for (const auto& box : smoothedDetections_)
				{
					dl->AddRect(toScreen(box.x, box.y), toScreen(box.x + box.w, box.y + box.h),
						IM_COL32(120, 136, 168, 210));
				}

				if (const detect::Box* locked = aim_.Target())
				{
					const ImVec2 a = toScreen(locked->x, locked->y);
					const ImVec2 b = toScreen(locked->x + locked->w, locked->y + locked->h);
					dl->AddRect(a, b, IM_COL32(7, 152, 245, 255), 0.0f, 0, 1.6f);
					const ImVec2 aim = toScreen(locked->x + locked->w * profile_.aim.aimPointX,
						locked->y + locked->h * profile_.aim.aimPointY);
					dl->AddLine(centre, aim, IM_COL32(7, 152, 245, 255), 1.0f);
					dl->AddCircleFilled(aim, 2.5f, IM_COL32(255, 90, 90, 255));
				}
			}
		}
		else
		{
			ImGui::Dummy(ImVec2(availW, previewH));
			ImGui::GetWindowDrawList()->AddRectFilled(origin,
				ImVec2(origin.x + availW, origin.y + previewH), IM_COL32(16, 22, 31, 255), 4.0f);
			ImGui::GetWindowDrawList()->AddText(ImVec2(origin.x + 10.0f, origin.y + 10.0f),
				IM_COL32(120, 136, 168, 255), "no capture - press F10");
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		auto stick = [&](const char* label, int16_t x, int16_t y)
		{
			const float radius = 54.0f;
			const ImVec2 p = ImGui::GetCursorScreenPos();
			ImGui::InvisibleButton(label, ImVec2(radius * 2.0f + 8.0f, radius * 2.0f + 26.0f));

			ImDrawList* dl = ImGui::GetWindowDrawList();
			const ImVec2 c(p.x + radius + 4.0f, p.y + radius + 4.0f);
			dl->AddCircleFilled(c, radius, IM_COL32(16, 22, 31, 255), 48);
			dl->AddCircle(c, radius, IM_COL32(57, 71, 159, 140), 48, 1.0f);
			dl->AddLine(ImVec2(c.x - radius, c.y), ImVec2(c.x + radius, c.y), IM_COL32(57, 71, 159, 70));
			dl->AddLine(ImVec2(c.x, c.y - radius), ImVec2(c.x, c.y + radius), IM_COL32(57, 71, 159, 70));

			const float nx = static_cast<float>(x) / 32767.0f;
			const float ny = static_cast<float>(y) / 32767.0f;
			const ImVec2 knob(c.x + nx * (radius - 11.0f), c.y - ny * (radius - 11.0f));
			dl->AddCircleFilled(knob, 8.0f, IM_COL32(7, 152, 245, 255), 24);
			dl->AddText(ImVec2(p.x + 4.0f, p.y + radius * 2.0f + 8.0f),
				IM_COL32(120, 136, 168, 255), label);
		};

		stick("LEFT", output_.leftX, output_.leftY);
		ImGui::SameLine(0.0f, 18.0f);
		stick("RIGHT", output_.rightX, output_.rightY);

		ImGui::Spacing();
		ImGui::TextDisabled("%.0f det/s   %.0f ms/infer   %d box(es)   locked %s",
			inferenceFps_, detector_.LastInferenceMs(), static_cast<int>(detections_.size()),
			aim_.Target() != nullptr ? "yes" : "no");

		if (!targetTitle_.empty())
			ImGui::TextDisabled("%s", utf8(targetTitle_).c_str());
	}
	else if (menuTab == 1)
		{
			ImGui::TextDisabled("%s", utf8(profile_.name).c_str());
			ImGui::Spacing();

			check("Profile enabled", profile_.enabled);
			check("Paused (passthrough)", suspended_);
			ImGui::Separator();

			slider("Stick deadzone", profile_.innerDeadzone, 0.0f, 0.9f, "%.2f");
			slider("Outer deadzone", profile_.outerDeadzone, 0.2f, 1.0f, "%.2f");
			slider("Response curve", profile_.curve, 0.1f, 4.0f, "%.2f");
			slider("Sensitivity", profile_.sensitivity, 0.1f, 3.0f, "%.2f");
			slider("Trigger threshold", profile_.triggerThreshold, 0.0f, 0.9f, "%.2f");
			slider("Turbo rate", profile_.turboHz, 1.0f, 30.0f, "%.0f Hz");
			ImGui::Separator();
			if (twoColumns)
				ImGui::NextColumn();

			check("Invert left Y", profile_.invertLeftY);
			check("Invert right Y", profile_.invertRightY);
			check("Stick to D-pad", profile_.stickToDpad);
			ImGui::Separator();

			if (ImGui::Button("SAVE CONFIG", ImVec2(-1.0f, 24.0f)))
				SaveConfigDialog();
			if (ImGui::Button("LOAD CONFIG", ImVec2(-1.0f, 24.0f)))
				LoadConfigDialog();
			if (ImGui::Button("SELECT CAPTURE WINDOW (F10)", ImVec2(-1.0f, 24.0f)))
				OpenPicker();
			if (!targetTitle_.empty())
				ImGui::TextDisabled("%s", utf8(targetTitle_).c_str());

		}

		else if (menuTab == 2)
		{
			check("Aim assist", aim.enabled);
			check("Target closest to centre", aim.selectClosest);
			check("Hold to aim", aim.requireHold);

			{
				const std::string current = utf8(HoldButtonName(aim.holdButton));
				if (ImGui::BeginCombo("Aim while", current.c_str()))
				{
					for (const auto& choice : kAimKeyChoices)
					{
						const std::string label = utf8(choice.label);
						if (ImGui::Selectable(label.c_str(), aim.holdButton == choice.mask))
						{
							aim.holdButton = choice.mask;
							dirty();
						}
					}
					ImGui::EndCombo();
				}
			}

			{
				const std::string current = aim.targetClass < 0
					? "Any class"
					: utf8(ClassLabel(aim.targetClass));
				if (ImGui::BeginCombo("Target class", current.c_str()))
				{
					if (ImGui::Selectable("Any class", aim.targetClass < 0))
					{
						aim.targetClass = -1;
						dirty();
					}
					for (int i = 0; i < static_cast<int>(classLabels_.size()); ++i)
					{
						const std::string label = utf8(classLabels_[i]);
						if (ImGui::Selectable(label.c_str(), aim.targetClass == i))
						{
							aim.targetClass = i;
							dirty();
						}
					}
					ImGui::EndCombo();
				}
			}

			ImGui::Separator();
			if (twoColumns)
				ImGui::NextColumn();
			slider("FOV radius", aim.fovRadius, 20.0f, 800.0f, "%.0f px");
			slider("Smoothing", aim.smoothingMs, 1.0f, 120.0f, "%.0f ms");
			slider("Max stick", aim.maxStick, 0.05f, 1.0f, "%.2f");
			slider("Response curve", aim.curve, 0.2f, 3.0f, "%.2f");
			slider("Sensitivity", aim.sensitivity, 0.1f, 3.0f, "%.2f");
			slider("Deadzone", aim.deadzonePx, 0.0f, 30.0f, "%.0f px");
			slider("Aim point", aim.aimPointY, 0.0f, 1.0f, "%.2f");
			slider("Damping", aim.damping, 0.0f, 1.0f, "%.2f");
			slider("Prediction (s)", aim.leadSeconds, 0.0f, 0.12f, "%.3f");
			slider("Release rate", aim.releaseRate, 1.0f, 6.0f, "%.1fx");
			slider("Lock hold", aim.lockHoldMs, 0.0f, 600.0f, "%.0f ms");
			slider("Lock retention", aim.reverseDeadzone, 1.0f, 1.6f, "%.2fx");
			slider("Takeover", aim.takeover, 1.0f, 2.5f, "%.2fx");

			ImGui::Separator();
			check("Extra sticky target", aim.stickyEnabled);
			if (aim.stickyEnabled)
			{
				slider("Sticky strength", aim.stickyStrength, 0.0f, 100.0f, "%.0f%%");
				if (ImGui::IsItemHovered())
					ImGui::SetTooltip("Grips harder the longer you stay on target.\n50%% = 2x, 100%% = 3x pull.");
				slider("Sticky ramp", aim.stickyRampMs, 0.0f, 2000.0f, "%.0f ms");
				slider("Sticky distance falloff", aim.stickyDistanceFalloff, 0.0f, 100.0f, "%.0f%%");
				const char* const stickyModes[] = { "Always", "Shoot only (RT)" };
				int stickyMode = aim.stickyShootOnly ? 1 : 0;
				if (ImGui::Combo("Sticky mode", &stickyMode, stickyModes, 2))
				{
					aim.stickyShootOnly = stickyMode == 1;
					dirty();
				}
			}

		}

		else if (menuTab == 3)
		{
			check("Centred crop", aim.cropToModel);
			check("Square FOV", aim.squareFov);
			ImGui::Separator();

			slider("Detect scale", aim.detectScale, 0.5f, 2.0f, "%.2f");
			slider("Far acquire zoom", aim.farZoom, 0.5f, 1.0f, "%.2f");
			slider("Night boost", aim.nightGain, 0.0f, 1.5f, "%.2f");
			if (twoColumns)
				ImGui::NextColumn();
			slider("Raw confidence", aim.detectConfidence, 0.01f, 0.5f, "%.3f");
			slider("NMS IoU", aim.nmsIou, 0.1f, 0.9f, "%.2f");
			slider("Lock confidence", aim.minConfidence, 0.05f, 0.95f, "%.2f");
			slider("Detect interval", aim.detectIntervalMs, 16.0f, 120.0f, "%.0f ms");

			ImGui::Separator();
			ImGui::TextDisabled("region %dx%d, model %dx%d",
				frameReader_.Width(), frameReader_.Height(),
				detector_.InputWidth(), detector_.InputHeight());

		}

		else if (menuTab == 4)
		{
			slider("Lock boost", aim.boost, 1.0f, 3.0f, "%.2fx");
			{
				int boostTicks = aim.boostTicks;
				if (ImGui::SliderInt("Boost frames", &boostTicks, 0, 20))
				{
					aim.boostTicks = boostTicks;
					dirty();
				}
			}
			slider("Max horizontal", aim.maxXPercent, 5.0f, 100.0f, "%.0f%%");
			slider("Max vertical", aim.maxYPercent, 5.0f, 100.0f, "%.0f%%");
			slider("Output deadzone", aim.outputDeadzone, 0.0f, 0.1f, "%.3f");
			slider("Extra latency", aim.latencyMs, 0.0f, 100.0f, "%.0f ms");
			if (twoColumns)
				ImGui::NextColumn();
			slider("Focus reacquire", aim.focusReacquireMs, 0.0f, 1000.0f, "%.0f ms");
			slider("Bubble radius", aim.bubbleRadius, 0.0f, 200.0f, "%.0f px");
			slider("Bubble strength", aim.bubbleStrength, 0.0f, 2.0f, "%.2fx");
			ImGui::TextDisabled("%d class rule(s)", static_cast<int>(aim.classAims.size()));
		}

		else if (menuTab == 5)
		{
			ImGui::TextDisabled("%s", utf8(detector_.ModelName()).c_str());
			ImGui::Separator();

			ImGui::BeginChild("models", ImVec2(0.0f, -64.0f), true);
			for (const auto& entry : models_)
			{
				const std::string name = utf8(entry.path.filename().wstring());
				const bool selected = entry.path == profile_.modelPath;
				if (ImGui::Selectable(name.c_str(), selected))
					LoadModel(entry.path);
			}
			ImGui::EndChild();

			if (ImGui::Button("Refresh models", ImVec2(-1.0f, 24.0f)))
				ScanModels();
			if (ImGui::Button("Browse...", ImVec2(-1.0f, 24.0f)))
				BrowseForModel();

		}

		else if (menuTab == 6)
		{
			if (padListTimer_ <= 0.0f)
			{
				padListTimer_ = 2.0f;

				std::vector<input::GamingDevice> devices;
				std::wstring error;
				if (!padIsolation_.ListGamingDevices(devices, error))
					padListError_ = error;
				else
					padListError_.clear();

				padDevices_.clear();
				for (const auto& device : devices)
				{
					PadDeviceRow row;
					row.name = device.friendlyName;
					row.path = device.instancePath;
					row.baseContainerPath = device.baseContainerPath;
					row.hidden = device.hidden;
					row.virtualPad = device.virtualPad;
					padDevices_.push_back(row);
					if (padDevices_.size() >= 12)
						break;
				}
			}

			bool mergeAll = profile_.mergeSlots.empty();
			if (ImGui::Checkbox("Merge every connected pad", &mergeAll))
			{
				profile_.mergeSlots.clear();
				dirty();
			}

			for (int slot = 0; slot < XUSER_MAX_COUNT; ++slot)
			{
				if (slot == virtualPad_.UserIndex())
					continue;

				XINPUT_STATE state{};
				if (XInputGetState(static_cast<DWORD>(slot), &state) != ERROR_SUCCESS)
					continue;

				bool included = profile_.mergeSlots.empty()
					|| std::find(profile_.mergeSlots.begin(), profile_.mergeSlots.end(), slot)
						!= profile_.mergeSlots.end();

				ImGui::PushID(slot);
				if (ImGui::Checkbox("", &included))
				{
					// Materialise the implied set, then toggle this slot.
					std::vector<int> slots = profile_.mergeSlots;
					if (slots.empty())
					{
						for (int s = 0; s < XUSER_MAX_COUNT; ++s)
						{
							if (s == virtualPad_.UserIndex())
								continue;
							XINPUT_STATE probe{};
							if (XInputGetState(static_cast<DWORD>(s), &probe) == ERROR_SUCCESS)
								slots.push_back(s);
						}
					}

					auto it = std::find(slots.begin(), slots.end(), slot);
					if (it != slots.end())
						slots.erase(it);
					else
						slots.push_back(slot);

					profile_.mergeSlots = slots;
					dirty();
				}
				ImGui::SameLine();
				ImGui::Text("Pad %d", slot + 1);
				ImGui::PopID();
			}

			ImGui::Separator();
			check("Hide physical pads (HidHide)", profile_.hidePhysicalPads);

			if (ImGui::Button("Refresh device list", ImVec2(-1.0f, 24.0f)))
				padListTimer_ = 0.0f;

			ImGui::BeginChild("devices", ImVec2(0.0f, 120.0f), true);
			for (int i = 0; i < static_cast<int>(padDevices_.size()); ++i)
			{
				const PadDeviceRow& device = padDevices_[i];
				ImGui::Text("%s", utf8(device.name).c_str());
				ImGui::SameLine();
				ImGui::TextDisabled("%s", device.virtualPad ? "VIRTUAL" : (device.hidden ? "HIDDEN" : "VISIBLE"));

				if (!device.virtualPad)
				{
					ImGui::SameLine();
					if (ImGui::SmallButton(device.hidden ? "show" : "hide"))
					{
						std::wstring error;
						if (!padIsolation_.SetDeviceHidden(device.path, device.baseContainerPath,
							!device.hidden, error))
							SetToast(error, 3.0f);
						padListTimer_ = 0.0f;
					}
				}
			}
			ImGui::EndChild();

		}

	ImGui::EndChild();

	ImGui::End();
}

void App::DrawHeader(ui::Painter& p)
{
	const float width = logicalWidth_;

	p.FillRect(D2D1::RectF(0.0f, 0.0f, width, kHeaderHeight), ui::Ink::Panel);
	p.FillRect(D2D1::RectF(0.0f, 0.0f, width, 2.0f), ui::Ink::Accent);
	p.Line(0.0f, kHeaderHeight, width, kHeaderHeight, ui::Ink::Stroke, 1.0f);

	p.FillRound(D2D1::RectF(kPad, 13.0f, kPad + 28.0f, 41.0f), 8.0f, ui::Ink::AccentSoft);
	p.StrokeRound(D2D1::RectF(kPad, 13.0f, kPad + 28.0f, 41.0f), 8.0f, ui::Ink::Accent, 1.0f);
	p.Text(L"E", D2D1::RectF(kPad, 13.0f, kPad + 28.0f, 41.0f), ui::Font::Heading, ui::Ink::Accent,
		DWRITE_TEXT_ALIGNMENT_CENTER);

	const float titleX = kPad + 40.0f;
	p.TextAt(L"ASSISTANCE", titleX, 27.0f, 260.0f, ui::Font::Title, ui::Ink::Text);

	std::wstring modeText;
	ui::Ink pillFill = ui::Ink::PanelAlt;
	ui::Ink pillText = ui::Ink::Muted;

	if (!virtualPad_.Ready())
	{
		modeText = L"OBSERVE ONLY";
		pillFill = ui::Ink::WarnSoft;
		pillText = ui::Ink::Warn;
	}
	else if (suspended_)
	{
		modeText = L"PAUSED";
	}
	else
	{
		modeText = L"PASSTHROUGH";
		pillFill = ui::Ink::OkSoft;
		pillText = ui::Ink::Ok;
	}

	std::wstring resolution = L"no signal";
	if (captureAttached_)
		resolution = Fmt(L"%d x %d", CaptureWidth(), CaptureHeight());

	const std::wstring stats = Fmt(L"%d fps   %ls   %d cap/s",
		static_cast<int>(renderFps_ + 0.5f), resolution.c_str(),
		static_cast<int>(captureFps_ + 0.5f));

	const float statsWidth = p.Measure(stats, ui::Font::Mono).width;
	const float right = width - kPad;
	p.TextRight(stats, right, 27.0f, statsWidth + 4.0f, ui::Font::Mono, ui::Ink::Muted);

	const float pillWidth = p.Measure(modeText, ui::Font::Small).width + 20.0f;
	p.Pill(right - statsWidth - 16.0f - pillWidth, 16.0f, modeText, pillFill, pillText);
}

void App::DrawVideo(ui::Painter& p, const D2D1_RECT_F& rect)
{
	p.Panel(rect, 12.0f, ui::Ink::Panel, ui::Ink::Stroke);

	ID3D11Texture2D* texture = captureAttached_ ? CaptureTexture() : nullptr;
	ID2D1Bitmap1* bitmap = nullptr;
	if (texture != nullptr)
	{
		std::wstring error;
		bitmap = dx_.CaptureBitmap(texture, error);
	}

	const float centerY = (rect.top + rect.bottom) * 0.5f;

	if (bitmap == nullptr)
	{
		const std::wstring heading = target_ != nullptr ? L"WAITING FOR FRAMES" : L"NO CAPTURE TARGET";
		const std::wstring hint = target_ != nullptr
			? L"The window is minimised, occluded, or protected"
			: L"Press F10 to choose a window to mirror";

		p.Text(heading, D2D1::RectF(rect.left, centerY - 30.0f, rect.right, centerY - 6.0f),
			ui::Font::Body, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
		p.Text(hint, D2D1::RectF(rect.left, centerY + 2.0f, rect.right, centerY + 26.0f),
			ui::Font::Small, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
		return;
	}

	const float availableWidth = (rect.right - rect.left) - 2.0f;
	const float availableHeight = (rect.bottom - rect.top) - 2.0f;
	const float textureWidth = static_cast<float>(CaptureWidth());
	const float textureHeight = static_cast<float>(CaptureHeight());

	if (textureWidth <= 0.0f || textureHeight <= 0.0f)
		return;

	const float scale = (std::min)(availableWidth / textureWidth, availableHeight / textureHeight);
	const float drawWidth = textureWidth * scale;
	const float drawHeight = textureHeight * scale;

	const float centerX = (rect.left + rect.right) * 0.5f;
	const D2D1_RECT_F destination = D2D1::RectF(centerX - drawWidth * 0.5f, centerY - drawHeight * 0.5f,
		centerX + drawWidth * 0.5f, centerY + drawHeight * 0.5f);

	p.Context()->DrawBitmap(bitmap, &destination, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR, nullptr);
	p.StrokeRound(destination, 6.0f, ui::Ink::StrokeStrong, 1.0f);

	if (!targetTitle_.empty())
	{
		const float maxWidth = (std::max)(80.0f, drawWidth - 130.0f);
		const std::wstring label = p.Ellipsize(targetTitle_, ui::Font::Small, maxWidth);
		const float textWidth = p.Measure(label, ui::Font::Small).width;

		const D2D1_RECT_F chip = D2D1::RectF(destination.left + 10.0f, destination.top + 10.0f,
			destination.left + 30.0f + textWidth, destination.top + 34.0f);

		p.FillRound(chip, 6.0f, ui::Ink::Scrim);
		p.Text(label, D2D1::RectF(chip.left + 10.0f, chip.top, chip.right - 10.0f, chip.bottom),
			ui::Font::Small, ui::Ink::White);
	}

	const std::wstring badge = Fmt(L"%d x %d", CaptureWidth(), CaptureHeight());
	const float badgeWidth = p.Measure(badge, ui::Font::Mono).width + 20.0f;
	const D2D1_RECT_F badgeRect = D2D1::RectF(destination.right - 10.0f - badgeWidth,
		destination.top + 10.0f, destination.right - 10.0f, destination.top + 34.0f);

	p.FillRound(badgeRect, 6.0f, ui::Ink::Scrim);
	p.Text(badge, badgeRect, ui::Font::Mono, ui::Ink::White, DWRITE_TEXT_ALIGNMENT_CENTER);

	DrawAimOverlay(p, centerX, centerY, scale, destination.top);
}

// FOV circle, crosshair and detection boxes, mapped from capture pixels onto
// the letterboxed video rectangle.
void App::DrawAimOverlay(ui::Painter& p, float centerX, float centerY, float scale, float destTop)
{
	if (!detector_.Loaded() || !profile_.aim.enabled)
		return;

	const float capW = static_cast<float>(CaptureWidth());
	const float capH = static_cast<float>(CaptureHeight());
	if (capW <= 0.0f || capH <= 0.0f)
		return;

	const float fovRadius = profile_.aim.fovRadius * scale;
	if (profile_.aim.squareFov)
	{
		p.StrokeRect(D2D1::RectF(centerX - fovRadius, centerY - fovRadius,
			centerX + fovRadius, centerY + fovRadius), ui::Ink::Accent, 1.2f);
	}
	else
	{
		p.Ring(centerX, centerY, fovRadius, ui::Ink::Accent, 1.2f);
	}
	// No crosshair in the middle of the FOV: it sits right on top of the target.

	const detect::Box* locked = aim_.Target();
	const int lockedIndex = aim_.TargetIndex();

	auto sameBox = [](const detect::Box& a, const detect::Box& b)
	{
		const float ax = a.x + a.w * 0.5f;
		const float ay = a.y + a.h * 0.5f;
		const float bx = b.x + b.w * 0.5f;
		const float by = b.y + b.h * 0.5f;
		return std::fabs(ax - bx) < (std::max)(a.w, b.w) * 0.5f
			&& std::fabs(ay - by) < (std::max)(a.h, b.h) * 0.5f;
	};

	for (int i = 0; i < static_cast<int>(smoothedDetections_.size()); ++i)
	{
		const detect::Box& box = smoothedDetections_[i];
		const float x0 = centerX + (box.x - capW * 0.5f) * scale;
		const float y0 = centerY + (box.y - capH * 0.5f) * scale;
		const float bw = box.w * scale;
		const float bh = box.h * scale;

		// In a scaled-down preview a few pixels of box is just noise.
		if (bw < 6.0f || bh < 6.0f)
			continue;

		const bool isLocked = locked != nullptr && sameBox(box, *locked);

		if (isLocked)
		{
			const float aimX = centerX + (box.x + box.w * profile_.aim.aimPointX - capW * 0.5f) * scale;
			const float aimY = centerY + (box.y + box.h * profile_.aim.aimPointY - capH * 0.5f) * scale;

			p.Line(centerX, centerY, aimX, aimY, ui::Ink::Accent, 1.0f);
			p.StrokeRect(D2D1::RectF(x0, y0, x0 + bw, y0 + bh), ui::Ink::Accent, 1.6f);
			p.Dot(aimX, aimY, 2.5f, ui::Ink::Danger);
		}
		else
		{
			p.StrokeRect(D2D1::RectF(x0, y0, x0 + bw, y0 + bh), ui::Ink::Muted, 1.0f);
		}

		// Every detection carries its class chip, not just the locked one.
		if (bw >= 22.0f && bh >= 10.0f)
		{
			const std::wstring label = ClassLabel(box.classId) +
				Fmt(L" %d%%", static_cast<int>(box.score * 100.0f + 0.5f));
			const float chipWidth = p.Measure(label, ui::Font::Small).width + 10.0f;

			D2D1_RECT_F chip(x0, y0 - 16.0f, x0 + chipWidth, y0 - 3.0f);
			if (chip.top < destTop)
				chip = D2D1::RectF(x0, y0 + bh + 3.0f, x0 + chipWidth, y0 + bh + 16.0f);

			p.FillRound(chip, 3.0f, ui::Ink::Scrim);
			p.Text(label, chip, ui::Font::Small,
				isLocked ? ui::Ink::White : ui::Ink::Text, DWRITE_TEXT_ALIGNMENT_CENTER);
		}
	}

	// While the lock coasts through a detection gap it is not part of the frame
	// boxes, so draw it from the controller's last known target.
	if (locked != nullptr && lockedIndex < 0)
	{
		const float x0 = centerX + (locked->x - capW * 0.5f) * scale;
		const float y0 = centerY + (locked->y - capH * 0.5f) * scale;
		const float bw = locked->w * scale;
		const float bh = locked->h * scale;

		const float aimX = centerX + (locked->x + locked->w * profile_.aim.aimPointX - capW * 0.5f) * scale;
		const float aimY = centerY + (locked->y + locked->h * profile_.aim.aimPointY - capH * 0.5f) * scale;

		p.Line(centerX, centerY, aimX, aimY, ui::Ink::Accent, 1.0f);
		p.StrokeRect(D2D1::RectF(x0, y0, x0 + bw, y0 + bh), ui::Ink::Accent, 1.6f);
		p.Dot(aimX, aimY, 2.5f, ui::Ink::Danger);
	}
}

void App::DrawControllerPanel(ui::Painter& p, const D2D1_RECT_F& rect)
{
	p.Panel(rect, 12.0f, ui::Ink::Panel, ui::Ink::Stroke);

	const float x = rect.left + 16.0f;
	const float width = (rect.right - rect.left) - 32.0f;
	float y = rect.top + 16.0f;

	p.TextAt(L"CONTROLLER", x, y + 9.0f, width * 0.55f, ui::Font::Heading, ui::Ink::Muted);

	const bool connected = xinput_.State().connected;
	const std::wstring padText = connected ? Fmt(L"PAD %d", xinput_.Slot() + 1) : L"NOT CONNECTED";
	const float padWidth = p.Measure(padText, ui::Font::Small).width + 20.0f;
	p.Pill(x + width - padWidth, y, padText,
		connected ? ui::Ink::OkSoft : ui::Ink::WarnSoft,
		connected ? ui::Ink::Ok : ui::Ink::Warn);

	y += 34.0f;

	const float stickRadius = 44.0f;
	const float centerY = y + stickRadius + 2.0f;
	const float leftCenterX = x + stickRadius + 8.0f;
	const float rightCenterX = x + width - stickRadius - 8.0f;

	auto drawStick = [&](float centerX, int16_t axisX, int16_t axisY, const wchar_t* label)
	{
		p.Ring(centerX, centerY, stickRadius, ui::Ink::Stroke, 1.0f);
		p.Ring(centerX, centerY, stickRadius * profile_.innerDeadzone, ui::Ink::AccentSoft, 1.0f);
		p.Line(centerX - stickRadius + 10.0f, centerY, centerX + stickRadius - 10.0f, centerY, ui::Ink::Track);
		p.Line(centerX, centerY - stickRadius + 10.0f, centerX, centerY + stickRadius - 10.0f, ui::Ink::Track);

		const float nx = axisX / 32767.0f;
		const float ny = axisY / 32767.0f;
		const float travel = stickRadius - 13.0f;

		p.Dot(centerX + nx * travel, centerY - ny * travel, 9.0f, ui::Ink::Accent);

		p.TextAt(label, centerX - stickRadius, centerY - stickRadius - 12.0f, 80.0f,
			ui::Font::Small, ui::Ink::Muted);
		p.Text(Fmt(L"%+.2f  %+.2f", nx, ny),
			D2D1::RectF(centerX - stickRadius, centerY + stickRadius + 4.0f,
				centerX + stickRadius, centerY + stickRadius + 24.0f),
			ui::Font::Mono, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
	};

	drawStick(leftCenterX, output_.leftX, output_.leftY, L"LEFT STICK");
	drawStick(rightCenterX, output_.rightX, output_.rightY, L"RIGHT STICK");

	y = centerY + stickRadius + 30.0f;

	const float barWidth = (width - 14.0f) * 0.5f;
	auto drawTrigger = [&](float barX, const wchar_t* label, uint8_t value)
	{
		p.TextAt(label, barX, y + 7.0f, 60.0f, ui::Font::Small, ui::Ink::Muted);
		p.TextRight(PercentText(value), barX + barWidth, y + 7.0f, 60.0f, ui::Font::Mono, ui::Ink::Muted);
		p.Bar(D2D1::RectF(barX, y + 20.0f, barX + barWidth, y + 26.0f),
			value / 255.0f, ui::Ink::Track, ui::Ink::Accent, 3.0f);
	};

	drawTrigger(x, L"LT", output_.leftTrigger);
	drawTrigger(x + barWidth + 14.0f, L"RT", output_.rightTrigger);

	y += 42.0f;

	struct Chip
	{
		const wchar_t* label;
		uint32_t mask;
	};

	const Chip chips[] = {
		{L"A", XINPUT_GAMEPAD_A},
		{L"B", XINPUT_GAMEPAD_B},
		{L"X", XINPUT_GAMEPAD_X},
		{L"Y", XINPUT_GAMEPAD_Y},
		{L"LB", XINPUT_GAMEPAD_LEFT_SHOULDER},
		{L"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER},
		{L"LT", input::kMaskLeftTrigger},
		{L"RT", input::kMaskRightTrigger},
		{L"VIEW", XINPUT_GAMEPAD_BACK},
		{L"MENU", XINPUT_GAMEPAD_START},
		{L"LS", XINPUT_GAMEPAD_LEFT_THUMB},
		{L"RS", XINPUT_GAMEPAD_RIGHT_THUMB},
		{L"UP", XINPUT_GAMEPAD_DPAD_UP},
		{L"DOWN", XINPUT_GAMEPAD_DPAD_DOWN},
		{L"LEFT", XINPUT_GAMEPAD_DPAD_LEFT},
		{L"RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT},
	};

	const float gap = 8.0f;
	const float chipWidth = (width - gap * 3.0f) / 4.0f;
	const float chipHeight = 30.0f;

	for (int index = 0; index < static_cast<int>(std::size(chips)); ++index)
	{
		const float chipX = x + (index % 4) * (chipWidth + gap);
		const float chipY = y + (index / 4) * (chipHeight + gap);
		const D2D1_RECT_F chipRect = D2D1::RectF(chipX, chipY, chipX + chipWidth, chipY + chipHeight);

		bool active = false;
		if (chips[index].mask == input::kMaskLeftTrigger)
			active = output_.leftTrigger > 40;
		else if (chips[index].mask == input::kMaskRightTrigger)
			active = output_.rightTrigger > 40;
		else
			active = (output_.buttons & chips[index].mask) != 0;

		if (active)
		{
			p.FillRound(chipRect, 7.0f, ui::Ink::Accent);
			p.Text(chips[index].label, chipRect, ui::Font::Small, ui::Ink::White,
				DWRITE_TEXT_ALIGNMENT_CENTER);
		}
		else
		{
			p.FillRound(chipRect, 7.0f, ui::Ink::PanelAlt);
			p.StrokeRound(chipRect, 7.0f, ui::Ink::Stroke, 1.0f);
			p.Text(chips[index].label, chipRect, ui::Font::Small, ui::Ink::Muted,
				DWRITE_TEXT_ALIGNMENT_CENTER);
		}
	}

	y += 4.0f * (chipHeight + gap);

	p.Line(x, y, x + width, y, ui::Ink::Stroke);
	y += 14.0f;
	p.TextAt(L"HAPTICS", x, y, width * 0.5f, ui::Font::Heading, ui::Ink::Muted);
	p.TextRight(virtualPad_.HapticsEnabled() ? L"passthrough" : L"off", x + width, y,
		100.0f, ui::Font::Small, ui::Ink::Muted);

	y += 18.0f;

	auto drawHaptic = [&](float barX, const wchar_t* label, uint8_t value)
	{
		p.TextAt(label, barX, y + 5.0f, 16.0f, ui::Font::Small, ui::Ink::Muted);
		p.Bar(D2D1::RectF(barX + 18.0f, y, barX + barWidth - 6.0f, y + 8.0f),
			value / 255.0f, ui::Ink::Track, ui::Ink::Ok, 4.0f);
	};

	drawHaptic(x, L"L", rumbleLeft_);
	drawHaptic(x + barWidth + 14.0f, L"R", rumbleRight_);

	const int eventCount = static_cast<int>(activity_.size());
	const float contentBottom = rect.bottom - 14.0f;

	if (eventCount > 0 && contentBottom - y >= 60.0f)
	{
		y += 26.0f;
		p.Line(x, y, x + width, y, ui::Ink::Stroke);
		y += 18.0f;
		p.TextAt(L"ACTIVITY", x, y, width, ui::Font::Heading, ui::Ink::Muted);
		y += 20.0f;

		for (const auto& entry : activity_)
		{
			p.Text(p.Ellipsize(entry, ui::Font::Small, width),
				D2D1::RectF(x, y - 8.0f, x + width, y + 8.0f), ui::Font::Small, ui::Ink::Muted);
			y += 17.0f;
		}
	}
}

void App::DrawSettingsPanel(ui::Painter& p, const D2D1_RECT_F& rect)
{
	p.Panel(rect, 12.0f, ui::Ink::Panel, ui::Ink::Stroke);

	const float x = rect.left + 16.0f;
	const float width = (rect.right - rect.left) - 32.0f;
	const float right = x + width;
	const float bottom = rect.bottom - 14.0f;

	sliders_.clear();
	buttonHits_.clear();

	static const wchar_t* tabs[] = { L"INPUT", L"PROFILE", L"AIMBOT",
		L"DETECT", L"AIM TUNE", L"MODEL", L"PADS" };
	static const int tabTargets[] = { 7, 0, 1, 4, 5, 2, 3 };
	static const int tabIds[] = { AppUi::BtnTabInput, AppUi::BtnTabProfile,
		AppUi::BtnTabAimbot, AppUi::BtnTabDetect, AppUi::BtnTabAimPlus,
		AppUi::BtnTabModel, AppUi::BtnTabPads };
	const int tabCount = static_cast<int>(std::size(tabs));

	// Vertical nav, top to bottom, skeet style.
	const float navWidth = 96.0f;
	const float navX = rect.left + 12.0f;
	float navY = rect.top + 12.0f;

	for (int i = 0; i < tabCount; ++i)
	{
		const D2D1_RECT_F tabRect = D2D1::RectF(navX, navY, navX + navWidth, navY + 28.0f);
		const float glow = Anim(AppUi::BtnTabProfile + i, Hovered(tabRect));
		const bool active = settingsTab_ == tabTargets[i];

		if (active)
		{
			p.FillRound(tabRect, 6.0f, ui::Ink::AccentSoft);
			p.FillRound(D2D1::RectF(tabRect.left, tabRect.top + 6.0f,
				tabRect.left + 2.5f, tabRect.bottom - 6.0f), 1.0f, ui::Ink::Accent);
		}
		else
		{
			p.FillRound(tabRect, 6.0f, ui::Ink::PanelAlt, 0.20f + 0.50f * glow);
		}

		p.TextAt(tabs[i], tabRect.left + 14.0f, tabRect.top + 14.0f, navWidth - 20.0f,
			ui::Font::Small, active ? ui::Ink::Accent : (glow > 0.4f ? ui::Ink::Text : ui::Ink::Muted));

		buttonHits_.emplace_back(tabRect, tabIds[i]);
		navY += 32.0f;
	}

	const float contentX = navX + navWidth + 12.0f;
	const float contentWidth = right - contentX;
	const float contentTop = rect.top + 10.0f;
	const float contentBottom = rect.bottom - 10.0f;

	static int lastTab = -1;
	if (lastTab != settingsTab_)
	{
		lastTab = settingsTab_;
		settingsScroll_ = 0.0f;
	}

	float y = contentTop - settingsScroll_;
	const float drawBottom = contentBottom + settingsScroll_ + 4000.0f;

	p.PushClip(D2D1::RectF(contentX, contentTop, right, contentBottom));

	if (settingsTab_ == 7)
		DrawInputTab(p, contentX, contentWidth, right, drawBottom, y);
	else if (settingsTab_ == 0)
		DrawProfileTab(p, contentX, contentWidth, right, drawBottom, y);
	else if (settingsTab_ == 1)
		DrawAimbotTab(p, contentX, contentWidth, right, drawBottom, y);
	else if (settingsTab_ == 2)
		DrawModelTab(p, contentX, contentWidth, right, drawBottom, y);
	else if (settingsTab_ == 3)
		DrawPadsTab(p, contentX, contentWidth, right, drawBottom, y);
	else if (settingsTab_ == 4)
		DrawDetectTab(p, contentX, contentWidth, right, drawBottom, y);
	else
		DrawAimPlusTab(p, contentX, contentWidth, right, drawBottom, y);

	p.PopClip();

	settingsContentHeight_ = (y + settingsScroll_) - contentTop;
	const float visible = contentBottom - contentTop;
	const float maxScroll = (std::max)(0.0f, settingsContentHeight_ - visible);
	settingsScroll_ = std::clamp(settingsScroll_, 0.0f, maxScroll);

	if (maxScroll > 0.5f)
	{
		const float trackX = right - 5.0f;
		p.FillRound(D2D1::RectF(trackX, contentTop, trackX + 4.0f, contentBottom), 2.0f,
			ui::Ink::Track);

		const float thumbHeight = (std::max)(28.0f, visible * visible / settingsContentHeight_);
		const float t = settingsScroll_ / maxScroll;
		const float thumbTop = contentTop + t * (visible - thumbHeight);
		p.FillRound(D2D1::RectF(trackX, thumbTop, trackX + 4.0f, thumbTop + thumbHeight), 2.0f,
			ui::Ink::Accent);
	}
}

void App::DrawProfileTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	p.TextAt(L"PROFILE", x, y + 9.0f, width * 0.5f, ui::Font::Heading, ui::Ink::Muted);

	const std::wstring stateText = profile_.enabled ? L"ACTIVE" : L"BYPASSED";
	const float pillWidth = p.Measure(stateText, ui::Font::Small).width + 20.0f;
	p.Pill(right - pillWidth, y, stateText,
		profile_.enabled ? ui::Ink::AccentSoft : ui::Ink::PanelAlt,
		profile_.enabled ? ui::Ink::Accent : ui::Ink::Muted);

	y += 32.0f;
	p.TextAt(profile_.name.empty() ? L"Default" : profile_.name, x, y, width, ui::Font::Body, ui::Ink::Text);
	y += 30.0f;

	{
		const float gap = 8.0f;
		const float buttonWidth = (width - gap) * 0.5f;
		const D2D1_RECT_F saveRect = D2D1::RectF(x, y, x + buttonWidth, y + 28.0f);
		const D2D1_RECT_F loadRect = D2D1::RectF(x + buttonWidth + gap, y, right, y + 28.0f);

		const float saveGlow = Anim(AppUi::BtnSaveConfig, Hovered(saveRect));
		p.FillRound(saveRect, 6.0f, ui::Ink::Accent, 0.25f + 0.55f * saveGlow);
		p.StrokeRound(saveRect, 6.0f, ui::Ink::Accent, 1.0f);
		p.Text(L"SAVE CONFIG", saveRect, ui::Font::Small, ui::Ink::Text, DWRITE_TEXT_ALIGNMENT_CENTER);
		buttonHits_.emplace_back(saveRect, AppUi::BtnSaveConfig);

		const float loadGlow = Anim(AppUi::BtnLoadConfig, Hovered(loadRect));
		p.FillRound(loadRect, 6.0f, ui::Ink::PanelAlt, 0.55f + 0.45f * loadGlow);
		p.StrokeRound(loadRect, 6.0f, loadGlow > 0.4f ? ui::Ink::Accent : ui::Ink::Stroke, 1.0f);
		p.Text(L"LOAD CONFIG", loadRect, ui::Font::Small, ui::Ink::Text, DWRITE_TEXT_ALIGNMENT_CENTER);
		buttonHits_.emplace_back(loadRect, AppUi::BtnLoadConfig);

		y += 38.0f;
	}

	auto row = [&](const wchar_t* label, const std::wstring& value)
	{
		p.TextAt(label, x, y, width - 92.0f, ui::Font::Small, ui::Ink::Muted);
		p.TextRight(value, right, y, 92.0f, ui::Font::Mono, ui::Ink::Text);
		y += 25.0f;
	};

	row(L"Stick deadzone", Fmt(L"%.2f", profile_.innerDeadzone));
	row(L"Outer deadzone", Fmt(L"%.2f", profile_.outerDeadzone));
	row(L"Response curve", Fmt(L"%.2f", profile_.curve));
	row(L"Sensitivity", Fmt(L"%.2f", profile_.sensitivity));
	row(L"Trigger threshold", Fmt(L"%.2f", profile_.triggerThreshold));
	row(L"Turbo rate", Fmt(L"%.0f Hz", profile_.turboHz));
	row(L"Remaps", Fmt(L"%d", static_cast<int>(profile_.remaps.size())));

	y += 6.0f;
	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 20.0f;

	p.TextAt(L"ASSIST MODES", x, y, width, ui::Font::Heading, ui::Ink::Muted);
	y += 22.0f;

	DrawCheckRow(p, AppUi::BtnInvertLeftY, L"Invert left Y", profile_.invertLeftY, x, right, y);
	DrawCheckRow(p, AppUi::BtnInvertRightY, L"Invert right Y", profile_.invertRightY, x, right, y);
	DrawCheckRow(p, AppUi::BtnStickToDpad, L"Stick to D-pad", profile_.stickToDpad, x, right, y);
	DrawCheckRow(p, AppUi::BtnPauseProfile, L"Paused (raw passthrough)", suspended_, x, right, y);

	y += 6.0f;
	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 20.0f;

	p.TextAt(L"OUTPUT", x, y, width, ui::Font::Heading, ui::Ink::Muted);
	y += 22.0f;

	const bool ready = virtualPad_.Ready();
	p.TextAt(ready ? L"Virtual pad attached" : L"Observe only", x, y, width,
		ui::Font::Body, ready ? ui::Ink::Ok : ui::Ink::Warn);
	y += 24.0f;

	p.Text(p.Ellipsize(virtualPad_.Status(), ui::Font::Small, width),
		D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Muted);
	y += 24.0f;

	const float contentBottom = bottom;

	if (contentBottom - y >= 180.0f)
	{
		p.Text(L"Hide the physical pad with HidHide so only", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 22.0f;

		p.Text(L"the virtual pad reaches the game.", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 26.0f;
	}

	if (contentBottom - y >= 130.0f)
	{
		p.Line(x, y, right, y, ui::Ink::Stroke);
		y += 20.0f;

		p.TextAt(L"SHORTCUTS", x, y, width, ui::Font::Heading, ui::Ink::Muted);
		y += 22.0f;

		auto shortcut = [&](const wchar_t* key, const wchar_t* description)
		{
			p.TextAt(key, x, y, 64.0f, ui::Font::Mono, ui::Ink::Accent);
			p.TextAt(description, x + 64.0f, y, width - 64.0f, ui::Font::Small, ui::Ink::Muted);
			y += 22.0f;
		};

		shortcut(L"F8", L"Pause profile (raw passthrough)");
		shortcut(L"F10", L"Choose capture window");
		shortcut(L"1 2 3", L"Switch settings tab");
		shortcut(L"Esc", L"Close the picker");
	}
}

void App::DrawAimPlusTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	const input::AimSettings& aim = profile_.aim;

	DrawSection(p, x, right, y, L"AIM TUNING");

	DrawSliderRow(p, AppUi::SlBoost, L"Lock boost", 100.0f, 300.0f, aim.boost * 100.0f,
		Fmt(L"%.0f%%", aim.boost * 100.0f), x, right, y);
	DrawSliderRow(p, AppUi::SlBoostTicks, L"Boost frames", 0.0f, 20.0f, static_cast<float>(aim.boostTicks),
		Fmt(L"%d", aim.boostTicks), x, right, y);
	DrawSliderRow(p, AppUi::SlMaxX, L"Max horizontal", 5.0f, 100.0f, aim.maxXPercent,
		Fmt(L"%.0f%%", aim.maxXPercent), x, right, y);
	DrawSliderRow(p, AppUi::SlMaxY, L"Max vertical", 5.0f, 100.0f, aim.maxYPercent,
		Fmt(L"%.0f%%", aim.maxYPercent), x, right, y);
	DrawSliderRow(p, AppUi::SlOutDeadzone, L"Output deadzone", 0.0f, 10.0f, aim.outputDeadzone * 100.0f,
		Fmt(L"%.1f%%", aim.outputDeadzone * 100.0f), x, right, y);
	DrawSliderRow(p, AppUi::SlLatency, L"Extra latency", 0.0f, 100.0f, aim.latencyMs,
		Fmt(L"%.0f ms", aim.latencyMs), x, right, y);
	DrawSliderRow(p, AppUi::SlReacquire, L"Focus reacquire", 0.0f, 1000.0f, aim.focusReacquireMs,
		Fmt(L"%.0f ms", aim.focusReacquireMs), x, right, y);

	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 14.0f;

	DrawSliderRow(p, AppUi::SlBubble, L"Bubble radius", 0.0f, 200.0f, aim.bubbleRadius,
		Fmt(L"%.0f px", aim.bubbleRadius), x, right, y);
	DrawSliderRow(p, AppUi::SlBubbleStrength, L"Bubble strength", 0.0f, 200.0f, aim.bubbleStrength * 100.0f,
		Fmt(L"%.0f%%", aim.bubbleStrength * 100.0f), x, right, y);

	if (y > bottom)
		return;

	p.TextAt(L"Per-class aim points are set with class_aim=", x, y + 10.0f, width,
		ui::Font::Small, ui::Ink::Muted);
	y += 18.0f;
	p.TextAt(Fmt(L"%d class rule(s) loaded", static_cast<int>(aim.classAims.size())), x, y + 10.0f, width,
		ui::Font::Small, ui::Ink::Muted);
}

void App::DrawViewTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	p.TextAt(L"VIEW", x, y + 9.0f, width * 0.5f, ui::Font::Heading, ui::Ink::Muted);
	y += 28.0f;

	const float previewWidth = (std::min)(width, 560.0f);
	const float previewHeight = previewWidth * 0.56f;
	const D2D1_RECT_F preview = D2D1::RectF(x, y, x + previewWidth, y + previewHeight);

	if (captureAttached_)
		DrawVideo(p, preview);
	else
	{
		p.Panel(preview, 8.0f, ui::Ink::PanelAlt, ui::Ink::Stroke);
		p.TextAt(L"no capture - press F10", preview.left + 14.0f, preview.top + previewHeight * 0.5f,
			previewWidth - 28.0f, ui::Font::Small, ui::Ink::Muted);
	}

	y += previewHeight + 14.0f;

	p.TextAt(Fmt(L"%.0f det/s   %.0f ms/infer   %d box(es)", inferenceFps_,
		detector_.LastInferenceMs(), static_cast<int>(detections_.size())),
		x, y, width, ui::Font::Small, ui::Ink::Muted);
	y += 20.0f;

	p.TextAt(aim_.Target() != nullptr ? L"LOCKED" : L"no lock", x, y, width,
		ui::Font::Small, aim_.Target() != nullptr ? ui::Ink::Ok : ui::Ink::Muted);
	y += 20.0f;

	if (!targetTitle_.empty())
	{
		p.TextAt(L"CAPTURE  " + p.Ellipsize(targetTitle_, ui::Font::Small, width - 14.0f),
			x, y, width, ui::Font::Small, ui::Ink::Muted);
		y += 20.0f;
	}
}

void App::DrawInputTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	const D2D1_RECT_F area = D2D1::RectF(x, y - 6.0f, right, bottom);
	DrawControllerPanel(p, area);
}

void App::DrawStatusPanel(ui::Painter&, const D2D1_RECT_F&)
{
}

void App::DrawSliderRow(ui::Painter& p, int id, const wchar_t* label, float minV, float maxV,
	float value, const std::wstring& text, float x, float right, float& y)
{
	Slider slider;
	slider.id = id;
	slider.minV = minV;
	slider.maxV = maxV;

	const D2D1_RECT_F row = D2D1::RectF(x - 6.0f, y - 2.0f, right + 6.0f, y + 34.0f);
	const bool dragging = sliderDrag_ >= 0 && sliderDrag_ < static_cast<int>(sliders_.size())
		&& sliders_[sliderDrag_].id == id;
	const float glow = Anim(id, Hovered(row) || dragging);

	if (glow > 0.01f)
		p.FillRound(row, 6.0f, ui::Ink::PanelAlt, 0.65f * glow);

	p.TextAt(label, x, y + 8.0f, (right - x) - 72.0f, ui::Font::Small,
		glow > 0.35f ? ui::Ink::Text : ui::Ink::Muted);
	p.TextRight(text, right, y + 8.0f, 64.0f, ui::Font::Mono,
		dragging ? ui::Ink::Accent : ui::Ink::Text);

	const float span = (std::max)(0.001f, maxV - minV);
	const float fraction = std::clamp((value - minV) / span, 0.0f, 1.0f);

	const D2D1_RECT_F track = D2D1::RectF(x, y + 22.0f, right, y + 26.0f);
	p.FillRound(track, 2.0f, ui::Ink::Track);
	if (fraction > 0.001f)
		p.FillRound(D2D1::RectF(x, y + 22.0f, x + fraction * (right - x), y + 26.0f),
			2.0f, ui::Ink::Accent);

	const float knobX = x + fraction * (right - x);
	p.Dot(knobX, y + 24.0f, 7.0f, ui::Ink::Bg);
	p.Dot(knobX, y + 24.0f, 4.0f + 1.5f * glow, dragging ? ui::Ink::White : ui::Ink::Accent);

	slider.track = D2D1::RectF(x, y + 10.0f, right, y + 34.0f);
	sliders_.push_back(slider);

	y += 38.0f;
}

void App::DrawCheckRow(ui::Painter& p, int id, const wchar_t* label, bool on,
	float x, float right, float& y)
{
	const D2D1_RECT_F row = D2D1::RectF(x - 6.0f, y, right + 6.0f, y + 30.0f);
	const float glow = Anim(id, Hovered(row));

	if (glow > 0.01f)
		p.FillRound(row, 6.0f, ui::Ink::PanelAlt, 0.55f * glow);

	const D2D1_RECT_F box = D2D1::RectF(x, y + 8.0f, x + 14.0f, y + 22.0f);
	p.FillRound(box, 3.0f, on ? ui::Ink::Accent : ui::Ink::PanelAlt);
	if (!on)
		p.StrokeRound(box, 3.0f, glow > 0.4f ? ui::Ink::StrokeStrong : ui::Ink::Stroke, 1.0f);

	if (on)
	{
		p.Line(x + 3.5f, y + 15.2f, x + 6.2f, y + 18.2f, ui::Ink::White, 1.6f);
		p.Line(x + 6.2f, y + 18.2f, x + 11.0f, y + 11.8f, ui::Ink::White, 1.6f);
	}

	p.TextAt(label, x + 24.0f, y + 15.0f, right - x - 90.0f, ui::Font::Small,
		on ? ui::Ink::Text : ui::Ink::Muted);
	p.TextRight(on ? L"ON" : L"OFF", right, y + 15.0f, 34.0f, ui::Font::Mono,
		on ? ui::Ink::Accent : ui::Ink::Muted);

	buttonHits_.emplace_back(row, id);
	y += 34.0f;
}

void App::DrawSection(ui::Painter& p, float x, float right, float& y, const wchar_t* title)
{
	p.FillRound(D2D1::RectF(x, y + 1.0f, x + 3.0f, y + 13.0f), 1.5f, ui::Ink::Accent);
	p.TextAt(title, x + 10.0f, y + 8.0f, right - x - 12.0f, ui::Font::Heading, ui::Ink::Muted);
	y += 24.0f;
}

bool App::Hovered(const D2D1_RECT_F& rect) const
{
	return mouseX_ >= rect.left && mouseX_ <= rect.right
		&& mouseY_ >= rect.top && mouseY_ <= rect.bottom;
}

float App::Anim(int id, bool active, float rate)
{
	if (id < 0 || id >= static_cast<int>(anim_.size()))
		return active ? 1.0f : 0.0f;

	float& value = anim_[id];
	const float target = active ? 1.0f : 0.0f;
	value += (target - value) * std::clamp(animDt_ * rate, 0.0f, 1.0f);
	return value;
}

void App::DrawAimbotTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	const input::AimSettings& aim = profile_.aim;

	// Preview lives beside the smoothing controls so tuning and result are in
	// the same view.
	{
		const float previewWidth = std::clamp(aim.previewWidth, 200.0f, (std::min)(width, 720.0f));
		const float previewHeight = previewWidth * 0.56f;
		const D2D1_RECT_F preview = D2D1::RectF(x, y, x + previewWidth, y + previewHeight);

		if (captureAttached_)
			DrawVideo(p, preview);
		else
		{
			p.Panel(preview, 8.0f, ui::Ink::PanelAlt, ui::Ink::Stroke);
			p.TextAt(L"no capture - press F10", preview.left + 14.0f,
				preview.top + previewHeight * 0.5f, previewWidth - 28.0f,
				ui::Font::Small, ui::Ink::Muted);
		}

		y += previewHeight + 8.0f;
		DrawSliderRow(p, AppUi::SlPreview, L"Preview size", 200.0f, 720.0f, aim.previewWidth,
			Fmt(L"%.0f px", aim.previewWidth), x, right, y);
	}

	DrawSection(p, x, right, y, L"AIM ASSIST");

	const D2D1_RECT_F modePill = D2D1::RectF(right - 56.0f, y, right, y + 22.0f);
	p.FillRound(modePill, 11.0f, aim.enabled ? ui::Ink::OkSoft : ui::Ink::PanelAlt);
	p.StrokeRound(modePill, 11.0f, aim.enabled ? ui::Ink::Ok : ui::Ink::Stroke, 1.0f);
	p.Text(aim.enabled ? L"ON" : L"OFF", modePill, ui::Font::Small,
		aim.enabled ? ui::Ink::Ok : ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
	buttonHits_.emplace_back(modePill, AppUi::BtnAimEnabled);

	y += 34.0f;

	std::wstring statusText = L"NO MODEL LOADED";
	ui::Ink statusInk = ui::Ink::Muted;
	if (detector_.Loaded())
	{
		if (!captureAttached_)
		{
			statusText = L"AWAITING CAPTURE";
			statusInk = ui::Ink::Warn;
		}
		else if (const detect::Box* locked = aim_.Target())
		{
			statusText = Fmt(L"LOCKED  %ls  %d%%  %dpx",
				ClassLabel(locked->classId).c_str(),
				static_cast<int>(locked->score * 100.0f + 0.5f),
				static_cast<int>(aim_.TargetDistancePx() + 0.5f));
			statusInk = ui::Ink::Ok;
		}
		else if (aim_.HasTarget())
		{
			// Lock kept for identity while the detector catches up; nothing is
			// being aimed at or drawn until the next sighting.
			statusText = L"REACQUIRING";
			statusInk = ui::Ink::Warn;
		}
		else if (!detections_.empty())
		{
			// Something was detected but is not locked: surface the best score
			// so the confidence / FOV sliders can be tuned without logs.
			const detect::Box* best = nullptr;
			for (const auto& box : detections_)
			{
				if (best == nullptr || box.score > best->score)
					best = &box;
			}

			statusText = Fmt(L"BEST %ls %d%% - tune conf/FOV",
				ClassLabel(best->classId).c_str(),
				static_cast<int>(best->score * 100.0f + 0.5f));
			statusInk = ui::Ink::Warn;
		}
		else
		{
			statusText = L"NO DETECTIONS";
			statusInk = ui::Ink::Muted;
		}
	}
	p.TextAt(statusText, x, y + 8.0f, width - 92.0f, ui::Font::Small, statusInk);
	if (detector_.Loaded())
		p.TextRight(Fmt(L"%.0f ms", detector_.LastInferenceMs()), right, y + 8.0f, 80.0f,
			ui::Font::Mono, ui::Ink::Muted);
	y += 26.0f;

	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 16.0f;

	DrawSliderRow(p, AppUi::SlFovRadius, L"FOV radius", 20.0f, 800.0f, aim.fovRadius,
		Fmt(L"%.0f px", aim.fovRadius), x, right, y);

	DrawCheckRow(p, AppUi::BtnSelectClosest, L"Target closest to centre", aim.selectClosest,
		x, right, y);
	DrawSliderRow(p, AppUi::SlSmoothing, L"Smoothing", 1.0f, 100.0f, aim.smoothingMs,
		Fmt(L"%.0f ms", aim.smoothingMs), x, right, y);
	DrawSliderRow(p, AppUi::SlMaxStick, L"Max stick", 5.0f, 100.0f, aim.maxStick * 100.0f,
		Fmt(L"%.0f%%", aim.maxStick * 100.0f), x, right, y);
	DrawSliderRow(p, AppUi::SlCurve, L"Response curve", 0.2f, 3.0f, aim.curve,
		Fmt(L"%.2f", aim.curve), x, right, y);
	DrawSliderRow(p, AppUi::SlSensitivity, L"Sensitivity", 0.1f, 3.0f, aim.sensitivity,
		Fmt(L"%.2f", aim.sensitivity), x, right, y);
	DrawSliderRow(p, AppUi::SlDeadzonePx, L"Settle deadzone", 0.0f, 60.0f, aim.deadzonePx,
		Fmt(L"%.0f px", aim.deadzonePx), x, right, y);
	DrawSliderRow(p, AppUi::SlAimPointY, L"Aim point from top", 0.0f, 100.0f, aim.aimPointY * 100.0f,
		Fmt(L"%.0f%%", aim.aimPointY * 100.0f), x, right, y);

	DrawSliderRow(p, AppUi::SlDamping, L"Damping", 0.0f, 100.0f, aim.damping * 100.0f,
		Fmt(L"%.0f%%", aim.damping * 100.0f), x, right, y);

	DrawSliderRow(p, AppUi::SlLead, L"Target lead", 0.0f, 150.0f, aim.leadSeconds * 1000.0f,
		Fmt(L"%.0f ms", aim.leadSeconds * 1000.0f), x, right, y);

	DrawSliderRow(p, AppUi::SlRelease, L"Release speed", 100.0f, 600.0f, aim.releaseRate * 100.0f,
		Fmt(L"%.1fx", aim.releaseRate), x, right, y);

	DrawSliderRow(p, AppUi::SlLockHold, L"Lock hold", 0.0f, 600.0f, aim.lockHoldMs,
		Fmt(L"%.0f ms", aim.lockHoldMs), x, right, y);

	DrawSliderRow(p, AppUi::SlReverseDz, L"Lock retention", 100.0f, 160.0f, aim.reverseDeadzone * 100.0f,
		Fmt(L"%.0f%%", aim.reverseDeadzone * 100.0f), x, right, y);

	DrawSliderRow(p, AppUi::SlFreedom, L"Takeover", 100.0f, 250.0f, aim.takeover * 100.0f,
		Fmt(L"%.0f%%", aim.takeover * 100.0f), x, right, y);

	y += 4.0f;
	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 18.0f;

	DrawSection(p, x, right, y, L"EXTRA STICKY TARGET");
	DrawCheckRow(p, AppUi::BtnStickyEnabled, L"Extra sticky target", aim.stickyEnabled, x, right, y);
	if (aim.stickyEnabled)
	{
		DrawSliderRow(p, AppUi::SlStickyStrength, L"Sticky strength", 0.0f, 100.0f,
			aim.stickyStrength, Fmt(L"%.0f%%", aim.stickyStrength), x, right, y);
		DrawSliderRow(p, AppUi::SlStickyRamp, L"Sticky ramp", 0.0f, 2000.0f,
			aim.stickyRampMs, Fmt(L"%.0f ms", aim.stickyRampMs), x, right, y);
		DrawSliderRow(p, AppUi::SlStickyFalloff, L"Distance falloff", 0.0f, 100.0f,
			aim.stickyDistanceFalloff, Fmt(L"%.0f%%", aim.stickyDistanceFalloff), x, right, y);
		DrawCheckRow(p, AppUi::BtnStickyShootOnly, L"Only while fire (RT)",
			aim.stickyShootOnly, x, right, y);
	}

	if (y > bottom)
		return;

	y += 4.0f;
	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 18.0f;

	p.TextAt(L"TARGET", x, y, width * 0.5f, ui::Font::Heading, ui::Ink::Muted);
	y += 22.0f;

	{
		const D2D1_RECT_F classButton = D2D1::RectF(x, y, right, y + 30.0f);
		p.Panel(classButton, 7.0f, ui::Ink::PanelAlt, ui::Ink::Stroke);
		p.TextAt(L"Lock onto", x + 12.0f, y + 15.0f, 84.0f, ui::Font::Small, ui::Ink::Muted);
		const std::wstring classText = aim.targetClass < 0 ? L"Any class" : ClassLabel(aim.targetClass);
		p.TextRight(classText + L"   v", right - 12.0f, y + 15.0f, width - 108.0f,
			ui::Font::Small, ui::Ink::Text);
		buttonHits_.emplace_back(classButton, AppUi::BtnClassPick);
		y += 38.0f;
	}

	{
		DrawCheckRow(p, AppUi::BtnRequireHold, L"Hold to aim", aim.requireHold, x, right, y);

		const D2D1_RECT_F keyButton = D2D1::RectF(x, y, right, y + 30.0f);
		p.Panel(keyButton, 7.0f, ui::Ink::PanelAlt,
			aim.requireHold ? ui::Ink::Stroke : ui::Ink::StrokeStrong);
		p.TextAt(L"Aim while", x + 12.0f, y + 15.0f, 84.0f, ui::Font::Small,
			aim.requireHold ? ui::Ink::Muted : ui::Ink::StrokeStrong);
		p.TextRight(aim.requireHold ? HoldButtonName(aim.holdButton) + L"   v" : L"Always",
			right - 12.0f, y + 15.0f, width - 108.0f, ui::Font::Small,
			aim.requireHold ? ui::Ink::Text : ui::Ink::StrokeStrong);
		if (aim.requireHold)
			buttonHits_.emplace_back(keyButton, AppUi::BtnKeyPick);
		y += 38.0f;
	}

	if (bottom - y >= 52.0f)
	{
		p.Text(L"Correction is blended onto the right stick and", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 20.0f;
		p.Text(L"only locks targets inside the FOV circle.", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
	}
}

void App::DrawModelTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	p.TextAt(L"DETECTION MODEL", x, y + 9.0f, width * 0.6f, ui::Font::Heading, ui::Ink::Muted);

	const std::wstring stateText = detector_.Loaded() ? L"LOADED" : L"NONE";
	const float pillWidth = p.Measure(stateText, ui::Font::Small).width + 20.0f;
	p.Pill(right - pillWidth, y, stateText,
		detector_.Loaded() ? ui::Ink::OkSoft : ui::Ink::PanelAlt,
		detector_.Loaded() ? ui::Ink::Ok : ui::Ink::Muted);

	y += 34.0f;

	auto row = [&](const wchar_t* label, const std::wstring& value)
	{
		p.TextAt(label, x, y, width - 120.0f, ui::Font::Small, ui::Ink::Muted);
		p.TextRight(p.Ellipsize(value, ui::Font::Mono, 118.0f), right, y, 118.0f,
			ui::Font::Mono, ui::Ink::Text);
		y += 24.0f;
	};

	if (detector_.Loaded())
	{
		row(L"File", detector_.ModelName());
		row(L"Input", Fmt(L"%d x %d", detector_.InputWidth(), detector_.InputHeight()));
		row(L"Classes", Fmt(L"%d", detector_.NumClasses()));
		row(L"Inference", Fmt(L"%.0f ms  %.1f/s", detector_.LastInferenceMs(), inferenceFps_));
	}
	else
	{
		p.Text(L"No model loaded. Drop a YOLO .onnx or", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 20.0f;
		p.Text(L".ennx file into the models folder next to", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 20.0f;
		p.Text(L"the app, or browse for one below.", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 30.0f;
	}

	const D2D1_RECT_F loadButton = D2D1::RectF(x, y, right, y + 30.0f);
	p.FillRound(loadButton, 7.0f, ui::Ink::AccentSoft);
	p.StrokeRound(loadButton, 7.0f, ui::Ink::Accent, 1.0f);
	p.Text(L"LOAD MODEL FROM DISK...", loadButton, ui::Font::Small, ui::Ink::Accent,
		DWRITE_TEXT_ALIGNMENT_CENTER);
	buttonHits_.emplace_back(loadButton, AppUi::BtnLoadDisk);
	y += 42.0f;

	if (y > bottom)
		return;

	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 18.0f;

	p.TextAt(L"MODELS FOLDER", x, y, width - 90.0f, ui::Font::Heading, ui::Ink::Muted);
	const D2D1_RECT_F refreshButton = D2D1::RectF(right - 76.0f, y - 4.0f, right, y + 18.0f);
	p.FillRound(refreshButton, 6.0f, ui::Ink::PanelAlt);
	p.StrokeRound(refreshButton, 6.0f, ui::Ink::Stroke, 1.0f);
	p.Text(L"REFRESH", refreshButton, ui::Font::Small, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
	buttonHits_.emplace_back(refreshButton, AppUi::BtnRefreshModels);
	y += 26.0f;

	if (models_.empty())
	{
		p.Text(L"models folder is empty", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 30.0f;
	}
	else
	{
		for (int i = 0; i < static_cast<int>(models_.size()); ++i)
		{
			if (y + 34.0f > bottom)
				break;

			const D2D1_RECT_F rowRect = D2D1::RectF(x, y, right, y + 30.0f);
			const bool current = detector_.Loaded() &&
				models_[i].path == profile_.modelPath;

			p.FillRound(rowRect, 7.0f, ui::Ink::PanelAlt);
			if (current)
				p.StrokeRound(rowRect, 7.0f, ui::Ink::Accent, 1.0f);

			const std::wstring name = p.Ellipsize(models_[i].path.filename().wstring(),
				ui::Font::Small, width - 92.0f);
			p.TextAt(name, x + 12.0f, y + 15.0f, width - 96.0f, ui::Font::Small,
				current ? ui::Ink::Accent : ui::Ink::Text);
			p.TextRight(Fmt(L"%.1f MB", static_cast<double>(models_[i].size) / (1024.0 * 1024.0)),
				right - 12.0f, y + 15.0f, 76.0f, ui::Font::Mono, ui::Ink::Muted);

			buttonHits_.emplace_back(rowRect, AppUi::BtnModelRowBase + i);
			y += 36.0f;
		}
	}

	if (detector_.NumClasses() > 0 && bottom - y >= 90.0f)
	{
		y += 8.0f;
		p.Line(x, y, right, y, ui::Ink::Stroke);
		y += 18.0f;

		p.TextAt(L"CLASSES - CLICK TO LOCK ONTO", x, y, width, ui::Font::Heading, ui::Ink::Muted);
		y += 24.0f;

		const int classCount = detector_.NumClasses();
		int chipX = 0;
		for (int c = 0; c < classCount && y + 30.0f <= bottom; ++c)
		{
			const std::wstring label = ClassLabel(c);
			const float chipWidth = p.Measure(label, ui::Font::Small).width + 18.0f;

			if (chipX > 0 && chipX + chipWidth > width)
			{
				chipX = 0;
				y += 30.0f;
			}

			const D2D1_RECT_F chipRect = D2D1::RectF(x + chipX, y - 4.0f, x + chipX + chipWidth, y + 18.0f);
			const bool selected = profile_.aim.targetClass == c;
			p.FillRound(chipRect, 6.0f, selected ? ui::Ink::AccentSoft : ui::Ink::PanelAlt);
			if (selected)
				p.StrokeRound(chipRect, 6.0f, ui::Ink::Accent, 1.0f);
			p.Text(label, chipRect, ui::Font::Small, selected ? ui::Ink::Accent : ui::Ink::Muted,
				DWRITE_TEXT_ALIGNMENT_CENTER);

			buttonHits_.emplace_back(chipRect, AppUi::BtnChipBase + c);
			chipX += static_cast<int>(chipWidth) + 8;
		}
	}
}

void App::DrawPadsTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	if (padListTimer_ <= 0.0f)
	{
		padListTimer_ = 2.0f;

		std::vector<input::GamingDevice> devices;
		std::wstring error;
		if (!padIsolation_.ListGamingDevices(devices, error))
			padListError_ = error;
		else
			padListError_.clear();

		padDevices_.clear();
		for (const auto& device : devices)
		{
			PadDeviceRow row;
			row.name = device.friendlyName;
			row.path = device.instancePath;
			row.baseContainerPath = device.baseContainerPath;
			row.hidden = device.hidden;
			row.virtualPad = device.virtualPad;
			padDevices_.push_back(row);

			if (padDevices_.size() >= 12)
				break;
		}
	}

	const bool hidHide = padIsolation_.Available();
	const bool locked = !padListError_.empty();

	p.TextAt(L"CONTROLLERS", x, y + 9.0f, width * 0.6f, ui::Font::Heading, ui::Ink::Muted);

	const std::wstring stateText = !hidHide ? L"NO HIDHIDE" : (locked ? L"HIDHIDE LOCKED" : L"HIDHIDE READY");
	const float pillWidth = p.Measure(stateText, ui::Font::Small).width + 20.0f;
	p.Pill(right - pillWidth, y, stateText,
		hidHide && !locked ? ui::Ink::OkSoft : ui::Ink::WarnSoft,
		hidHide && !locked ? ui::Ink::Ok : ui::Ink::Warn);

	y += 34.0f;

	p.TextAt(L"MERGE INPUT FROM", x, y, width, ui::Font::Heading, ui::Ink::Muted);
	y += 22.0f;

	const int virtualSlot = virtualPad_.UserIndex();
	const int activeSlot = xinput_.Slot();

	auto sourceRow = [&](const std::wstring& label, const std::wstring& detail, int slot, bool selected)
	{
		if (y + 32.0f > bottom)
			return;

		const D2D1_RECT_F rowRect = D2D1::RectF(x, y, right, y + 28.0f);
		p.FillRound(rowRect, 7.0f, selected ? ui::Ink::AccentSoft : ui::Ink::PanelAlt);
		if (selected)
			p.StrokeRound(rowRect, 7.0f, ui::Ink::Accent, 1.0f);

		p.TextAt(label, rowRect.left + 12.0f, y + 14.0f, width * 0.55f, ui::Font::Small,
			selected ? ui::Ink::Accent : ui::Ink::Text);
		p.TextRight(detail, right - 12.0f, y + 14.0f, width * 0.4f, ui::Font::Mono, ui::Ink::Muted);

		buttonHits_.emplace_back(rowRect, AppUi::BtnMergePadBase + slot + 1);
		y += 32.0f;
	};

	sourceRow(L"ALL CONNECTED PADS",
		activeSlot >= 0 ? Fmt(L"using %d", activeSlot + 1) : std::wstring(),
		-1, profile_.mergeSlots.empty());

	for (int slot = 0; slot < XUSER_MAX_COUNT; ++slot)
	{
		if (slot == virtualSlot)
			continue;

		XINPUT_STATE state{};
		if (XInputGetState(static_cast<DWORD>(slot), &state) != ERROR_SUCCESS)
			continue;

		const bool enabled = profile_.mergeSlots.empty()
			|| std::find(profile_.mergeSlots.begin(), profile_.mergeSlots.end(), slot) != profile_.mergeSlots.end();
		sourceRow(Fmt(L"PAD %d", slot + 1),
			enabled ? L"MERGED" : L"OFF",
			slot, enabled);
	}

	y += 8.0f;
	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 16.0f;

	p.TextAt(L"DEVICES - CLICK TO HIDE / SHOW", x, y, width, ui::Font::Heading, ui::Ink::Muted);
	y += 24.0f;

	if (!hidHide)
	{
		p.Text(L"Install HidHide to manage which controllers the game sees.",
			D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Muted);
		y += 24.0f;
	}
	else if (locked)
	{
		p.Text(p.Ellipsize(padListError_, ui::Font::Small, width),
			D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Warn);
		y += 24.0f;
	}
	else if (padDevices_.empty())
	{
		p.Text(L"no gaming devices detected", D2D1::RectF(x, y - 10.0f, right, y + 10.0f),
			ui::Font::Small, ui::Ink::Muted);
		y += 24.0f;
	}
	else
	{
		for (int i = 0; i < static_cast<int>(padDevices_.size()); ++i)
		{
			if (y + 32.0f > bottom)
				break;

			const PadDeviceRow& device = padDevices_[i];
			const D2D1_RECT_F rowRect = D2D1::RectF(x, y, right, y + 28.0f);

			p.FillRound(rowRect, 7.0f, ui::Ink::PanelAlt);
			p.TextAt(p.Ellipsize(device.name, ui::Font::Small, width - 110.0f),
				rowRect.left + 12.0f, y + 14.0f, width - 112.0f, ui::Font::Small,
				device.hidden ? ui::Ink::Muted : ui::Ink::Text);

			const std::wstring tag = device.virtualPad
				? L"VIRTUAL"
				: (device.hidden ? L"HIDDEN" : L"VISIBLE");
			p.TextRight(tag, right - 12.0f, y + 14.0f, 84.0f, ui::Font::Mono,
				device.virtualPad ? ui::Ink::Accent : (device.hidden ? ui::Ink::Ok : ui::Ink::Muted));

			if (!device.virtualPad)
				buttonHits_.emplace_back(rowRect, AppUi::BtnHideDeviceBase + i);

			y += 32.0f;
		}
	}

	if (bottom - y > 36.0f)
	{
		y += 4.0f;
		p.Text(L"Xbox / XInput pads can stay visible to the game",
			D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Muted);
		y += 16.0f;
		p.Text(L"even when hidden - a HidHide limitation.",
			D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Muted);
		y += 16.0f;
	}
}

void App::DrawDetectTab(ui::Painter& p, float x, float width, float right, float bottom, float& y)
{
	input::AimSettings& aim = profile_.aim;

	p.TextAt(L"DETECTION", x, y + 9.0f, width * 0.6f, ui::Font::Heading, ui::Ink::Muted);

	const std::wstring stateText = aim.cropToModel ? L"CROP" : L"FULL FRAME";
	const float pillWidth = p.Measure(stateText, ui::Font::Small).width + 20.0f;
	p.Pill(right - pillWidth, y, stateText,
		aim.cropToModel ? ui::Ink::AccentSoft : ui::Ink::PanelAlt,
		aim.cropToModel ? ui::Ink::Accent : ui::Ink::Muted);

	y += 34.0f;

	const float inputSize = static_cast<float>((std::min)(detector_.InputWidth(), detector_.InputHeight()));
	p.TextAt(Fmt(L"model input %d x %d", detector_.InputWidth(), detector_.InputHeight()),
		x, y, width, ui::Font::Small, ui::Ink::Muted);
	y += 22.0f;

	p.TextAt(L"REGION", x, y, width, ui::Font::Heading, ui::Ink::Muted);
	y += 22.0f;

	DrawSliderRow(p, AppUi::SlDetectScale, L"Detect scale", 50.0f, 200.0f, aim.detectScale * 100.0f,
		Fmt(L"%.0f%%", aim.detectScale * 100.0f), x, right, y);

	DrawSliderRow(p, AppUi::SlFarZoom, L"Far acquire zoom", 50.0f, 100.0f, aim.farZoom * 100.0f,
		Fmt(L"%.0f%%", aim.farZoom * 100.0f), x, right, y);

	DrawSliderRow(p, AppUi::SlNightGain, L"Night boost", 0.0f, 150.0f, aim.nightGain * 100.0f,
		Fmt(L"%.0f%%", aim.nightGain * 100.0f), x, right, y);

	if (inputSize > 0.0f)
	{
		const int region = static_cast<int>(inputSize * aim.detectScale + 0.5f);
		p.Text(Fmt(L"%d px region - lower magnifies far targets", region),
			D2D1::RectF(x, y - 12.0f, right, y + 8.0f), ui::Font::Small, ui::Ink::Muted);
		y += 18.0f;
	}

	DrawCheckRow(p, AppUi::BtnToggleCrop, L"Centred crop (zero resize)", aim.cropToModel,
		x, right, y);

	DrawCheckRow(p, AppUi::BtnToggleFovShape, L"Square FOV", aim.squareFov, x, right, y);

	p.Line(x, y, right, y, ui::Ink::Stroke);
	y += 14.0f;

	DrawSection(p, x, right, y, L"YOLO DETECTION");

	DrawSliderRow(p, AppUi::SlDetectConfidence, L"Raw confidence", 1.0f, 50.0f,
		aim.detectConfidence * 100.0f, Fmt(L"%.0f%%", aim.detectConfidence * 100.0f), x, right, y);
	DrawSliderRow(p, AppUi::SlDetectNms, L"NMS IoU", 10.0f, 90.0f, aim.nmsIou * 100.0f,
		Fmt(L"%.0f%%", aim.nmsIou * 100.0f), x, right, y);
	DrawSliderRow(p, AppUi::SlMinConfidence, L"Lock confidence", 5.0f, 95.0f,
		aim.minConfidence * 100.0f, Fmt(L"%.0f%%", aim.minConfidence * 100.0f), x, right, y);
	DrawSliderRow(p, AppUi::SlDetectInterval, L"Detect interval", 0.0f, 250.0f,
		aim.detectIntervalMs, Fmt(L"%.0f ms", aim.detectIntervalMs), x, right, y);

	if (bottom - y > 40.0f)
	{
		y += 4.0f;
		p.Text(L"Lower raw confidence catches faint, distant targets; raise it",
			D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Muted);
		y += 16.0f;
		p.Text(L"if false boxes appear. Lower scale zooms into the FOV.",
			D2D1::RectF(x, y - 10.0f, right, y + 10.0f), ui::Font::Small, ui::Ink::Muted);
		y += 16.0f;
	}
}

void App::DrawFooter(ui::Painter& p)
{
	const float width = logicalWidth_;
	const float height = logicalHeight_;
	const float lineY = height - kFooterHeight;

	p.Line(0.0f, lineY, width, lineY, ui::Ink::Stroke, 1.0f);
	p.TextAt(L"ENGINE 0.4  -  skeet-style input layer", kPad, lineY + 15.0f,
		width * 0.55f, ui::Font::Small, ui::Ink::Muted);

	std::wstring detectionText;
	if (detector_.Loaded())
		detectionText = Fmt(L"%ls  ·  %.1f det/s  ·  %.0f ms/infer",
			p.Ellipsize(detector_.ModelName(), ui::Font::Small, 220.0f).c_str(),
			inferenceFps_, detector_.LastInferenceMs());
	else
		detectionText = L"No model loaded - aim assist idle";

	p.TextRight(detectionText, width - kPad, lineY + 15.0f, 480.0f, ui::Font::Small, ui::Ink::Muted);
}

void App::DrawPicker(ui::Painter& p)
{
	const float width = logicalWidth_;
	const float height = logicalHeight_;

	p.FillRect(D2D1::RectF(0.0f, 0.0f, width, height), ui::Ink::Scrim);

	const D2D1_RECT_F panel = PickerCard(width, height, static_cast<int>(windows_.size()));

	p.Panel(panel, 14.0f, ui::Ink::Panel, ui::Ink::StrokeStrong);
	p.TextAt(L"SELECT CAPTURE TARGET", panel.left + 24.0f, panel.top + 32.0f, 400.0f,
		ui::Font::Heading, ui::Ink::Accent);
	p.TextRight(Fmt(L"%d windows", static_cast<int>(windows_.size())), panel.right - 24.0f,
		panel.top + 32.0f, 140.0f, ui::Font::Small, ui::Ink::Muted);

	p.TextAt(L"Any visible window can be mirrored. Cloud play sessions work best in a dedicated browser window.",
		panel.left + 24.0f, panel.top + 58.0f, panel.right - panel.left - 48.0f,
		ui::Font::Small, ui::Ink::Muted);

	const float listTop = panel.top + 84.0f;
	const float listBottom = panel.bottom - 52.0f;
	const float rowHeight = kPickerRowHeight;
	const int visible = VisibleRows();
	const int offset = ScrollOffset();
	const int total = static_cast<int>(windows_.size());

	pickerRows_.clear();

	if (windows_.empty())
	{
		p.Text(L"No capturable windows found", D2D1::RectF(panel.left, listTop, panel.right, listTop + 40.0f),
			ui::Font::Body, ui::Ink::Muted, DWRITE_TEXT_ALIGNMENT_CENTER);
	}
	else
	{
		for (int row = 0; row < visible && offset + row < total; ++row)
		{
			const int index = offset + row;
			const capture::WindowTarget& item = windows_[index];

			const float rowY = listTop + row * rowHeight;
			const D2D1_RECT_F rowRect = D2D1::RectF(panel.left + 24.0f, rowY,
				panel.right - 24.0f, rowY + rowHeight - 6.0f);

			const bool selected = (index == pickerSelection_);
			const bool hovered = (index == pickerHover_);

			if (selected)
			{
				p.FillRound(rowRect, 9.0f, ui::Ink::AccentSoft);
				p.StrokeRound(rowRect, 9.0f, ui::Ink::Accent, 1.0f);
			}
			else if (hovered)
			{
				p.FillRound(rowRect, 9.0f, ui::Ink::PanelAlt);
			}
			else
			{
				p.FillRound(rowRect, 9.0f, ui::Ink::PanelAlt);
			}

			p.TextRight(Fmt(L"%d", index + 1), rowRect.left + 30.0f, (rowRect.top + rowRect.bottom) * 0.5f,
				24.0f, ui::Font::Mono, selected ? ui::Ink::Accent : ui::Ink::Muted);

			const float textLeft = rowRect.left + 44.0f;
			const float textRight = rowRect.right - 220.0f;

			const std::wstring title = p.Ellipsize(item.title, ui::Font::Body, textRight - textLeft);
			p.Text(title, D2D1::RectF(textLeft, rowRect.top, textRight, rowRect.bottom),
				ui::Font::Body, ui::Ink::Text);

			const std::wstring detail = p.Ellipsize(
				Fmt(L"%ls  -  %d x %d", item.process.c_str(), item.width, item.height),
				ui::Font::Small, 200.0f);
			p.TextRight(detail, rowRect.right - 12.0f, (rowRect.top + rowRect.bottom) * 0.5f, 208.0f,
				ui::Font::Small, ui::Ink::Muted);

			pickerRows_.emplace_back(rowRect, index);
		}
	}

	const D2D1_RECT_F footerRect = D2D1::RectF(panel.left + 24.0f, panel.bottom - 40.0f,
		panel.right - 24.0f, panel.bottom - 10.0f);

	p.Line(footerRect.left, footerRect.top - 6.0f, footerRect.right, footerRect.top - 6.0f, ui::Ink::Stroke);

	p.TextAt(L"Up/Down move   Enter attach   R refresh   Esc cancel", footerRect.left,
		(footerRect.top + footerRect.bottom) * 0.5f, 520.0f, ui::Font::Small, ui::Ink::Muted);
	p.TextRight(Fmt(L"%d / %d", pickerSelection_ + 1, (std::max)(total, 1)), footerRect.right,
		(footerRect.top + footerRect.bottom) * 0.5f, 90.0f, ui::Font::Mono, ui::Ink::Muted);
}

void App::DrawToast(ui::Painter& p)
{
	if (toastTimer_ <= 0.0f || toast_.empty())
		return;

	const float width = logicalWidth_;
	const float height = logicalHeight_;

	const float textWidth = p.Measure(toast_, ui::Font::Small).width;
	const float boxWidth = (std::min)(textWidth + 32.0f, width - 80.0f);
	const float left = (width - boxWidth) * 0.5f;
	const float top = height - kFooterHeight - 52.0f;

	const D2D1_RECT_F box = D2D1::RectF(left, top, left + boxWidth, top + 32.0f);
	p.FillRound(box, 8.0f, ui::Ink::PanelAlt);
	p.StrokeRound(box, 8.0f, ui::Ink::StrokeStrong, 1.0f);
	p.Text(toast_, box, ui::Font::Small, ui::Ink::Text, DWRITE_TEXT_ALIGNMENT_CENTER);
}

int App::VisibleRows() const
{
	const D2D1_RECT_F card = PickerCard(logicalWidth_, logicalHeight_,
		static_cast<int>(windows_.size()));
	const float listTop = card.top + 84.0f;
	const float listBottom = card.bottom - 52.0f;
	return (std::max)(1, static_cast<int>((listBottom - listTop) / kPickerRowHeight));
}

int App::ScrollOffset() const
{
	const int maximum = (std::max)(0, static_cast<int>(windows_.size()) - VisibleRows());
	return std::clamp(pickerScroll_, 0, maximum);
}

void App::OpenPicker()
{
	windows_ = capture::EnumerateWindows();

	pickerSelection_ = 0;
	for (int i = 0; i < static_cast<int>(windows_.size()); ++i)
	{
		if (windows_[i].hwnd == target_)
		{
			pickerSelection_ = i;
			break;
		}
	}

	const int visible = VisibleRows();
	const int maximum = (std::max)(0, static_cast<int>(windows_.size()) - visible);
	pickerScroll_ = std::clamp(pickerSelection_ - visible / 2, 0, maximum);

	pickerOpen_ = true;
	SetForegroundWindow(window_);
	SetFocus(window_);
}

void App::ClosePicker()
{
	pickerOpen_ = false;
	pickerHover_ = -1;
	pickerRows_.clear();
}

void App::AttachTarget(const capture::WindowTarget& target)
{
	target_ = target.hwnd;
	targetTitle_ = target.title;

	DetachCapture();
	attachRetry_ = 0.0f;
	targetPoll_ = 0.0f;
	targetRect_ = capture::ClientScreenRect(target_);

	SetToast(L"Capturing: " + target.title, 2.5f);
	ClosePicker();

	util::Log(L"Target set to \"%ls\" (pid %lu)", target.title.c_str(), target.pid);
}

void App::ClearTarget()
{
	target_ = nullptr;
	targetTitle_.clear();
	DetachCapture();
}

void App::MoveSelection(int delta)
{
	if (windows_.empty())
		return;

	const int count = static_cast<int>(windows_.size());
	pickerSelection_ = std::clamp(pickerSelection_ + delta, 0, count - 1);

	const int visible = VisibleRows();
	const int maximum = (std::max)(0, count - visible);

	if (pickerSelection_ < pickerScroll_)
		pickerScroll_ = pickerSelection_;
	else if (pickerSelection_ >= pickerScroll_ + visible)
		pickerScroll_ = pickerSelection_ - visible + 1;

	pickerScroll_ = std::clamp(pickerScroll_, 0, maximum);
}

void App::HandlePickerKey(WPARAM key)
{
	switch (key)
	{
	case VK_UP:
		MoveSelection(-1);
		break;
	case VK_DOWN:
		MoveSelection(1);
		break;
	case VK_HOME:
		MoveSelection(-pickerSelection_);
		break;
	case VK_END:
		MoveSelection(static_cast<int>(windows_.size()));
		break;
	case VK_PRIOR:
		MoveSelection(-VisibleRows());
		break;
	case VK_NEXT:
		MoveSelection(VisibleRows());
		break;
	case 'R':
	{
		const int selection = pickerSelection_;
		windows_ = capture::EnumerateWindows();
		pickerSelection_ = std::clamp(selection, 0, (std::max)(0, static_cast<int>(windows_.size()) - 1));
		SetToast(L"Window list refreshed", 1.5f);
		break;
	}
	case VK_RETURN:
		if (pickerSelection_ >= 0 && pickerSelection_ < static_cast<int>(windows_.size()))
			AttachTarget(windows_[pickerSelection_]);
		break;
	case VK_ESCAPE:
		ClosePicker();
		break;
	default:
		break;
	}
}

void App::SetToast(const std::wstring& text, float seconds)
{
	toast_ = text;
	toastTimer_ = seconds;
	util::Log(L"%ls", text.c_str());

	if (activity_.empty() || activity_.back() != text)
	{
		activity_.push_back(text);
		if (activity_.size() > 5)
			activity_.erase(activity_.begin());
	}
}

void App::ScanModels()
{
	models_.clear();

	std::error_code ec;
	if (!std::filesystem::is_directory(modelDir_, ec))
		return;

	for (const auto& entry : std::filesystem::directory_iterator(modelDir_, ec))
	{
		if (!entry.is_regular_file())
			continue;

		const std::wstring extension = LowerWide(entry.path().extension().wstring());
		if (extension != L".onnx" && extension != L".ennx")
			continue;

		ModelEntry model;
		model.path = entry.path();
		model.size = entry.file_size(ec);
		models_.push_back(model);
	}

	std::sort(models_.begin(), models_.end(),
		[](const ModelEntry& a, const ModelEntry& b)
		{ return a.path.filename().wstring() < b.path.filename().wstring(); });
}

bool App::LoadModel(const std::filesystem::path& path, bool silent)
{
	aim_.Reset();
	detections_.clear();

	std::error_code ec;
	if (!std::filesystem::is_regular_file(path, ec))
	{
		if (!silent)
			SetToast(L"Model file not found: " + path.filename().wstring(), 4.0f);
		return false;
	}

	detector_.Unload();

	std::wstring error;
	if (!detector_.Load(path, error))
	{
		util::Log(L"Model load failed: %ls (%ls)", path.wstring().c_str(), error.c_str());
		if (!silent)
			SetToast(L"Model load failed: " + error, 5.0f);
		return false;
	}

	// Run a warm-up frame so the head layout and class count are known at once.
	{
		std::vector<uint8_t> dummy(8 * 8 * 4, 0);
		detector_.RequestFrame(dummy.data(), 8, 8);

		std::vector<detect::Box> warmup;
		for (int i = 0; i < 400 && detector_.NumClasses() == 0; ++i)
		{
			detector_.PollResults(warmup);
			Sleep(5);
		}
	}

	profile_.modelPath = path.wstring();
	LoadClassLabels(path);
	aim_.SetSettings(profile_.aim);
	SaveSettingsNow();
	ScanModels();

	const std::wstring message = detector_.NumClasses() > 0
		? Fmt(L"Model loaded: %ls (%d classes)", detector_.ModelName().c_str(), detector_.NumClasses())
		: L"Model loaded";
	SetToast(message, 3.0f);
	util::Log(L"Model loaded: %ls", path.wstring().c_str());

	return true;
}

void App::SaveConfigDialog()
{
	wchar_t file[MAX_PATH]{};
	const std::wstring suggested = (profile_.sourcePath.parent_path() / L"config.json").wstring();
	wcsncpy_s(file, suggested.c_str(), _TRUNCATE);

	OPENFILENAMEW ofn{};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = window_;
	ofn.lpstrFilter = L"JSON config (*.json)\0*.json\0All files (*.*)\0*.*\0";
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrDefExt = L"json";
	ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

	if (GetSaveFileNameW(&ofn) == 0)
		return;

	std::string error;
	if (profile_.SaveJson(file, error))
	{
		util::Log(L"Config saved to %ls", file);
		SetToast(L"Config saved", 2.0f);
	}
	else
	{
		SetToast(L"Save failed: " + ToWide(error), 4.0f);
	}
}

void App::LoadConfigDialog()
{
	wchar_t file[MAX_PATH]{};
	const std::wstring suggested = (profile_.sourcePath.parent_path() / L"config.json").wstring();
	wcsncpy_s(file, suggested.c_str(), _TRUNCATE);

	OPENFILENAMEW ofn{};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = window_;
	ofn.lpstrFilter = L"JSON config (*.json)\0*.json\0All files (*.*)\0*.*\0";
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrDefExt = L"json";
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

	if (GetOpenFileNameW(&ofn) == 0)
		return;

	input::Profile loaded = profile_;
	std::string error;
	if (!loaded.LoadJson(file, error))
	{
		SetToast(L"Load failed: " + ToWide(error), 4.0f);
		return;
	}

	profile_ = std::move(loaded);
	transformer_.SetProfile(profile_);
	aim_.SetSettings(profile_.aim);
	xinput_.SetEnabledSlots(profile_.mergeSlots);

	std::error_code ec;
	if (!profile_.modelPath.empty() && std::filesystem::is_regular_file(profile_.modelPath, ec))
		LoadModel(profile_.modelPath, true);
	else
		ScanModels();

	SaveSettingsNow();
	util::Log(L"Config loaded from %ls", file);
	SetToast(L"Config loaded", 2.0f);
}

void App::BrowseForModel()
{
	wchar_t file[MAX_PATH]{};
	static const wchar_t kFilter[] =
		L"ONNX models (*.onnx;*.ennx)\0*.onnx;*.ennx\0All files (*.*)\0*.*\0";

	OPENFILENAMEW ofn{};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = window_;
	ofn.lpstrFilter = kFilter;
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrInitialDir = modelDir_.wstring().c_str();
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

	if (GetOpenFileNameW(&ofn) != 0)
		LoadModel(std::filesystem::path(file));
}

void App::LoadClassLabels(const std::filesystem::path& modelPath)
{
	classLabels_.clear();

	// YOLO convention is "<model>.txt"; some tooling ships "<model>.names".
	const std::vector<std::filesystem::path> candidates = {
		modelPath.parent_path() / (modelPath.stem().string() + ".txt"),
		modelPath.parent_path() / (modelPath.stem().string() + ".names"),
		modelDir_ / L"labels.txt",
	};

	for (const auto& candidate : candidates)
	{
		std::ifstream file(candidate);
		if (!file.is_open())
			continue;

		std::string line;
		while (std::getline(file, line))
		{
			const size_t first = line.find_first_not_of(" \t\r\n");
			if (first == std::string::npos)
				continue;
			const size_t last = line.find_last_not_of(" \t\r\n");

			std::wstring label = ToWide(line.substr(first, last - first + 1));
			if (!label.empty())
				classLabels_.push_back(label);
		}

		break;
	}
}

std::wstring App::ClassLabel(int classId) const
{
	if (classId < 0)
		return L"Any class";
	if (classId < static_cast<int>(classLabels_.size()))
		return classLabels_[classId];
	return Fmt(L"class %d", classId);
}

std::wstring App::HoldButtonName(uint32_t mask)
{
	for (const auto& choice : kAimKeyChoices)
	{
		if (choice.mask == mask)
			return choice.label;
	}
	return L"Custom";
}

void App::SetAimEnabled(bool enabled)
{
	profile_.aim.enabled = enabled;
	aim_.SetSettings(profile_.aim);
	if (!enabled)
		aim_.Reset();
	SaveSettingsNow();
	SetToast(enabled ? L"Aim assist on" : L"Aim assist off", 1.5f);
}

void App::SaveSettingsNow()
{
	profile_.Save(profile_.sourcePath);
}

void App::SyncSliderValue(int id, float value)
{
	input::AimSettings& aim = profile_.aim;

	switch (id)
	{
	case AppUi::SlFovRadius:
		aim.fovRadius = std::clamp(value, 20.0f, 800.0f);
		break;
	case AppUi::SlSmoothing:
		aim.smoothingMs = std::clamp(value, 1.0f, 250.0f);
		break;
	case AppUi::SlMaxStick:
		aim.maxStick = std::clamp(value / 100.0f, 0.05f, 1.0f);
		break;
	case AppUi::SlCurve:
		aim.curve = std::clamp(value, 0.2f, 3.0f);
		break;
	case AppUi::SlSensitivity:
		aim.sensitivity = std::clamp(value, 0.1f, 3.0f);
		break;
	case AppUi::SlDeadzonePx:
		aim.deadzonePx = std::clamp(value, 0.0f, 60.0f);
		break;
	case AppUi::SlAimPointY:
		aim.aimPointY = std::clamp(value / 100.0f, 0.0f, 1.0f);
		break;
	case AppUi::SlMinConfidence:
		aim.minConfidence = std::clamp(value / 100.0f, 0.05f, 0.95f);
		break;
	case AppUi::SlDetectInterval:
		aim.detectIntervalMs = std::clamp(value, 0.0f, 250.0f);
		break;
	case AppUi::SlDamping:
		aim.damping = std::clamp(value / 100.0f, 0.0f, 1.0f);
		break;
	case AppUi::SlLead:
		aim.leadSeconds = std::clamp(value / 1000.0f, 0.0f, 0.15f);
		break;
	case AppUi::SlRelease:
		aim.releaseRate = std::clamp(value / 100.0f, 1.0f, 6.0f);
		break;
	case AppUi::SlDetectScale:
		aim.detectScale = std::clamp(value / 100.0f, 0.5f, 2.0f);
		break;
	case AppUi::SlDetectConfidence:
		aim.detectConfidence = std::clamp(value / 100.0f, 0.01f, 0.5f);
		break;
	case AppUi::SlDetectNms:
		aim.nmsIou = std::clamp(value / 100.0f, 0.1f, 0.9f);
		break;
	case AppUi::SlLockHold:
		aim.lockHoldMs = std::clamp(value, 0.0f, 600.0f);
		break;
	case AppUi::SlReverseDz:
		aim.reverseDeadzone = std::clamp(value / 100.0f, 1.0f, 1.6f);
		break;
	case AppUi::SlFreedom:
		aim.takeover = std::clamp(value / 100.0f, 1.0f, 2.5f);
		break;
	case AppUi::SlFarZoom:
		aim.farZoom = std::clamp(value / 100.0f, 0.5f, 1.0f);
		break;
	case AppUi::SlNightGain:
		aim.nightGain = std::clamp(value / 100.0f, 0.0f, 1.5f);
		break;
	case AppUi::SlBoost:
		aim.boost = std::clamp(value / 100.0f, 1.0f, 3.0f);
		break;
	case AppUi::SlBoostTicks:
		aim.boostTicks = std::clamp(static_cast<int>(std::lround(value)), 0, 20);
		break;
	case AppUi::SlMaxX:
		aim.maxXPercent = std::clamp(value, 5.0f, 100.0f);
		break;
	case AppUi::SlMaxY:
		aim.maxYPercent = std::clamp(value, 5.0f, 100.0f);
		break;
	case AppUi::SlOutDeadzone:
		aim.outputDeadzone = std::clamp(value / 100.0f, 0.0f, 0.1f);
		break;
	case AppUi::SlLatency:
		aim.latencyMs = std::clamp(value, 0.0f, 100.0f);
		break;
	case AppUi::SlReacquire:
		aim.focusReacquireMs = std::clamp(value, 0.0f, 1000.0f);
		break;
	case AppUi::SlBubble:
		aim.bubbleRadius = std::clamp(value, 0.0f, 200.0f);
		break;
	case AppUi::SlBubbleStrength:
		aim.bubbleStrength = std::clamp(value / 100.0f, 0.0f, 2.5f);
		break;
	case AppUi::SlPreview:
		aim.previewWidth = std::clamp(value, 200.0f, 720.0f);
		break;
	case AppUi::SlStickyStrength:
		aim.stickyStrength = std::clamp(value, 0.0f, 100.0f);
		break;
	case AppUi::SlStickyRamp:
		aim.stickyRampMs = std::clamp(value, 0.0f, 2000.0f);
		break;
	case AppUi::SlStickyFalloff:
		aim.stickyDistanceFalloff = std::clamp(value, 0.0f, 100.0f);
		break;
	default:
		return;
	}

	aim_.SetSettings(aim);
}

void App::OpenPopup(int kind, const D2D1_RECT_F& anchor)
{
	popupKind_ = kind;
	popupChoices_.clear();
	popupAnchor_ = anchor;
	popupScroll_ = 0;

	if (kind == AppUi::PopupClass)
	{
		popupChoices_.push_back(L"Any class");
		for (int c = 0; c < detector_.NumClasses(); ++c)
			popupChoices_.push_back(ClassLabel(c));

		const int selected = profile_.aim.targetClass < 0 ? 0 : profile_.aim.targetClass + 1;
		popupSelection_ = std::clamp(selected, 0, static_cast<int>(popupChoices_.size()) - 1);
	}
	else
	{
		for (const auto& choice : kAimKeyChoices)
			popupChoices_.push_back(choice.label);

		popupSelection_ = 0;
		for (int i = 0; i < static_cast<int>(std::size(kAimKeyChoices)); ++i)
		{
			if (kAimKeyChoices[i].mask == profile_.aim.holdButton)
			{
				popupSelection_ = i;
				break;
			}
		}
	}

	popupOpen_ = true;
}

void App::ClosePopup()
{
	popupOpen_ = false;
	popupRows_.clear();
}

void App::ApplyPopupSelection()
{
	if (popupKind_ == AppUi::PopupClass)
	{
		profile_.aim.targetClass = popupSelection_ <= 0 ? -1 : popupSelection_ - 1;
		aim_.SetSettings(profile_.aim);
		SaveSettingsNow();
		SetToast(L"Lock target: " + ClassLabel(profile_.aim.targetClass), 2.0f);
	}
	else if (popupSelection_ < static_cast<int>(std::size(kAimKeyChoices)))
	{
		profile_.aim.holdButton = kAimKeyChoices[popupSelection_].mask;
		aim_.SetSettings(profile_.aim);
		SaveSettingsNow();
		SetToast(L"Aim while: " + HoldButtonName(profile_.aim.holdButton), 2.0f);
	}
}

void App::HandlePopupKey(WPARAM key)
{
	const int count = static_cast<int>(popupChoices_.size());
	if (count == 0)
		return;

	switch (key)
	{
	case VK_UP:
		popupSelection_ = std::max(0, popupSelection_ - 1);
		break;
	case VK_DOWN:
		popupSelection_ = std::min(count - 1, popupSelection_ + 1);
		break;
	case VK_HOME:
		popupSelection_ = 0;
		break;
	case VK_END:
		popupSelection_ = count - 1;
		break;
	case VK_RETURN:
	case ' ':
		ApplyPopupSelection();
		ClosePopup();
		return;
	case VK_ESCAPE:
		ClosePopup();
		return;
	default:
		return;
	}

	const int visible = (std::min)(count, 8);
	if (popupSelection_ < popupScroll_)
		popupScroll_ = popupSelection_;
	else if (popupSelection_ >= popupScroll_ + visible)
		popupScroll_ = popupSelection_ - visible + 1;
}

void App::HandleButton(int id, const D2D1_RECT_F& rect)
{
	switch (id)
	{
	case AppUi::BtnTabView:
		settingsTab_ = 6;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnTabInput:
		settingsTab_ = 7;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnTabProfile:
		settingsTab_ = 0;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnTabAimbot:
		settingsTab_ = 1;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnTabModel:
		settingsTab_ = 2;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnTabPads:
		settingsTab_ = 3;
		sliderDrag_ = -1;
		ClosePopup();
		padListTimer_ = 0.0f;
		break;
	case AppUi::BtnTabDetect:
		settingsTab_ = 4;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnTabAimPlus:
		settingsTab_ = 5;
		sliderDrag_ = -1;
		ClosePopup();
		break;
	case AppUi::BtnToggleCrop:
		profile_.aim.cropToModel = !profile_.aim.cropToModel;
		SaveSettingsNow();
		SetToast(profile_.aim.cropToModel ? L"Centred crop on" : L"Centred crop off", 1.5f);
		break;
	case AppUi::BtnToggleFovShape:
		profile_.aim.squareFov = !profile_.aim.squareFov;
		SaveSettingsNow();
		SetToast(profile_.aim.squareFov ? L"FOV: square" : L"FOV: circle", 1.5f);
		break;
	case AppUi::BtnInvertLeftY:
		profile_.invertLeftY = !profile_.invertLeftY;
		transformer_.SetProfile(profile_);
		SaveSettingsNow();
		break;
	case AppUi::BtnInvertRightY:
		profile_.invertRightY = !profile_.invertRightY;
		transformer_.SetProfile(profile_);
		SaveSettingsNow();
		break;
	case AppUi::BtnStickToDpad:
		profile_.stickToDpad = !profile_.stickToDpad;
		transformer_.SetProfile(profile_);
		SaveSettingsNow();
		break;
	case AppUi::BtnPauseProfile:
		suspended_ = !suspended_;
		SetToast(suspended_ ? L"Profile paused - raw passthrough" : L"Profile active", 2.0f);
		break;
	case AppUi::BtnRequireHold:		profile_.aim.requireHold = !profile_.aim.requireHold;
		if (profile_.aim.requireHold && profile_.aim.holdButton == 0)
			profile_.aim.holdButton = XINPUT_GAMEPAD_RIGHT_THUMB;
		aim_.SetSettings(profile_.aim);
		SaveSettingsNow();
		SetToast(profile_.aim.requireHold
			? L"Aim only while " + HoldButtonName(profile_.aim.holdButton)
			: L"Aim always active", 2.0f);
		break;
	case AppUi::BtnSelectClosest:
		profile_.aim.selectClosest = !profile_.aim.selectClosest;
		aim_.SetSettings(profile_.aim);
		SaveSettingsNow();
		SetToast(profile_.aim.selectClosest ? L"Targeting: closest to centre" : L"Targeting: highest score",
			1.5f);
		break;
	case AppUi::BtnStickyEnabled:
		profile_.aim.stickyEnabled = !profile_.aim.stickyEnabled;
		aim_.SetSettings(profile_.aim);
		SaveSettingsNow();
		SetToast(profile_.aim.stickyEnabled ? L"Extra sticky target control on"
			: L"Extra sticky target control off", 1.5f);
		break;
	case AppUi::BtnStickyShootOnly:
		profile_.aim.stickyShootOnly = !profile_.aim.stickyShootOnly;
		aim_.SetSettings(profile_.aim);
		SaveSettingsNow();
		SetToast(profile_.aim.stickyShootOnly ? L"Sticky: only while fire (RT) held"
			: L"Sticky: always while on target", 1.5f);
		break;
	case AppUi::BtnSaveConfig:
		SaveConfigDialog();
		break;
	case AppUi::BtnLoadConfig:
		LoadConfigDialog();
		break;
	case AppUi::BtnAimEnabled:
		SetAimEnabled(!profile_.aim.enabled);
		break;
	case AppUi::BtnClassPick:
		OpenPopup(AppUi::PopupClass, rect);
		break;
	case AppUi::BtnKeyPick:
		OpenPopup(AppUi::PopupAimKey, rect);
		break;
	case AppUi::BtnLoadDisk:
		BrowseForModel();
		break;
	case AppUi::BtnRefreshModels:
		ScanModels();
		SetToast(L"models folder refreshed", 1.5f);
		break;
		default:
		if (id >= AppUi::BtnMergePadBase && id < AppUi::BtnHideDeviceBase)
		{
			const int slot = id - AppUi::BtnMergePadBase - 1;

			if (slot < 0)
			{
				profile_.mergeSlots.clear();
				xinput_.SetEnabledSlots(profile_.mergeSlots);
				SaveSettingsNow();
				SetToast(L"Merge: all connected pads", 2.0f);
			}
			else
			{
				auto found = std::find(profile_.mergeSlots.begin(), profile_.mergeSlots.end(), slot);
				const bool enabling = found == profile_.mergeSlots.end();
				if (enabling)
					profile_.mergeSlots.push_back(slot);
				else
					profile_.mergeSlots.erase(found);

				xinput_.SetEnabledSlots(profile_.mergeSlots);
				SaveSettingsNow();
				SetToast(enabling ? Fmt(L"Pad %d merged in", slot + 1) : Fmt(L"Pad %d removed", slot + 1), 2.0f);
			}
			break;
		}
		else if (id >= AppUi::BtnHideDeviceBase
			&& id - AppUi::BtnHideDeviceBase < static_cast<int>(padDevices_.size()))
		{
			const PadDeviceRow& device = padDevices_[id - AppUi::BtnHideDeviceBase];
			std::wstring error;
			if (padIsolation_.SetDeviceHidden(device.path, device.baseContainerPath, !device.hidden, error))
			{
				padListTimer_ = 0.0f;
				SetToast(device.name + (device.hidden ? L": shown" : L": hidden"), 2.0f);
			}
			else
			{
				SetToast(error, 3.0f);
			}
		}
		else if (id >= AppUi::BtnModelRowBase && id < AppUi::BtnModelRowBase + static_cast<int>(models_.size()))
		{
			LoadModel(models_[id - AppUi::BtnModelRowBase].path);
		}
		else if (id >= AppUi::BtnChipBase)
		{
			const int classId = id - AppUi::BtnChipBase;
			profile_.aim.targetClass = profile_.aim.targetClass == classId ? -1 : classId;
			aim_.SetSettings(profile_.aim);
			SaveSettingsNow();
			SetToast(L"Lock target: " + ClassLabel(profile_.aim.targetClass), 2.0f);
		}
		break;
	}
}

void App::DrawPopup(ui::Painter& p)
{
	popupRows_.clear();

	const float clientWidth = logicalWidth_;
	const float clientHeight = logicalHeight_;

	const float cardWidth = 300.0f;
	const float rowHeight = 30.0f;
	const int visibleRows = (std::min)(static_cast<int>(popupChoices_.size()), 8);
	const float cardHeight = 46.0f + visibleRows * rowHeight + 30.0f;

	float left = popupAnchor_.left;
	float top = popupAnchor_.bottom + 6.0f;
	if (top + cardHeight > clientHeight - kFooterHeight)
		top = popupAnchor_.top - cardHeight - 6.0f;
	left = std::clamp(left, kPad, clientWidth - kPad - cardWidth);
	top = std::clamp(top, kHeaderHeight + 8.0f, clientHeight - kFooterHeight - cardHeight - 8.0f);

	const D2D1_RECT_F card = D2D1::RectF(left, top, left + cardWidth, top + cardHeight);
	popupCard_ = card;

	p.FillRect(D2D1::RectF(0.0f, 0.0f, clientWidth, clientHeight), ui::Ink::Scrim);
	p.Panel(card, 12.0f, ui::Ink::Panel, ui::Ink::StrokeStrong);

	const std::wstring title = popupKind_ == AppUi::PopupClass ? L"LOCK ONTO CLASS" : L"AIM WHILE HOLDING";
	p.TextAt(title, card.left + 24.0f, top + 32.0f, cardWidth - 120.0f, ui::Font::Heading, ui::Ink::Accent);
	p.TextRight(L"Esc close", card.right - 24.0f, top + 32.0f, 90.0f, ui::Font::Small, ui::Ink::Muted);

	const int maxScroll = (std::max)(0, static_cast<int>(popupChoices_.size()) - visibleRows);
	popupScroll_ = std::clamp(popupScroll_, 0, maxScroll);

	const float listTop = top + 46.0f;
	for (int row = 0; row < visibleRows; ++row)
	{
		const int index = popupScroll_ + row;
		if (index >= static_cast<int>(popupChoices_.size()))
			break;

		const D2D1_RECT_F rowRect = D2D1::RectF(card.left + 16.0f, listTop + row * rowHeight,
			card.right - 16.0f, listTop + (row + 1) * rowHeight - 5.0f);

		const bool selected = index == popupSelection_;
		p.FillRound(rowRect, 7.0f, selected ? ui::Ink::AccentSoft : ui::Ink::PanelAlt);
		if (selected)
			p.StrokeRound(rowRect, 7.0f, ui::Ink::Accent, 1.0f);

		p.TextAt(popupChoices_[index], rowRect.left + 12.0f,
			(rowRect.top + rowRect.bottom) * 0.5f, rowRect.right - rowRect.left - 60.0f,
			ui::Font::Small, selected ? ui::Ink::Accent : ui::Ink::Text);

		if (selected)
			p.TextRight(L"OK", rowRect.right - 12.0f, (rowRect.top + rowRect.bottom) * 0.5f,
				40.0f, ui::Font::Mono, ui::Ink::Accent);

		popupRows_.emplace_back(rowRect, index);
	}

	p.Line(card.left + 16.0f, card.bottom - 26.0f, card.right - 16.0f, card.bottom - 26.0f,
		ui::Ink::Stroke);
	p.TextAt(L"Up/Down select   Enter apply   Esc close", card.left + 16.0f, card.bottom - 13.0f,
		cardWidth - 48.0f, ui::Font::Small, ui::Ink::Muted);
}

LRESULT CALLBACK App::WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	App* self = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));

	if (message == WM_NCCREATE)
	{
		auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
		self = static_cast<App*>(create->lpCreateParams);
		SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));

		if (self != nullptr)
			self->window_ = window;
	}

	if (self != nullptr)
		return self->HandleMessage(window, message, wParam, lParam);

	return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT App::HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_SIZE:
	{
		if (dx_.Device() != nullptr && wParam != SIZE_MINIMIZED)
		{
			std::wstring error;
			if (!dx_.Resize(LOWORD(lParam), HIWORD(lParam), error))
				util::Log(L"Resize failed: %ls", error.c_str());
		}
		return 0;
	}

	case WM_ERASEBKGND:
		return 1;

	case WM_PAINT:
		ValidateRect(window, nullptr);
		return 0;

	case WM_GETMINMAXINFO:
	{
		auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
		info->ptMinTrackSize.x = 1100;
		info->ptMinTrackSize.y = 700;
		return 0;
	}

	case WM_HOTKEY:
		if (wParam == 1)
		{
			suspended_ = !suspended_;
			SetToast(suspended_ ? L"Profile paused - raw passthrough" : L"Profile active", 2.0f);
		}
		else if (wParam == 2)
		{
			if (pickerOpen_)
				ClosePicker();
			else
				OpenPicker();
		}
		return 0;

	case WM_KEYDOWN:
		if (pickerOpen_)
		{
			HandlePickerKey(wParam);
			return 0;
		}

		if (popupOpen_)
		{
			HandlePopupKey(wParam);
			return 0;
		}

		if (wParam == VK_F8)
		{
			suspended_ = !suspended_;
			SetToast(suspended_ ? L"Profile paused - raw passthrough" : L"Profile active", 2.0f);
			return 0;
		}

		if (wParam == VK_F10)
		{
			OpenPicker();
			return 0;
		}

		if (wParam == '1')
		{
			settingsTab_ = 0;
			sliderDrag_ = -1;
		}
		else if (wParam == '2')
		{
			settingsTab_ = 1;
			sliderDrag_ = -1;
		}
		else if (wParam == '3')
		{
			settingsTab_ = 2;
			sliderDrag_ = -1;
		}
		else if (wParam == '4')
		{
			settingsTab_ = 3;
			sliderDrag_ = -1;
			padListTimer_ = 0.0f;
		}
		else if (wParam == '5')
		{
			settingsTab_ = 4;
			sliderDrag_ = -1;
		}
		break;

	case WM_MOUSEMOVE:
	{
		const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
		mouseX_ = static_cast<float>(point.x) / uiScale_;
		mouseY_ = static_cast<float>(point.y) / uiScale_;

		if (pickerOpen_)
		{
			pickerHover_ = -1;

			for (const auto& row : pickerRows_)
			{
				if (Contains(row.first, point))
				{
					pickerHover_ = row.second;
					break;
				}
			}
			return 0;
		}

		if (menuReady_ && !popupOpen_ &&
			menu_.HandleMessage(window, message, wParam, lParam))
			return 0;

		if (sliderDrag_ >= 0 && sliderDrag_ < static_cast<int>(sliders_.size()))
		{
			const Slider& slider = sliders_[sliderDrag_];
			const float span = (std::max)(1.0f, slider.track.right - slider.track.left);
			const float fraction = std::clamp((point.x - slider.track.left) / span, 0.0f, 1.0f);
			SyncSliderValue(slider.id, slider.minV + fraction * (slider.maxV - slider.minV));
		}
		return 0;
	}

	case WM_LBUTTONDOWN:
	{
		POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
		point.x = static_cast<LONG>(point.x / uiScale_);
		point.y = static_cast<LONG>(point.y / uiScale_);

		if (pickerOpen_)
		{
			for (const auto& row : pickerRows_)
			{
				if (Contains(row.first, point))
				{
					AttachTarget(windows_[row.second]);
					return 0;
				}
			}
			return 0;
		}

		if (popupOpen_)
		{
			for (const auto& row : popupRows_)
			{
				if (Contains(row.first, point))
				{
					popupSelection_ = row.second;
					ApplyPopupSelection();
					ClosePopup();
					return 0;
				}
			}

			if (!Contains(popupCard_, point))
				ClosePopup();
			return 0;
		}

		if (menuReady_ && menu_.HandleMessage(window, message, wParam, lParam))
		{
			// Slider drags keep receiving mouse moves through the window.
			SetCapture(window);
			return 0;
		}

		for (int i = static_cast<int>(sliders_.size()) - 1; i >= 0; --i)
		{
			if (Contains(sliders_[i].track, point))
			{
				sliderDrag_ = i;
				SetCapture(window);
				return 0;
			}
		}

		for (const auto& hit : buttonHits_)
		{
			if (Contains(hit.first, point))
			{
				HandleButton(hit.second, hit.first);
				return 0;
			}
		}
		return 0;
	}

	case WM_LBUTTONUP:
	{
		if (sliderDrag_ >= 0)
		{
			sliderDrag_ = -1;
			if (GetCapture() == window)
				ReleaseCapture();
			SaveSettingsNow();
			return 0;
		}

		if (menuReady_)
		{
			if (GetCapture() == window)
				ReleaseCapture();
			menu_.HandleMessage(window, message, wParam, lParam);
			SaveSettingsNow();
		}
		return 0;
	}

	case WM_MOUSEWHEEL:
	{
		const int delta = GET_WHEEL_DELTA_WPARAM(wParam);

		if (popupOpen_)
		{
			const int maxScroll = (std::max)(0, static_cast<int>(popupChoices_.size()) - 8);
			popupScroll_ = std::clamp(popupScroll_ + (delta > 0 ? -1 : 1), 0, maxScroll);
			return 0;
		}

		if (pickerOpen_)
		{
			MoveSelection(delta > 0 ? -3 : 3);
			return 0;
		}

		if (menuReady_ && menu_.HandleMessage(window, message, wParam, lParam))
			return 0;

		POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
		ScreenToClient(window, &point);
		point.x = static_cast<LONG>(point.x / uiScale_);
		point.y = static_cast<LONG>(point.y / uiScale_);

		RECT client{};
		GetClientRect(window, &client);

		const float menuTop = kHeaderHeight + kPad + 10.0f;
		const float menuBottom = logicalHeight_ - kFooterHeight - kPad - 10.0f;
		if (point.y >= menuTop && point.y <= menuBottom)
		{
			const float visible = menuBottom - menuTop;
			const float maxScroll = (std::max)(0.0f, settingsContentHeight_ - visible);
			settingsScroll_ -= (delta / 120.0f) * 44.0f;
			settingsScroll_ = std::clamp(settingsScroll_, 0.0f, maxScroll);
		}
		return 0;
	}

	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;

	default:
		break;
	}

	return DefWindowProcW(window, message, wParam, lParam);
}
