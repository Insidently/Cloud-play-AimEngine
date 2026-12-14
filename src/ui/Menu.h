#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace OSHGui
{
	class Form;
	class TabControl;
	class TabPage;
	class Label;
	class TrackBar;
	class ProgressBar;
	class ComboBox;
	class CheckBox;
	class Button;
	class GroupBox;
	class ListBox;
	class ColorButton;

	namespace Drawing
	{
		class Font;
	}
}

namespace input { struct Profile; }

namespace ui {

// Status the app pushes into the menu every frame. The menu owns no game state
// of its own beyond the controls it created.
struct MenuStatus
{
	std::wstring captureTitle;
	std::wstring padState;
	std::wstring modelName;
	std::wstring modelInfo;
	std::wstring aimState;
	std::wstring hidHideState;
	std::wstring previewState;

	std::vector<std::wstring> modelNames;
	int currentModel = -1;
	int mergeIndex = 0;

	int modelClasses = 0;
	std::vector<std::wstring> classNames;

	float leftX = 0.0f;
	float leftY = 0.0f;
	float rightX = 0.0f;
	float rightY = 0.0f;
	float leftTrigger = 0.0f;
	float rightTrigger = 0.0f;
};

struct MenuCallbacks
{
	std::function<void()> changed;
	std::function<void()> saveConfig;
	std::function<void()> loadConfig;
	std::function<void()> browseModel;
	std::function<void(int)> loadModel;
	std::function<void()> refreshPads;
	std::function<void(int)> setMergeSlot;
	std::function<void()> togglePreview;
	// Called with the new accent ARGB whenever the colour picker changes.
	std::function<void(unsigned)> accentChanged;
};

// OSHGui settings menu built with the DEADCELL theme that ships with the
// vendored library: dark group boxes, Verdana 7px, purple primary colour.
class Menu
{
public:
	Menu();
	~Menu();

	Menu(const Menu&) = delete;
	Menu& operator=(const Menu&) = delete;

	bool Init(ID3D11Device* device, ID3D11DeviceContext* context, std::wstring& error);
	void Shutdown();

	void SetProfile(input::Profile* profile) { profile_ = profile; }
	void SetCallbacks(MenuCallbacks callbacks) { callbacks_ = std::move(callbacks); }

	// Whole client area in physical pixels, for the ortho projection.
	void SetDisplaySize(float width, float height);

	// Panel rectangle in physical pixels.
	void Layout(float x, float y, float width, float height);
	void SetVisible(bool visible);
	bool IsVisible() const { return visible_; }

	void SetStatus(const MenuStatus& status);
	void SyncFromProfile();

	void Render();

	// Forwarded window messages. Returns true when OSHGui consumed them.
	bool HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

private:
	struct Column
	{
		OSHGui::GroupBox* group = nullptr;
		float x = 0.0f;
		float y = 0.0f;
		float width = 0.0f;
	};

	void Build();
	void ApplyTheme();
	void ApplyAccent(unsigned argb);
	void ApplyStatus();
	void RefreshModels();
	void MarkChanged();

	void ResetColumns();
	void BeginColumn(OSHGui::TabPage* page, int column, const char* title);

	OSHGui::TrackBar* AddSlider(int column, const char* label, float minValue, float maxValue,
		float* value, float scale, int precision, const char* suffix);
	OSHGui::TrackBar* AddSliderInt(int column, const char* label, float minValue, float maxValue,
		int* value, int precision, const char* suffix);
	// Slider bound to a double (the EngineX Amm bank stores doubles), with an
	// optional hook that runs after each edit.
	OSHGui::TrackBar* AddSliderD(int column, const char* label, float minValue, float maxValue,
		double* value, float scale, int precision, const char* suffix,
		std::function<void()> extra = {});
	OSHGui::CheckBox* AddCheck(int column, const char* label, bool* value);
	OSHGui::Button* AddButton(int column, const char* label, int width, std::function<void()> action);
	OSHGui::Label* AddText(int column, const char* text);

	input::Profile* profile_ = nullptr;
	MenuCallbacks callbacks_;
	MenuStatus status_;

	OSHGui::Form* form_ = nullptr;
	OSHGui::TabControl* tabs_ = nullptr;
	OSHGui::TabPage* pages_[7]{};

	std::shared_ptr<OSHGui::Drawing::Font> fontRegular_;
	std::shared_ptr<OSHGui::Drawing::Font> fontBold_;

	// Live readouts.
	OSHGui::Label* captureLabel_ = nullptr;
	OSHGui::Label* padLabel_ = nullptr;
	OSHGui::Label* modelLabel_ = nullptr;
	OSHGui::Label* modelInfoLabel_ = nullptr;
	OSHGui::Label* aimLabel_ = nullptr;
	OSHGui::Label* hidHideLabel_ = nullptr;
	OSHGui::Label* previewLabel_ = nullptr;
	OSHGui::ProgressBar* axisBars_[6]{};

	OSHGui::ListBox* modelList_ = nullptr;
	OSHGui::ColorButton* colorButton_ = nullptr;
	OSHGui::ComboBox* mergeCombo_ = nullptr;
	OSHGui::ComboBox* classCombo_ = nullptr;
	OSHGui::ComboBox* holdCombo_ = nullptr;

	// Control value refreshers, so a loaded config updates the widgets without
	// rebuilding the form.
	std::vector<std::function<void()>> syncers_;

	Column columns_[3];
	// Group boxes per tab, in column order, so Layout can centre them.
	std::vector<OSHGui::GroupBox*> pageGroups_[7];

	bool built_ = false;
	bool visible_ = true;
	// True while the menu writes values into its controls, so change events do
	// not echo back into the profile or trigger a model reload.
	bool updating_ = false;
	int lastModelCount_ = -1;
	std::vector<std::wstring> lastModels_;
	// Menu accent, ARGB. Drives the form line, check boxes and slider fill.
	unsigned accent_ = 0xFFCE7388;

	float layoutWidth_ = 0.0f;
	float layoutHeight_ = 0.0f;
	float displayWidth_ = 0.0f;
	float displayHeight_ = 0.0f;
};

}
