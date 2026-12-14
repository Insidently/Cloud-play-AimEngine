#include "ui/Menu.h"

#include "input/Profile.h"
#include "util/Log.h"

#include <Application.hpp>
#include <Drawing/Direct3D11/Direct3D11Renderer.hpp>
#include <Drawing/FreeTypeFont.hpp>
#include <Drawing/Style.hpp>
#include <Controls/Button.hpp>
#include <Controls/CheckBox.hpp>
#include <Controls/ColorButton.hpp>
#include <Controls/ColorPicker.hpp>
#include <Controls/ListBox.hpp>
#include <Controls/ComboBox.hpp>
#include <Controls/Form.hpp>
#include <Controls/GroupBox.hpp>
#include <Controls/Label.hpp>
#include <Controls/ProgressBar.hpp>
#include <Controls/TabControl.hpp>
#include <Controls/TabPage.hpp>
#include <Controls/TrackBar.hpp>
#include <Event/KeyboardMessage.hpp>
#include <Event/MouseMessage.hpp>

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

using namespace OSHGui;

namespace ui {

namespace {

// DEADCELL menu metrics: narrow group boxes, Verdana 7px, 18px check rows and
// a 160px trackbar, exactly like their c_checkbox / c_slider helpers.
constexpr float kGroupWidth = 196.0f;
constexpr float kGroupHeight = 392.0f;
constexpr float kGroupGap = 6.0f;
constexpr float kGroupTop = 4.0f;
constexpr float kContentX = 9.0f;
constexpr float kContentWidth = kGroupWidth - 18.0f;
constexpr float kRowCheck = 18.0f;
constexpr float kRowSlider = 18.0f;
constexpr float kRowCombo = 34.0f;
constexpr float kRowText = 14.0f;
constexpr float kRowButton = 18.0f;

constexpr int kInputTab = 0;
constexpr int kProfileTab = 1;
constexpr int kAimbotTab = 2;
constexpr int kDetectTab = 3;
constexpr int kTuneTab = 4;
constexpr int kModelTab = 5;
constexpr int kPadsTab = 6;

std::string Narrow(const std::wstring& text)
{
	std::string result;
	result.reserve(text.size());
	for (wchar_t c : text)
		result.push_back(c >= 32 && c < 127 ? static_cast<char>(c) : '?');
	return result;
}

// Status labels sit in a narrow column, so long window/model names are cut.
std::string Short(const std::wstring& text, size_t maxLength = 26)
{
	std::string narrow = Narrow(text);
	if (narrow.size() > maxLength)
		narrow = narrow.substr(0, maxLength - 3) + "...";
	return narrow;
}

std::string Format(const char* format, ...)
{
	char buffer[512];
	va_list args;
	va_start(args, format);
	vsnprintf(buffer, sizeof(buffer), format, args);
	va_end(args);
	return buffer;
}

struct HoldButtonEntry
{
	const char* name;
	uint32_t mask;
};

// The combo popup is clipped to the window, so the first entries are the ones
// that are always reachable: keep the D-pad binds at the top of the list.
const HoldButtonEntry kHoldButtons[] = {
	{ "D-pad up", XINPUT_GAMEPAD_DPAD_UP },
	{ "D-pad down", XINPUT_GAMEPAD_DPAD_DOWN },
	{ "D-pad left", XINPUT_GAMEPAD_DPAD_LEFT },
	{ "D-pad right", XINPUT_GAMEPAD_DPAD_RIGHT },
	{ "Right stick (RS)", XINPUT_GAMEPAD_RIGHT_THUMB },
	{ "Left stick (LS)", XINPUT_GAMEPAD_LEFT_THUMB },
	{ "Right shoulder (RB)", XINPUT_GAMEPAD_RIGHT_SHOULDER },
	{ "Left shoulder (LB)", XINPUT_GAMEPAD_LEFT_SHOULDER },
	{ "Left trigger (LT)", input::kMaskLeftTrigger },
	{ "Right trigger (RT)", input::kMaskRightTrigger },
	{ "A", XINPUT_GAMEPAD_A },
	{ "B", XINPUT_GAMEPAD_B },
	{ "X", XINPUT_GAMEPAD_X },
	{ "Y", XINPUT_GAMEPAD_Y },
};

}

Menu::Menu() = default;

Menu::~Menu()
{
	Shutdown();
}

bool Menu::Init(ID3D11Device* device, ID3D11DeviceContext* context, std::wstring& error)
{
	if (built_)
		return true;

	if (device == nullptr || context == nullptr)
	{
		error = L"OSH GUI needs a Direct3D 11 device";
		return false;
	}

	const wchar_t* stage = L"renderer";
	try
	{
		Application::Initialize(std::make_unique<Drawing::Direct3D11Renderer>(device, context));

		// Verdana is what the DEADCELL menu is designed around.
		stage = L"font";
		fontRegular_ = std::make_shared<Drawing::FreeTypeFont>("C:\\Windows\\Fonts\\verdana.ttf", 7.0f, true);
		fontBold_ = std::make_shared<Drawing::FreeTypeFont>("C:\\Windows\\Fonts\\verdanab.ttf", 7.0f, true);
		Application::Instance().SetDefaultFont(fontRegular_);

		stage = L"theme";
		ApplyTheme();
		Application::Instance().SetCursorEnabled(false);
		Application::Instance().Enable();

		stage = L"form";
		Build();
	}
	catch (const std::exception& exception)
	{
		util::Log(L"[oshgui] %ls stage failed: %hs", stage, exception.what());
		error = std::wstring(L"OSH GUI ") + stage + L" stage failed";
		return false;
	}
	catch (...)
	{
		util::Log(L"[oshgui] %ls stage failed: unknown exception", stage);
		error = std::wstring(L"OSH GUI ") + stage + L" stage failed";
		return false;
	}

	built_ = true;
	util::Log(L"[oshgui] menu built");
	return true;
}

void Menu::Shutdown()
{
	if (form_ != nullptr)
	{
		form_->SetVisible(false);
		form_ = nullptr;
	}

	for (auto& page : pages_)
		page = nullptr;

	tabs_ = nullptr;
	captureLabel_ = nullptr;
	padLabel_ = nullptr;
	modelLabel_ = nullptr;
	modelInfoLabel_ = nullptr;
	aimLabel_ = nullptr;
	hidHideLabel_ = nullptr;
	previewLabel_ = nullptr;
	modelList_ = nullptr;
	colorButton_ = nullptr;
	mergeCombo_ = nullptr;
	classCombo_ = nullptr;
	holdCombo_ = nullptr;

	for (int i = 0; i < 6; ++i)
		axisBars_[i] = nullptr;

	for (auto& column : columns_)
		column = Column{};

	built_ = false;
}

void Menu::ApplyTheme()
{
	// The vendored OSHGui fork already draws the DEADCELL skin (dark form,
	// group boxes, trackbars); overriding the style is what made it blue.
	// Only the accent colour is ours to set, and the form line, check boxes
	// and slider fills all read it back from here.
	Application::Instance().SetPrimaryColor(Drawing::Color(accent_));
}

void Menu::ApplyAccent(unsigned argb)
{
	accent_ = argb;
	Application::Instance().SetPrimaryColor(Drawing::Color(argb));

	if (callbacks_.accentChanged)
		callbacks_.accentChanged(argb);

	// Every control caches its geometry, so each one has to be told to rebuild
	// before the new colour shows up.
	if (form_ != nullptr)
	{
		for (auto it = form_->GetPostOrderEnumerator(); it(); ++it)
			(*it)->Invalidate();
	}

	Application::Instance().GetRenderSurface().Invalidate();
}

void Menu::Build()
{
	using Drawing::Color;
	using Drawing::PointI;
	using Drawing::SizeI;

	form_ = new Form();
	form_->SetText("ASSISTANCE");
	form_->SetSize(SizeI(620, 470));
	form_->SetLocation(PointI(0, 0));
	form_->GetFormClosingEvent() += FormClosingEventHandler(
		[](Control*, bool& canClose) { canClose = false; });

	tabs_ = new TabControl();
	tabs_->SetFont(fontRegular_);
	tabs_->SetButtonWidth(88);
	tabs_->SetBackColor(Color::FromRGB(32, 32, 38));
	tabs_->SetSize(SizeI(598, 436));
	tabs_->SetLocation(PointI(6, 6));
	form_->AddControl(tabs_);

	static const char* kTabNames[7] = { "Input", "Profile", "Aimbot", "Detection",
		"Tuning", "Model", "Pads" };

	for (int i = 0; i < 7; ++i)
	{
		pages_[i] = new TabPage();
		pages_[i]->SetText(kTabNames[i]);
		pages_[i]->SetBorder(false);
		pages_[i]->SetBackColor(Color::FromRGB(32, 32, 38));
		tabs_->AddTabPage(pages_[i]);
	}

	Application::Instance().Run(std::shared_ptr<Form>(form_));

	if (profile_ == nullptr)
		return;

	input::Profile* profile = profile_;
	input::AimSettings& aim = profile_->aim;

	// ---------------------------------------------------------------- INPUT
	{
		auto* page = pages_[kInputTab];
		ResetColumns();

		BeginColumn(page, 0, "STATUS");
		captureLabel_ = AddText(0, "capture: none");
		padLabel_ = AddText(0, "pad: -");
		modelLabel_ = AddText(0, "model: none");
		aimLabel_ = AddText(0, "aim: idle");
		AddText(0, " ");
		AddButton(0, "POP OUT PREVIEW", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.togglePreview)
					callbacks_.togglePreview();
			});
		previewLabel_ = AddText(0, "preview: inline");

		BeginColumn(page, 1, "LIVE INPUT");
		static const char* kAxisNames[6] = { "Left X", "Left Y", "Right X", "Right Y",
			"LT", "RT" };

		for (int i = 0; i < 6; ++i)
		{
			auto* label = new Label();
			label->SetText(kAxisNames[i]);
			label->SetForeColor(Color::FromARGB(255, 201, 201, 201));
			label->SetFont(fontRegular_);
			label->SetLocation(PointI(static_cast<int>(kContentX), static_cast<int>(columns_[1].y)));
			columns_[1].group->AddControl(label);

			columns_[1].y += kRowText;

			auto* bar = new ProgressBar();
			bar->SetMin(-32767);
			bar->SetMax(32767);
			bar->SetValue(0);
			bar->SetSize(SizeI(static_cast<int>(kContentWidth), 8));
			bar->SetLocation(PointI(static_cast<int>(kContentX), static_cast<int>(columns_[1].y)));
			columns_[1].group->AddControl(bar);
			axisBars_[i] = bar;

			columns_[1].y += 14.0f;
		}
	}

	// -------------------------------------------------------------- PROFILE
	{
		auto* page = pages_[kProfileTab];
		ResetColumns();

		BeginColumn(page, 0, "MOVEMENT");
		AddSlider(0, "Inner deadzone", 0.0f, 90.0f, &profile->innerDeadzone, 100.0f, 0, "%");
		AddSlider(0, "Outer deadzone", 50.0f, 100.0f, &profile->outerDeadzone, 100.0f, 0, "%");
		AddSlider(0, "Response curve", 0.2f, 3.0f, &profile->curve, 1.0f, 2, "");
		AddSlider(0, "Sensitivity", 0.1f, 3.0f, &profile->sensitivity, 1.0f, 2, "x");
		AddSlider(0, "Trigger threshold", 0.0f, 50.0f, &profile->triggerThreshold, 100.0f, 0, "%");
		AddSlider(0, "Turbo rate", 1.0f, 30.0f, &profile->turboHz, 1.0f, 0, "hz");

		BeginColumn(page, 1, "OPTIONS");
		AddCheck(1, "Invert left Y", &profile->invertLeftY);
		AddCheck(1, "Invert right Y", &profile->invertRightY);
		AddCheck(1, "Stick to D-pad", &profile->stickToDpad);
		AddCheck(1, "Hide physical pads", &profile->hidePhysicalPads);

		columns_[1].y += 4.0f;
		AddButton(1, "Save config", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.saveConfig)
					callbacks_.saveConfig();
			});
		AddButton(1, "Load config", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.loadConfig)
					callbacks_.loadConfig();
			});
		hidHideLabel_ = AddText(1, "HidHide: unknown");

		// Menu accent picker, kept at the bottom of the column so the expanded
		// picker has room and never covers the buttons above it.
		columns_[1].y += 10.0f;
		const float colorRow = columns_[1].y;
		AddText(1, "Menu colour");
		colorButton_ = new ColorButton();
		colorButton_->SetColor(Drawing::Color(accent_));
		colorButton_->SetLocation(Drawing::PointI(
			static_cast<int>(kContentX + kContentWidth - 18.0f), static_cast<int>(colorRow)));
		columns_[1].group->AddControl(colorButton_);
		colorButton_->GetColorChangedEvent() += ColorChangedEventHandler(
			[this](Control*, const Drawing::Color& color)
			{
				ApplyAccent(color.GetARGB());
			});
	}

	// --------------------------------------------------------------- AIMBOT
	{
		auto* page = pages_[kAimbotTab];
		ResetColumns();

		// The degree slider mirrors the pixel radius the overlay and detection
		// region use, so both stay in step.
		aim.SyncDegreesFromFov();

		BeginColumn(page, 0, "AIM");
		AddCheck(0, "Enabled", &aim.enabled);
		AddSliderD(0, "FOV", 5.0f, 180.0f, &aim.amm.fovDeg, 1.0f, 0, "deg", [this]
			{
				if (profile_ != nullptr)
					profile_->aim.SyncFovFromDegrees();
			});
		AddSliderD(0, "Sensitivity", 1.0f, 100.0f, &aim.amm.sensitivity, 1.0f, 0, "");
		AddSliderD(0, "Y scale", 10.0f, 200.0f, &aim.amm.yScalePercent, 1.0f, 0, "%");
		AddSliderD(0, "Smoothing", 1.0f, 200.0f, &aim.amm.smoothingMs, 1.0f, 0, "ms");
		AddSliderD(0, "Apply time", 1.0f, 200.0f, &aim.amm.applyTimeMs, 1.0f, 0, "ms");
		AddSliderD(0, "Boost", 100.0f, 300.0f, &aim.amm.boost, 100.0f, 2, "x");
		AddSliderD(0, "Reverse deadzone", 0.0f, 100.0f, &aim.amm.reverseDzPercent, 1.0f, 0, "%");

		BeginColumn(page, 1, "LIMITS");
		AddSliderD(1, "Max X", 5.0f, 100.0f, &aim.amm.maxXPercent, 1.0f, 0, "%");
		AddSliderD(1, "Max Y", 5.0f, 100.0f, &aim.amm.maxYPercent, 1.0f, 0, "%");
		AddSliderInt(1, "Max X counts", 10.0f, 32000.0f, &aim.amm.maxXCounts, 0, "");
		AddSliderInt(1, "Max Y counts", 10.0f, 32000.0f, &aim.amm.maxYCounts, 0, "");
		AddSliderD(1, "Freedom", 0.0f, 100.0f, &aim.amm.freedomPercent, 1.0f, 0, "%");
		AddSliderD(1, "Prediction", 0.0f, 150.0f, &aim.amm.predictionTimeMs, 1.0f, 0, "ms");
		AddSliderD(1, "Prediction smooth", 0.0f, 200.0f, &aim.amm.predictionSmoothingMs, 1.0f, 0, "ms");
		AddSliderD(1, "Latency", 0.0f, 150.0f, &aim.amm.latencyMs, 1.0f, 0, "ms");
		AddSliderD(1, "Output deadzone", 0.0f, 50.0f, &aim.amm.outputDeadzone, 1.0f, 0, "%");
		AddSliderD(1, "Takeover", 100.0f, 300.0f, &aim.amm.takeoverPercent, 1.0f, 0, "%");
		AddSliderD(1, "Target interval", 0.0f, 5000.0f, &aim.amm.targetProcessIntervalUs, 1.0f, 0, "us");

		BeginColumn(page, 2, "FOCUS & TARGET");
		AddSliderD(2, "Focus lock", 0.0f, 600.0f, &aim.amm.focusLockMs, 1.0f, 0, "ms");
		AddSliderD(2, "Focus reacquire", 0.0f, 800.0f, &aim.amm.focusReacquireMs, 1.0f, 0, "ms");
		AddSliderD(2, "Focus strictness", 0.0f, 100.0f, &aim.amm.focusStrictnessPercent, 1.0f, 0, "%");
		AddSlider(2, "Aim point X", 0.0f, 100.0f, &aim.aimPointX, 100.0f, 0, "%");
		AddSlider(2, "Aim point Y", 0.0f, 100.0f, &aim.aimPointY, 100.0f, 0, "%");
		AddSlider(2, "Min confidence", 5.0f, 95.0f, &aim.minConfidence, 100.0f, 0, "%");
		AddCheck(2, "Closest to centre", &aim.selectClosest);
		AddCheck(2, "Hold to aim", &aim.requireHold);

		AddText(2, "Aim while");
		holdCombo_ = new ComboBox();
		holdCombo_->SetFont(fontRegular_);
		holdCombo_->SetSize(SizeI(150, 20));
		holdCombo_->SetLocation(PointI(static_cast<int>(kContentX + (kContentWidth - 150.0f) * 0.5f),
			static_cast<int>(columns_[2].y)));
		holdCombo_->AddItem("Always");
		for (const auto& entry : kHoldButtons)
			holdCombo_->AddItem(entry.name);

		int holdIndex = 0;
		for (int i = 0; i < static_cast<int>(std::size(kHoldButtons)); ++i)
		{
			if (kHoldButtons[i].mask == aim.holdButton)
			{
				holdIndex = i + 1;
				break;
			}
		}
		holdCombo_->SetSelectedIndex(aim.requireHold ? holdIndex : 0);
		columns_[2].group->AddControl(holdCombo_);
		holdCombo_->GetSelectedIndexChangedEvent() += SelectedIndexChangedEventHandler(
			[this](Control* control)
			{
				if (updating_ || profile_ == nullptr)
					return;

				const int index = static_cast<ComboBox*>(control)->GetSelectedIndex();
				if (index <= 0)
				{
					profile_->aim.requireHold = false;
				}
				else
				{
					profile_->aim.requireHold = true;
					profile_->aim.holdButton = kHoldButtons[index - 1].mask;
				}
				MarkChanged();
			});
		syncers_.push_back([this]
		{
			if (holdCombo_ == nullptr || profile_ == nullptr)
				return;

			int index = 0;
			if (profile_->aim.requireHold)
			{
				for (int i = 0; i < static_cast<int>(std::size(kHoldButtons)); ++i)
				{
					if (kHoldButtons[i].mask == profile_->aim.holdButton)
					{
						index = i + 1;
						break;
					}
				}
			}
			holdCombo_->SetSelectedIndex(index);
		});
		columns_[2].y += kRowCombo;

		AddText(2, "Target class");
		classCombo_ = new ComboBox();
		classCombo_->SetFont(fontRegular_);
		classCombo_->SetSize(SizeI(150, 20));
		classCombo_->SetLocation(PointI(static_cast<int>(kContentX + (kContentWidth - 150.0f) * 0.5f),
			static_cast<int>(columns_[2].y)));
		classCombo_->AddItem("Any class");
		classCombo_->SetSelectedIndex(0);
		columns_[2].group->AddControl(classCombo_);
		classCombo_->GetSelectedIndexChangedEvent() += SelectedIndexChangedEventHandler(
			[this](Control* control)
			{
				if (updating_ || profile_ == nullptr)
					return;

				const int index = static_cast<ComboBox*>(control)->GetSelectedIndex();
				profile_->aim.targetClass = index <= 0 ? -1 : index - 1;
				MarkChanged();
			});
		syncers_.push_back([this]
		{
			if (classCombo_ == nullptr || profile_ == nullptr)
				return;

			const int wanted = profile_->aim.targetClass < 0 ? 0 : profile_->aim.targetClass + 1;
			if (wanted >= 0 && wanted < classCombo_->GetItemsCount())
				classCombo_->SetSelectedIndex(wanted);
		});
		columns_[2].y += kRowCombo;

		// Extra sticky target, kept from the previous menu.
		AddCheck(2, "Extra sticky target", &aim.stickyEnabled);
		AddSlider(2, "Sticky strength", 0.0f, 100.0f, &aim.stickyStrength, 1.0f, 0, "%");
		AddSlider(2, "Sticky ramp", 0.0f, 2000.0f, &aim.stickyRampMs, 1.0f, 0, "ms");
		AddSlider(2, "Distance falloff", 0.0f, 100.0f, &aim.stickyDistanceFalloff, 1.0f, 0, "%");
		AddCheck(2, "Only while fire (RT)", &aim.stickyShootOnly);
	}

	// --------------------------------------------------------------- DETECT
	{
		auto* page = pages_[kDetectTab];
		ResetColumns();

		BeginColumn(page, 0, "REGION");
		AddCheck(0, "Centred crop", &aim.cropToModel);
		AddCheck(0, "Square FOV", &aim.squareFov);
		AddSlider(0, "Detect scale", 50.0f, 200.0f, &aim.detectScale, 100.0f, 0, "%");
		AddSlider(0, "Far acquire zoom", 50.0f, 100.0f, &aim.farZoom, 100.0f, 0, "%");
		AddSlider(0, "Night boost", 0.0f, 150.0f, &aim.nightGain, 100.0f, 0, "%");

		BeginColumn(page, 1, "DETECTOR");
		AddSlider(1, "Confidence", 1.0f, 95.0f, &aim.detectConfidence, 100.0f, 0, "%");
		AddSlider(1, "NMS overlap", 1.0f, 95.0f, &aim.nmsIou, 100.0f, 0, "%");
		AddSlider(1, "Detect interval", 0.0f, 250.0f, &aim.detectIntervalMs, 1.0f, 0, "ms");
		AddSlider(1, "Preview width", 200.0f, 720.0f, &aim.previewWidth, 1.0f, 0, "px");
		modelInfoLabel_ = AddText(1, " ");
	}

	// ----------------------------------------------------------------- TUNE
	{
		auto* page = pages_[kTuneTab];
		ResetColumns();

		BeginColumn(page, 0, "RESPONSE");
		AddSlider(0, "Initial boost", 0.0f, 300.0f, &aim.boost, 100.0f, 0, "%");
		AddSliderInt(0, "Boost ticks", 1.0f, 10.0f, &aim.boostTicks, 0, "");
		AddSlider(0, "Max X travel", 10.0f, 100.0f, &aim.maxXPercent, 1.0f, 0, "%");
		AddSlider(0, "Max Y travel", 10.0f, 100.0f, &aim.maxYPercent, 1.0f, 0, "%");
		AddSlider(0, "Output deadzone", 0.0f, 50.0f, &aim.outputDeadzone, 100.0f, 0, "%");
		AddSlider(0, "Extra latency", 0.0f, 150.0f, &aim.latencyMs, 1.0f, 0, "ms");
		AddSlider(0, "Focus reacquire", 0.0f, 800.0f, &aim.focusReacquireMs, 1.0f, 0, "ms");

		BeginColumn(page, 1, "BUBBLE");
		AddSlider(1, "Bubble radius", 0.0f, 400.0f, &aim.bubbleRadius, 1.0f, 0, "px");
		AddSlider(1, "Bubble strength", 0.0f, 100.0f, &aim.bubbleStrength, 100.0f, 0, "%");
		AddText(1, "Sticky lives in the Aimbot tab.");
	}

	// ---------------------------------------------------------------- MODEL
	{
		auto* page = pages_[kModelTab];
		ResetColumns();

		BeginColumn(page, 0, "MODEL");
		modelLabel_ = AddText(0, "model: none");
		modelInfoLabel_ = AddText(0, "no model loaded");
		columns_[0].y += 4.0f;
		AddButton(0, "Load from disk...", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.browseModel)
					callbacks_.browseModel();
			});
		AddButton(0, "Refresh folder", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.refreshPads)
					callbacks_.refreshPads();
			});

		BeginColumn(page, 1, "MODELS");
		// A list box instead of a combo: model file names are long and the
		// combo truncates them to ten characters.
		modelList_ = new ListBox();
		modelList_->SetFont(fontRegular_);
		modelList_->SetAutoScrollEnabled(true);
		modelList_->SetSize(SizeI(static_cast<int>(kContentWidth), 240));
		modelList_->SetLocation(PointI(static_cast<int>(kContentX), static_cast<int>(columns_[1].y)));
		columns_[1].group->AddControl(modelList_);
		modelList_->GetSelectedIndexChangedEvent() += SelectedIndexChangedEventHandler(
			[this](Control* control)
			{
				if (updating_)
					return;

				const int index = static_cast<ListBox*>(control)->GetSelectedIndex();
				if (callbacks_.loadModel)
					callbacks_.loadModel(index);
			});
		columns_[1].y += 248.0f;
		AddText(1, "Labels: <model>.txt");
	}

	// ----------------------------------------------------------------- PADS
	{
		auto* page = pages_[kPadsTab];
		ResetColumns();

		BeginColumn(page, 0, "OUTPUT");
		AddCheck(0, "Hide physical pads", &profile->hidePhysicalPads);
		AddText(0, "Merge input from");
		mergeCombo_ = new ComboBox();
		mergeCombo_->SetFont(fontRegular_);
		mergeCombo_->SetSize(SizeI(150, 20));
		mergeCombo_->SetLocation(PointI(static_cast<int>(kContentX + (kContentWidth - 150.0f) * 0.5f),
			static_cast<int>(columns_[0].y)));
		mergeCombo_->AddItem("All connected pads");
		for (int slot = 0; slot < XUSER_MAX_COUNT; ++slot)
			mergeCombo_->AddItem(Format("Pad %d", slot + 1));
		mergeCombo_->SetSelectedIndex(0);
		columns_[0].group->AddControl(mergeCombo_);
		mergeCombo_->GetSelectedIndexChangedEvent() += SelectedIndexChangedEventHandler(
			[this](Control* control)
			{
				if (updating_ || callbacks_.setMergeSlot == nullptr)
					return;

				callbacks_.setMergeSlot(static_cast<ComboBox*>(control)->GetSelectedIndex() - 1);
			});
		columns_[0].y += kRowCombo;

		AddButton(0, "Refresh devices", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.refreshPads)
					callbacks_.refreshPads();
			});
		hidHideLabel_ = AddText(0, "HidHide: unknown");

		BeginColumn(page, 1, "PREVIEW");
		AddText(1, "Mirror window");
		AddText(1, "Pops out as its own window.");
		columns_[1].y += 4.0f;
		AddButton(1, "Pop out window", static_cast<int>(kContentWidth), [this]
			{
				if (callbacks_.togglePreview)
					callbacks_.togglePreview();
			});
	}
}

void Menu::ResetColumns()
{
	for (auto& column : columns_)
		column = Column{};
}

void Menu::BeginColumn(TabPage* page, int column, const char* title)
{
	if (page == nullptr || column < 0 || column > 2)
		return;

	using Drawing::PointI;
	using Drawing::SizeI;

	auto* group = new GroupBox();
	group->SetFont(fontBold_);
	group->SetText(title);
	group->SetSize(SizeI(static_cast<int>(kGroupWidth), static_cast<int>(kGroupHeight)));
	group->SetLocation(PointI(
		static_cast<int>(2.0f + column * (kGroupWidth + kGroupGap)),
		static_cast<int>(kGroupTop)));
	page->AddControl(group);

	for (int index = 0; index < 7; ++index)
	{
		if (pages_[index] == page)
		{
			pageGroups_[index].push_back(group);
			break;
		}
	}

	columns_[column].group = group;
	columns_[column].x = kContentX;
	columns_[column].y = 8.0f;
	columns_[column].width = kContentWidth;
}

TrackBar* Menu::AddSlider(int column, const char* label, float minValue, float maxValue,
	float* value, float scale, int precision, const char* suffix)
{
	if (columns_[column].group == nullptr || value == nullptr)
		return nullptr;

	auto* trackBar = new TrackBar();
	trackBar->SetFont(fontBold_);
	trackBar->SetBackColor(Application::Instance().GetPrimaryColor());
	trackBar->SetText(label);
	trackBar->SetMinimum(minValue);
	trackBar->SetMaximum(maxValue);
	trackBar->SetPrecision(precision);
	trackBar->SetAppendText(suffix);
	trackBar->SetSize(Drawing::SizeI(160, 18));
	trackBar->SetLocation(Drawing::PointI(
		static_cast<int>(columns_[column].x - 4.0f),
		static_cast<int>(columns_[column].y)));
	columns_[column].group->AddControl(trackBar);

	trackBar->SetValue(std::clamp(*value * scale, minValue, maxValue));

	trackBar->GetValueChangedEvent() += ValueChangedEventHandler(
		[this, value, scale](Control* control)
		{
			*value = static_cast<TrackBar*>(control)->GetValue() / scale;
			MarkChanged();
		});

	syncers_.push_back([trackBar, value, scale, minValue, maxValue]
	{
		trackBar->SetValue(std::clamp(*value * scale, minValue, maxValue));
	});

	columns_[column].y += kRowSlider;
	return trackBar;
}

TrackBar* Menu::AddSliderInt(int column, const char* label, float minValue, float maxValue,
	int* value, int precision, const char* suffix)
{
	if (columns_[column].group == nullptr || value == nullptr)
		return nullptr;

	auto* trackBar = new TrackBar();
	trackBar->SetFont(fontBold_);
	trackBar->SetBackColor(Application::Instance().GetPrimaryColor());
	trackBar->SetText(label);
	trackBar->SetMinimum(minValue);
	trackBar->SetMaximum(maxValue);
	trackBar->SetPrecision(precision);
	trackBar->SetAppendText(suffix);
	trackBar->SetSize(Drawing::SizeI(160, 18));
	trackBar->SetLocation(Drawing::PointI(
		static_cast<int>(columns_[column].x - 4.0f),
		static_cast<int>(columns_[column].y)));
	columns_[column].group->AddControl(trackBar);

	trackBar->SetValue(std::clamp(static_cast<float>(*value), minValue, maxValue));

	trackBar->GetValueChangedEvent() += ValueChangedEventHandler(
		[value](Control* control)
		{
			*value = static_cast<int>(std::lround(static_cast<TrackBar*>(control)->GetValue()));
		});

	syncers_.push_back([trackBar, value]
	{
		trackBar->SetValue(static_cast<float>(*value));
	});

	columns_[column].y += kRowSlider;
	return trackBar;
}

TrackBar* Menu::AddSliderD(int column, const char* label, float minValue, float maxValue,
	double* value, float scale, int precision, const char* suffix, std::function<void()> extra)
{
	if (columns_[column].group == nullptr || value == nullptr)
		return nullptr;

	auto* trackBar = new TrackBar();
	trackBar->SetFont(fontBold_);
	trackBar->SetBackColor(Application::Instance().GetPrimaryColor());
	trackBar->SetText(label);
	trackBar->SetMinimum(minValue);
	trackBar->SetMaximum(maxValue);
	trackBar->SetPrecision(precision);
	trackBar->SetAppendText(suffix);
	trackBar->SetSize(Drawing::SizeI(160, 18));
	trackBar->SetLocation(Drawing::PointI(
		static_cast<int>(columns_[column].x - 4.0f),
		static_cast<int>(columns_[column].y)));
	columns_[column].group->AddControl(trackBar);

	trackBar->SetValue(std::clamp(static_cast<float>(*value * scale), minValue, maxValue));

	trackBar->GetValueChangedEvent() += ValueChangedEventHandler(
		[this, value, scale, extra = std::move(extra)](Control* control)
		{
			*value = static_cast<double>(static_cast<TrackBar*>(control)->GetValue()) / scale;
			if (extra)
				extra();
			MarkChanged();
		});

	syncers_.push_back([trackBar, value, scale, minValue, maxValue]
	{
		trackBar->SetValue(std::clamp(static_cast<float>(*value * scale), minValue, maxValue));
	});

	columns_[column].y += kRowSlider;
	return trackBar;
}

CheckBox* Menu::AddCheck(int column, const char* label, bool* value)
{
	if (columns_[column].group == nullptr || value == nullptr)
		return nullptr;

	auto* checkBox = new CheckBox();
	checkBox->SetFont(fontRegular_);
	checkBox->SetText(label);
	checkBox->SetLocation(Drawing::PointI(static_cast<int>(columns_[column].x),
		static_cast<int>(columns_[column].y)));
	columns_[column].group->AddControl(checkBox);
	checkBox->SetChecked(*value);

	checkBox->GetCheckedChangedEvent() += CheckedChangedEventHandler(
		[this, value](Control* control)
		{
			*value = static_cast<CheckBox*>(control)->GetChecked();
			MarkChanged();
		});

	syncers_.push_back([checkBox, value] { checkBox->SetChecked(*value); });

	columns_[column].y += kRowCheck;
	return checkBox;
}

Button* Menu::AddButton(int column, const char* label, int width, std::function<void()> action)
{
	if (columns_[column].group == nullptr)
		return nullptr;

	auto* button = new Button();
	button->SetFont(fontRegular_);
	button->SetText(label);
	button->SetSize(Drawing::SizeI(width, 16));
	button->SetLocation(Drawing::PointI(static_cast<int>(columns_[column].x),
		static_cast<int>(columns_[column].y)));
	columns_[column].group->AddControl(button);

	button->GetClickEvent() += ClickEventHandler(
		[action = std::move(action)](Control*)
		{
			if (action)
				action();
		});

	columns_[column].y += kRowButton;
	return button;
}

Label* Menu::AddText(int column, const char* text)
{
	if (columns_[column].group == nullptr)
		return nullptr;

	auto* label = new Label();
	label->SetFont(fontRegular_);
	label->SetForeColor(Drawing::Color::FromARGB(255, 201, 201, 201));
	label->SetText(text);
	label->SetLocation(Drawing::PointI(static_cast<int>(columns_[column].x),
		static_cast<int>(columns_[column].y)));
	columns_[column].group->AddControl(label);

	columns_[column].y += kRowText;
	return label;
}

void Menu::MarkChanged()
{
	if (callbacks_.changed)
		callbacks_.changed();
}

void Menu::SetDisplaySize(float width, float height)
{
	if (!Application::HasBeenInitialized())
		return;

	if (std::abs(width - displayWidth_) < 1.0f && std::abs(height - displayHeight_) < 1.0f)
		return;

	displayWidth_ = width;
	displayHeight_ = height;
	Application::Instance().DisplaySizeChanged(Drawing::SizeF(width, height));
}

void Menu::Layout(float x, float y, float width, float height)
{
	if (form_ == nullptr || tabs_ == nullptr)
		return;

	if (width < 460.0f || height < 260.0f)
		return;

	// The form draws a caption above its body, so leave room for it.
	const float formX = x + 6.0f;
	const float formY = y + 10.0f;
	const float formWidth = width - 12.0f;
	const float formHeight = height - 16.0f;

	if (std::abs(formWidth - layoutWidth_) < 1.0f && std::abs(formHeight - layoutHeight_) < 1.0f &&
		std::abs(form_->GetLocation().X - static_cast<int>(formX)) < 1.0f &&
		std::abs(form_->GetLocation().Y - static_cast<int>(formY)) < 1.0f)
		return;

	layoutWidth_ = formWidth;
	layoutHeight_ = formHeight;

	form_->SetLocation(Drawing::PointI(static_cast<int>(formX), static_cast<int>(formY)));
	form_->SetSize(Drawing::SizeI(static_cast<int>(formWidth), static_cast<int>(formHeight)));

	// The form draws its border outside the control rect and keeps a 17px
	// caption, so the tab control has to sit inside those margins.
	tabs_->SetLocation(Drawing::PointI(2, 2));
	tabs_->SetSize(Drawing::SizeI(static_cast<int>(formWidth) - 12,
		static_cast<int>(formHeight) - 29));

	// Tab buttons share the full width; the control centres the strip itself.
	const int tabWidth = static_cast<int>(formWidth) - 12;
	tabs_->SetButtonWidth((std::max)(40, tabWidth / 7));

	// Group boxes share the page width evenly, so a tab with two columns fills
	// the same area as one with three instead of leaving empty space.
	const int pageHeight = tabs_->GetHeight() - 25 - 4;

	for (int index = 0; index < 7; ++index)
	{
		auto& groups = pageGroups_[index];
		if (groups.empty())
			continue;

		const int count = static_cast<int>(groups.size());
		const int margin = 2;
		const int gaps = (count - 1) * static_cast<int>(kGroupGap);
		const int groupWidth = (tabWidth - margin * 2 - gaps) / count;
		const int groupHeight = (std::max)(220, pageHeight);

		for (int i = 0; i < count; ++i)
		{
			groups[i]->SetSize(Drawing::SizeI(groupWidth, groupHeight));
			groups[i]->SetLocation(Drawing::PointI(
				margin + i * (groupWidth + static_cast<int>(kGroupGap)),
				static_cast<int>(kGroupTop)));

			// Stretch the controls that have a width of their own so they use
			// the extra room.
			const int contentWidth = (std::max)(90, groupWidth - 20);
			for (OSHGui::Control* child : groups[i]->GetControls())
			{
				const OSHGui::ControlType type = child->GetType();
				if (type != OSHGui::ControlType::TrackBar && type != OSHGui::ControlType::ComboBox)
					continue;

				child->SetSize(Drawing::SizeI(contentWidth, child->GetHeight()));
				child->SetLocation(Drawing::PointI(
					static_cast<int>(kContentX) - 2, child->GetTop()));
			}
		}
	}

	// Keep the accent swatch pinned to the right edge of its group.
	if (colorButton_ != nullptr && colorButton_->GetParent() != nullptr)
	{
		colorButton_->SetLocation(Drawing::PointI(
			(std::max)(12, colorButton_->GetParent()->GetWidth() - 24), colorButton_->GetTop()));
	}
}

void Menu::SetVisible(bool visible)
{
	visible_ = visible;
	if (form_ != nullptr)
		form_->SetVisible(visible);
}

void Menu::RefreshModels()
{
	if (modelList_ == nullptr)
		return;

	if (status_.modelNames == lastModels_)
	{
		if (status_.currentModel >= 0)
		{
			updating_ = true;
			modelList_->SetSelectedIndex(status_.currentModel);
			updating_ = false;
		}
		return;
	}

	updating_ = true;
	lastModels_ = status_.modelNames;
	modelList_->Clear();
	for (const auto& name : status_.modelNames)
		modelList_->AddItem(Narrow(name));

	if (!lastModels_.empty())
		modelList_->SetSelectedIndex(status_.currentModel >= 0 ? status_.currentModel : 0);
	updating_ = false;
}

void Menu::SetStatus(const MenuStatus& status)
{
	if (status.captureTitle != status_.captureTitle && captureLabel_ != nullptr)
		captureLabel_->SetText("capture: " + Short(status.captureTitle, 20));

	if (status.padState != status_.padState && padLabel_ != nullptr)
		padLabel_->SetText("pad: " + Narrow(status.padState));

	if (status.modelName != status_.modelName && modelLabel_ != nullptr)
		modelLabel_->SetText("model: " + Short(status.modelName, 18));

	if (status.modelInfo != status_.modelInfo && modelInfoLabel_ != nullptr)
		modelInfoLabel_->SetText(Short(status.modelInfo, 28));

	if (status.aimState != status_.aimState && aimLabel_ != nullptr)
		aimLabel_->SetText("aim: " + Short(status.aimState, 20));

	if (status.hidHideState != status_.hidHideState && hidHideLabel_ != nullptr)
		hidHideLabel_->SetText("HidHide: " + Narrow(status.hidHideState));

	if (status.previewState != status_.previewState && previewLabel_ != nullptr)
		previewLabel_->SetText("preview: " + Narrow(status.previewState));

	status_ = status;
	RefreshModels();
	ApplyStatus();

	if (classCombo_ != nullptr && static_cast<int>(status.classNames.size()) != lastModelCount_)
	{
		updating_ = true;
		lastModelCount_ = static_cast<int>(status.classNames.size());
		classCombo_->Clear();
		classCombo_->AddItem("Any class");
		for (const auto& name : status.classNames)
			classCombo_->AddItem(Narrow(name));

		int selected = 0;
		if (profile_ != nullptr && profile_->aim.targetClass >= 0 &&
			profile_->aim.targetClass < lastModelCount_)
			selected = profile_->aim.targetClass + 1;
		classCombo_->SetSelectedIndex(selected);
		updating_ = false;
	}

	if (mergeCombo_ != nullptr && profile_ != nullptr)
	{
		const int index = status.mergeIndex < 0 ? 0 : status.mergeIndex;
		if (mergeCombo_->GetSelectedIndex() != index)
		{
			updating_ = true;
			mergeCombo_->SetSelectedIndex(index);
			updating_ = false;
		}
	}
}

void Menu::ApplyStatus()
{
	static const int kNormal = 32767;

	for (int i = 0; i < 6; ++i)
	{
		if (axisBars_[i] == nullptr)
			continue;

		int value = 0;
		switch (i)
		{
		case 0: value = static_cast<int>(status_.leftX * kNormal); break;
		case 1: value = static_cast<int>(status_.leftY * kNormal); break;
		case 2: value = static_cast<int>(status_.rightX * kNormal); break;
		case 3: value = static_cast<int>(status_.rightY * kNormal); break;
		case 4: value = static_cast<int>(status_.leftTrigger * kNormal); break;
		default: value = static_cast<int>(status_.rightTrigger * kNormal); break;
		}

		if (i >= 4)
			axisBars_[i]->SetMin(0);

		axisBars_[i]->SetValue(std::clamp(value, -kNormal, kNormal));
	}
}

void Menu::SyncFromProfile()
{
	for (auto& syncer : syncers_)
	{
		if (syncer)
			syncer();
	}
}

void Menu::Render()
{
	if (!built_ || form_ == nullptr)
		return;

	if (!Application::HasBeenInitialized())
		return;

	Application::Instance().Render();
}

bool Menu::HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	if (!built_ || !visible_ || !Application::HasBeenInitialized())
		return false;

	switch (message)
	{
	case WM_MOUSEMOVE:
	{
		const Drawing::PointI location(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		const MouseMessage mouse(MouseState::Move, MouseButton::None, location, 0);
		return Application::Instance().ProcessMouseMessage(mouse);
	}

	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
	{
		const MouseButton button = message == WM_LBUTTONDOWN ? MouseButton::Left : MouseButton::Right;
		const Drawing::PointI location(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		const MouseMessage mouse(MouseState::Down, button, location, 0);
		return Application::Instance().ProcessMouseMessage(mouse);
	}

	case WM_LBUTTONUP:
	case WM_RBUTTONUP:
	{
		const MouseButton button = message == WM_LBUTTONUP ? MouseButton::Left : MouseButton::Right;
		const Drawing::PointI location(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		const MouseMessage mouse(MouseState::Up, button, location, 0);
		return Application::Instance().ProcessMouseMessage(mouse);
	}

	case WM_MOUSEWHEEL:
	{
		POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(window, &point);
		const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
		const MouseMessage mouse(MouseState::Scroll, MouseButton::None,
			Drawing::PointI(point.x, point.y), delta);
		return Application::Instance().ProcessMouseMessage(mouse);
	}

	default:
		return false;
	}
}

}
