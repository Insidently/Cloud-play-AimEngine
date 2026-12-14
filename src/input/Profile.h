#pragma once

#include "input/AimAssist.h"
#include "input/PadState.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace input {

// Remap masks use the low 16 bits for XInput buttons and two virtual bits for
// the analog triggers, so triggers can be remapped onto buttons and vice versa.
constexpr uint32_t kMaskLeftTrigger = 1u << 16;
constexpr uint32_t kMaskRightTrigger = 1u << 17;

struct Remap
{
	uint32_t from = 0;
	uint32_t to = 0;
};

struct Profile
{
	std::wstring name = L"Default";
	bool enabled = true;

	float innerDeadzone = 0.16f;
	float outerDeadzone = 0.96f;
	float curve = 1.35f;
	float sensitivity = 1.0f;
	float triggerThreshold = 0.08f;

	bool invertLeftY = false;
	bool invertRightY = false;
	bool stickToDpad = false;

	float turboHz = 12.0f;
	std::vector<Remap> remaps;
	std::vector<uint32_t> turboButtons;

	// Aim assist: model-driven target lock blended into the right stick.
	AimSettings aim;
	std::wstring modelPath;

	// Hide the physical pads from other applications through HidHide so the
	// game only sees the virtual pad.
	bool hidePhysicalPads = false;

	// XInput slots merged into the virtual pad. Empty means "merge every pad
	// that is present" (the virtual pad itself is always excluded).
	std::vector<int> mergeSlots;

	std::filesystem::path sourcePath;

	static Profile LoadOrDefault(const std::filesystem::path& path);
	void Save(const std::filesystem::path& path) const;

	// Clamps every tunable into its valid range. Called after any load.
	void Normalize();

	// Full configuration as JSON, so a setup can be exported and restored.
	bool SaveJson(const std::filesystem::path& path, std::string& error) const;
	bool LoadJson(const std::filesystem::path& path, std::string& error);
};

// Returns 0 when the token is not a known button or trigger name.
uint32_t ParseButtonMask(const std::string& token);

class PadTransformer
{
public:
	void SetProfile(const Profile& profile) { profile_ = profile; }
	const Profile& GetProfile() const { return profile_; }

	PadState Apply(const PadState& input, float dtSeconds);
	void Reset() { turboPhase_ = 0.0f; }

private:
	Profile profile_;
	float turboPhase_ = 0.0f;
};

}
