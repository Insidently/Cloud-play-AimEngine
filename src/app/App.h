#pragma once

#include "capture/DesktopDuplicator.h"
#include "capture/WindowCapture.h"
#include "capture/WindowList.h"
#include "detect/FrameReader.h"
#include "detect/YoloDetector.h"
#include "dx/DxHost.h"
#include "input/AimAssist.h"
#include "input/PadIsolation.h"
#include "input/Profile.h"
#include "input/VirtualPad.h"
#include "input/XInputSource.h"
#include "ui/Menu.h"
#include "ui/Painter.h"
#include "ui/PreviewWindow.h"

#include <windows.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace AppUi {

enum ButtonId : int
{
	BtnTabProfile = 0,
	BtnTabAimbot,
	BtnTabModel,
	BtnTabPads,
	BtnTabDetect,
	BtnTabAimPlus,
	BtnAimEnabled,
	BtnClassPick,
	BtnKeyPick,
	BtnLoadDisk,
	BtnRefreshModels,
	BtnToggleCrop,
	BtnToggleFovShape,
	BtnInvertLeftY,
	BtnInvertRightY,
	BtnStickToDpad,
	BtnPauseProfile,
	BtnSelectClosest,
	BtnRequireHold,
	BtnSaveConfig,
	BtnLoadConfig,
	BtnStickyEnabled,
	BtnStickyShootOnly,
	BtnTabView = 30,
	BtnTabInput = 31,
	BtnModelRowBase = 100, // + row index
	BtnChipBase = 200,     // + class id
	BtnMergePadBase = 600, // + (slot + 1)
	BtnHideDeviceBase = 620, // + device index
};

enum SliderId : int
{
	SlFovRadius = 0,
	SlSmoothing,
	SlMaxStick,
	SlCurve,
	SlSensitivity,
	SlDeadzonePx,
	SlAimPointY,
	SlMinConfidence,
	SlDetectInterval,
	SlDamping,
	SlLead,
	SlRelease,
	SlLockHold,
	SlReverseDz,
	SlFreedom,
	SlFarZoom,
	SlNightGain,
	SlDetectScale,
	SlDetectConfidence,
	SlDetectNms,
	SlBoost,
	SlBoostTicks,
	SlMaxX,
	SlMaxY,
	SlOutDeadzone,
	SlLatency,
	SlReacquire,
	SlBubble,
	SlBubbleStrength,
	SlPreview,
	SlStickyStrength,
	SlStickyRamp,
	SlStickyFalloff,
};

enum PopupKind : int
{
	PopupClass = 0,
	PopupAimKey,
};

}

class App
{
public:
	struct Options
	{
		std::wstring captureTitle;
		std::filesystem::path profilePath;
		bool observeOnly = false;
		int padSlot = -1;
	};

	bool Initialize(HINSTANCE instance, const Options& options);
	int Run();

private:
	static LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
	LRESULT HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

	void Tick(float dt);
	void UpdateCapture(float dt);
	void RunDetection(float dt);
	void Render();

	void DrawHeader(ui::Painter& painter);
	void DrawVideo(ui::Painter& painter, const D2D1_RECT_F& rect);
	void DrawControllerPanel(ui::Painter& painter, const D2D1_RECT_F& rect);
	void DrawSettingsPanel(ui::Painter& painter, const D2D1_RECT_F& rect);
	void DrawProfileTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawAimbotTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawModelTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawPadsTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawDetectTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawAimPlusTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawViewTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawInputTab(ui::Painter& p, float x, float width, float right, float bottom, float& y);
	void DrawStatusPanel(ui::Painter& p, const D2D1_RECT_F& rect);
	void DrawSliderRow(ui::Painter& p, int id, const wchar_t* label, float minV, float maxV,
		float value, const std::wstring& text, float x, float right, float& y);
	void DrawCheckRow(ui::Painter& p, int id, const wchar_t* label, bool on,
		float x, float right, float& y);
	void DrawSection(ui::Painter& p, float x, float right, float& y, const wchar_t* title);
	void DrawImGuiMenu();
	bool Hovered(const D2D1_RECT_F& rect) const;
	float Anim(int id, bool active, float rate = 16.0f);
	void DrawAimOverlay(ui::Painter& p, float centerX, float centerY, float scale, float destTop);
	void DrawFooter(ui::Painter& painter);
	void DrawPicker(ui::Painter& painter);
	void DrawPopup(ui::Painter& painter);
	void DrawToast(ui::Painter& painter);
	void TogglePreview();
	void RenderPreview();

	void OpenPicker();
	void ClosePicker();
	void AttachTarget(const capture::WindowTarget& target);
	void ClearTarget();
	void DetachCapture();

	// Model and aim assist management.
	void ScanModels();
	bool LoadModel(const std::filesystem::path& path, bool silent = false);
	void BrowseForModel();
	void SaveConfigDialog();
	void LoadConfigDialog();
	void LoadClassLabels(const std::filesystem::path& modelPath);
	std::wstring ClassLabel(int classId) const;
	static std::wstring HoldButtonName(uint32_t mask);
	void SetAimEnabled(bool enabled);
	void SaveSettingsNow();

	// Settings UI interaction.
	struct Slider
	{
		int id = 0;
		float minV = 0.0f;
		float maxV = 1.0f;
		D2D1_RECT_F track{};
	};
	void SyncSliderValue(int id, float value);

	void OpenPopup(int kind, const D2D1_RECT_F& anchor);
	void ClosePopup();
	void ApplyPopupSelection();
	void HandlePopupKey(WPARAM key);
	void HandleButton(int id, const D2D1_RECT_F& rect);

	ID3D11Texture2D* CaptureTexture() const;
	int CaptureWidth() const;
	int CaptureHeight() const;
	void ApplyStartupTarget();
	void HandlePickerKey(WPARAM key);
	void MoveSelection(int delta);
	void SetToast(const std::wstring& text, float seconds = 3.0f);

	int VisibleRows() const;
	int ScrollOffset() const;

	HINSTANCE instance_ = nullptr;
	HWND window_ = nullptr;
	Options options_;
	bool running_ = true;

	DxHost dx_;
	ui::Painter painter_;
	ui::Menu menu_;
	bool menuReady_ = false;
	ui::PreviewWindow previewWindow_;
	ui::Painter previewPainter_;
	bool previewPainterReady_ = false;
	capture::DesktopDuplicator duplicator_;
	capture::WindowCapture windowCapture_;
	bool usingWindowCapture_ = false;
	input::XInputSource xinput_;
	input::VirtualPad virtualPad_;
	input::PadIsolation padIsolation_;
	input::PadTransformer transformer_;
	input::Profile profile_;

	detect::FrameReader frameReader_;
	detect::YoloDetector detector_;
	input::AimController aim_;

	std::vector<detect::Box> detections_;
	// Detections blended for this frame, so boxes and the aim target move
	// every frame instead of stepping at the inference rate.
	std::vector<detect::Box> smoothedDetections_;
	// The box selected for aiming this frame (kept separate so the overlay can
	// still show every detection).
	detect::Box pendingTarget_{};
	bool pendingTargetValid_ = false;
	bool frameSinceRequest_ = false;
	float detectTimer_ = 0.0f;
	float padIsolationTimer_ = 0.0f;
	// Age of the newest captured frame, fed to the aim predictor.
	float lastFrameAgeMs_ = 0.0f;
	// Time since the last inference result; stale boxes are dropped when the
	// worker stops producing them.
	float resultAge_ = 0.0f;

	// Cached HidHide device list for the PADS tab.
	struct PadDeviceRow
	{
		std::wstring name;
		std::wstring path;
		std::wstring baseContainerPath;
		bool hidden = false;
		bool virtualPad = false;
	};
	std::vector<PadDeviceRow> padDevices_;
	std::wstring padListError_;
	float padListTimer_ = 0.0f;
	int inferenceFrames_ = 0;
	float inferenceFps_ = 0.0f;

	std::filesystem::path modelDir_;
	struct ModelEntry
	{
		std::filesystem::path path;
		uint64_t size = 0;
	};
	std::vector<ModelEntry> models_;
	std::vector<std::wstring> classLabels_;

	HWND target_ = nullptr;
	std::wstring targetTitle_;
	RECT targetRect_{};
	bool captureAttached_ = false;
	float attachRetry_ = 0.0f;
	float targetPoll_ = 0.0f;
	float userIndexPoll_ = 0.0f;

	std::vector<capture::WindowTarget> windows_;
	bool pickerOpen_ = false;
	int pickerSelection_ = 0;
	int pickerHover_ = -1;
	int pickerScroll_ = 0;
	std::vector<std::pair<D2D1_RECT_F, int>> pickerRows_;

	// Settings panel interaction state (rebuilt every frame while drawing).
	int settingsTab_ = 1;
	std::vector<Slider> sliders_;
	int sliderDrag_ = -1;
	// Scrolling for tab content that does not fit the window height.
	float settingsScroll_ = 0.0f;
	float settingsContentHeight_ = 0.0f;
	std::vector<std::pair<D2D1_RECT_F, int>> buttonHits_;

	bool popupOpen_ = false;
	int popupKind_ = 0;
	std::vector<std::wstring> popupChoices_;
	int popupSelection_ = 0;
	int popupScroll_ = 0;
	D2D1_RECT_F popupAnchor_{};
	D2D1_RECT_F popupCard_{};
	std::vector<std::pair<D2D1_RECT_F, int>> popupRows_;

	bool suspended_ = false;
	input::PadState output_;

	bool imguiReady_ = false;
	bool settingsDirty_ = false;

	// UI scale: drawing is transformed by this and layout uses the logical
	// size, so the whole interface grows with the window.
	float uiScale_ = 1.0f;
	float logicalWidth_ = 1170.0f;
	float logicalHeight_ = 690.0f;

	std::wstring toast_;
	float toastTimer_ = 0.0f;
	std::vector<std::wstring> activity_;

	// Immediate-mode-ish widget state: cursor position, frame time for hover
	// easing, and one easing value per widget id.
	float mouseX_ = -1.0f;
	float mouseY_ = -1.0f;
	float animDt_ = 1.0f / 60.0f;
	std::vector<float> anim_ = std::vector<float>(1024, 0.0f);

	uint8_t rumbleLeft_ = 0;
	uint8_t rumbleRight_ = 0;

	double statsClock_ = 0.0;
	int frames_ = 0;
	int captures_ = 0;
	float renderFps_ = 0.0f;
	float captureFps_ = 0.0f;
};
