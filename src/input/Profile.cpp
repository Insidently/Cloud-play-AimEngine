#include "input/Profile.h"

#include <json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

namespace {

using input::Remap;

std::string Narrow(const std::wstring& value)
{
	if (value.empty())
		return {};

	const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
		nullptr, 0, nullptr, nullptr);
	if (size <= 0)
		return {};

	std::string result(static_cast<size_t>(size), '\0');
	WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
		result.data(), size, nullptr, nullptr);
	return result;
}

std::wstring Widen(const std::string& value)
{
	if (value.empty())
		return {};

	const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0);
	if (size <= 0)
		return {};

	std::wstring result(static_cast<size_t>(size), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), result.data(), size);
	return result;
}

std::string Trim(const std::string& value)
{
	size_t first = value.find_first_not_of(" \t\r\n");
	if (first == std::string::npos)
		return {};
	size_t last = value.find_last_not_of(" \t\r\n");
	return value.substr(first, last - first + 1);
}

std::string Lower(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return value;
}

bool ParseBool(const std::string& value)
{
	const std::string v = Lower(Trim(value));
	return v == "1" || v == "true" || v == "yes" || v == "on";
}

float ParseFloat(const std::string& value, float fallback)
{
	try
	{
		return std::stof(Trim(value));
	}
	catch (...)
	{
		return fallback;
	}
}

const std::map<std::string, uint32_t>& ButtonNames()
{
	// The Guide button is not exposed by XInput, but some pads report it in the
	// button mask, so it is kept addressable for remapping.
	constexpr uint32_t kGuideButton = 0x0400;

	static const std::map<std::string, uint32_t> names = {
		{"up", XINPUT_GAMEPAD_DPAD_UP},
		{"down", XINPUT_GAMEPAD_DPAD_DOWN},
		{"left", XINPUT_GAMEPAD_DPAD_LEFT},
		{"right", XINPUT_GAMEPAD_DPAD_RIGHT},
		{"start", XINPUT_GAMEPAD_START},
		{"back", XINPUT_GAMEPAD_BACK},
		{"view", XINPUT_GAMEPAD_BACK},
		{"ls", XINPUT_GAMEPAD_LEFT_THUMB},
		{"l3", XINPUT_GAMEPAD_LEFT_THUMB},
		{"rs", XINPUT_GAMEPAD_RIGHT_THUMB},
		{"r3", XINPUT_GAMEPAD_RIGHT_THUMB},
		{"lb", XINPUT_GAMEPAD_LEFT_SHOULDER},
		{"rb", XINPUT_GAMEPAD_RIGHT_SHOULDER},
		{"guide", kGuideButton},
		{"a", XINPUT_GAMEPAD_A},
		{"b", XINPUT_GAMEPAD_B},
		{"x", XINPUT_GAMEPAD_X},
		{"y", XINPUT_GAMEPAD_Y},
		{"lt", input::kMaskLeftTrigger},
		{"rt", input::kMaskRightTrigger},
	};
	return names;
}

std::string MaskToName(uint32_t mask)
{
	for (const auto& entry : ButtonNames())
	{
		if (entry.second == mask)
			return entry.first;
	}
	return {};
}

void ApplyStick(int16_t& x, int16_t& y, float deadzone, float outerDeadzone,
	float curve, float sensitivity)
{
	float nx = x / 32767.0f;
	float ny = y / 32767.0f;
	float magnitude = std::sqrt(nx * nx + ny * ny);

	if (magnitude <= deadzone || magnitude < 1e-5f)
	{
		x = 0;
		y = 0;
		return;
	}

	const float span = std::max(0.001f, 1.0f - deadzone);
	float normalized = std::min(1.0f, (magnitude - deadzone) / span);

	if (outerDeadzone < 0.999f)
		normalized = std::min(1.0f, normalized / std::max(0.001f, outerDeadzone));

	normalized = std::clamp(std::pow(normalized, std::max(0.05f, curve)) * sensitivity, 0.0f, 1.0f);

	const float scale = normalized / magnitude;
	x = static_cast<int16_t>(std::clamp(std::lround(nx * scale * 32767.0f), -32767L, 32767L));
	y = static_cast<int16_t>(std::clamp(std::lround(ny * scale * 32767.0f), -32767L, 32767L));
}

uint8_t ApplyTrigger(uint8_t value, float threshold, float sensitivity)
{
	float normalized = value / 255.0f;
	if (normalized <= threshold)
		return 0;

	const float span = std::max(0.001f, 1.0f - threshold);
	normalized = std::clamp(((normalized - threshold) / span) * sensitivity, 0.0f, 1.0f);
	return static_cast<uint8_t>(std::lround(normalized * 255.0f));
}

int16_t InvertAxis(int16_t value)
{
	if (value == -32768)
		return 32767;
	return static_cast<int16_t>(-value);
}

}

uint32_t input::ParseButtonMask(const std::string& token)
{
	const std::string key = Lower(Trim(token));
	if (key.empty())
		return 0;

	// Allow "a+lb" style chords.
	uint32_t mask = 0;
	std::stringstream stream(key);
	std::string part;
	while (std::getline(stream, part, '+'))
	{
		const auto it = ButtonNames().find(Trim(part));
		if (it == ButtonNames().end())
			return 0;
		mask |= it->second;
	}
	return mask;
}

input::Profile input::Profile::LoadOrDefault(const std::filesystem::path& path)
{
	Profile profile;
	profile.sourcePath = path;

	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);

	std::ifstream file(path);
	if (!file.is_open())
	{
		profile.Save(path);
		return profile;
	}

	std::string section;
	std::string line;
	while (std::getline(file, line))
	{
		line = Trim(line);
		if (line.empty() || line[0] == ';' || line[0] == '#')
			continue;

		if (line.front() == '[' && line.back() == ']')
		{
			section = Lower(line.substr(1, line.size() - 2));
			continue;
		}

		const size_t eq = line.find('=');
		if (eq == std::string::npos)
			continue;

		const std::string key = Lower(Trim(line.substr(0, eq)));
		const std::string value = Trim(line.substr(eq + 1));

		if (section == "profile")
		{
			if (key == "name")
			{
				profile.name = Widen(value);
			}
			else if (key == "enabled") profile.enabled = ParseBool(value);
			else if (key == "inner_deadzone") profile.innerDeadzone = ParseFloat(value, profile.innerDeadzone);
			else if (key == "outer_deadzone") profile.outerDeadzone = ParseFloat(value, profile.outerDeadzone);
			else if (key == "curve") profile.curve = ParseFloat(value, profile.curve);
			else if (key == "sensitivity") profile.sensitivity = ParseFloat(value, profile.sensitivity);
			else if (key == "trigger_threshold") profile.triggerThreshold = ParseFloat(value, profile.triggerThreshold);
			else if (key == "invert_left_y") profile.invertLeftY = ParseBool(value);
			else if (key == "invert_right_y") profile.invertRightY = ParseBool(value);
			else if (key == "stick_to_dpad") profile.stickToDpad = ParseBool(value);
			else if (key == "turbo_hz") profile.turboHz = ParseFloat(value, profile.turboHz);
		}
		else if (section == "remap")
		{
			const uint32_t from = ParseButtonMask(key);
			const uint32_t to = ParseButtonMask(value);
			if (from != 0 && to != 0)
				profile.remaps.push_back(Remap{from, to});
		}
		else if (section == "turbo")
		{
			if (key == "buttons")
			{
				std::stringstream stream(value);
				std::string part;
				while (std::getline(stream, part, ','))
				{
					const uint32_t mask = ParseButtonMask(part);
					if (mask != 0)
						profile.turboButtons.push_back(mask);
				}
			}
		}
		else if (section == "aimbot")
		{
			AimSettings& aim = profile.aim;
			if (key == "enabled") aim.enabled = ParseBool(value);
			else if (key == "amm_fov_deg")
			{
				// Stored for the menu's degree slider only: fov_radius stays the
				// authoritative detection radius.
				aim.amm.fovDeg = ParseFloat(value, static_cast<float>(aim.amm.fovDeg));
			}
			else if (key == "amm_sensitivity") aim.amm.sensitivity = ParseFloat(value, static_cast<float>(aim.amm.sensitivity));
			else if (key == "amm_y_scale") aim.amm.yScalePercent = ParseFloat(value, static_cast<float>(aim.amm.yScalePercent));
			else if (key == "amm_smoothing_ms") aim.amm.smoothingMs = ParseFloat(value, static_cast<float>(aim.amm.smoothingMs));
			else if (key == "amm_apply_time_ms") aim.amm.applyTimeMs = ParseFloat(value, static_cast<float>(aim.amm.applyTimeMs));
			else if (key == "amm_reverse_dz") aim.amm.reverseDzPercent = ParseFloat(value, static_cast<float>(aim.amm.reverseDzPercent));
			else if (key == "amm_boost") aim.amm.boost = ParseFloat(value, static_cast<float>(aim.amm.boost));
			else if (key == "amm_max_x") aim.amm.maxXPercent = ParseFloat(value, static_cast<float>(aim.amm.maxXPercent));
			else if (key == "amm_max_y") aim.amm.maxYPercent = ParseFloat(value, static_cast<float>(aim.amm.maxYPercent));
			else if (key == "amm_max_x_counts") aim.amm.maxXCounts = static_cast<int>(ParseFloat(value, static_cast<float>(aim.amm.maxXCounts)));
			else if (key == "amm_max_y_counts") aim.amm.maxYCounts = static_cast<int>(ParseFloat(value, static_cast<float>(aim.amm.maxYCounts)));
			else if (key == "amm_freedom") aim.amm.freedomPercent = ParseFloat(value, static_cast<float>(aim.amm.freedomPercent));
			else if (key == "amm_prediction_ms") aim.amm.predictionTimeMs = ParseFloat(value, static_cast<float>(aim.amm.predictionTimeMs));
			else if (key == "amm_prediction_smoothing_ms") aim.amm.predictionSmoothingMs = ParseFloat(value, static_cast<float>(aim.amm.predictionSmoothingMs));
			else if (key == "amm_latency_ms") aim.amm.latencyMs = ParseFloat(value, static_cast<float>(aim.amm.latencyMs));
			else if (key == "amm_output_deadzone") aim.amm.outputDeadzone = ParseFloat(value, static_cast<float>(aim.amm.outputDeadzone));
			else if (key == "amm_takeover") aim.amm.takeoverPercent = ParseFloat(value, static_cast<float>(aim.amm.takeoverPercent));
			else if (key == "amm_target_interval_us") aim.amm.targetProcessIntervalUs = ParseFloat(value, static_cast<float>(aim.amm.targetProcessIntervalUs));
			else if (key == "amm_focus_lock_ms") aim.amm.focusLockMs = ParseFloat(value, static_cast<float>(aim.amm.focusLockMs));
			else if (key == "amm_focus_reacquire_ms") aim.amm.focusReacquireMs = ParseFloat(value, static_cast<float>(aim.amm.focusReacquireMs));
			else if (key == "amm_focus_strictness") aim.amm.focusStrictnessPercent = ParseFloat(value, static_cast<float>(aim.amm.focusStrictnessPercent));
			else if (key == "fov_radius") aim.fovRadius = ParseFloat(value, aim.fovRadius);
			else if (key == "smoothing_ms") aim.smoothingMs = ParseFloat(value, aim.smoothingMs);
			else if (key == "max_stick") aim.maxStick = ParseFloat(value, aim.maxStick);
			else if (key == "curve") aim.curve = ParseFloat(value, aim.curve);
			else if (key == "sensitivity") aim.sensitivity = ParseFloat(value, aim.sensitivity);
			else if (key == "deadzone_px") aim.deadzonePx = ParseFloat(value, aim.deadzonePx);
			else if (key == "aim_point_x") aim.aimPointX = ParseFloat(value, aim.aimPointX);
			else if (key == "aim_point_y") aim.aimPointY = ParseFloat(value, aim.aimPointY);
			else if (key == "min_confidence") aim.minConfidence = ParseFloat(value, aim.minConfidence);
			else if (key == "target_class")
			{
				try { aim.targetClass = static_cast<int>(std::stoi(Trim(value))); }
				catch (...) {}
			}
			else if (key == "select_closest") aim.selectClosest = ParseBool(value);
			else if (key == "preview_width") aim.previewWidth = ParseFloat(value, aim.previewWidth);
			else if (key == "require_hold") aim.requireHold = ParseBool(value);
			else if (key == "hold_button")
			{
				if (Lower(Trim(value)) == "none")
					aim.holdButton = 0;
				else
				{
					const uint32_t mask = ParseButtonMask(value);
					if (mask != 0)
						aim.holdButton = mask;
				}
			}
			else if (key == "detect_interval_ms") aim.detectIntervalMs = ParseFloat(value, aim.detectIntervalMs);
			else if (key == "damping") aim.damping = ParseFloat(value, aim.damping);
			else if (key == "lead_seconds") aim.leadSeconds = ParseFloat(value, aim.leadSeconds);
			else if (key == "release_rate") aim.releaseRate = ParseFloat(value, aim.releaseRate);
			else if (key == "lock_hold_ms") aim.lockHoldMs = ParseFloat(value, aim.lockHoldMs);
			else if (key == "reverse_deadzone") aim.reverseDeadzone = ParseFloat(value, aim.reverseDeadzone);
			else if (key == "freedom") aim.takeover = ParseFloat(value, aim.takeover);
			else if (key == "takeover") aim.takeover = ParseFloat(value, aim.takeover);
			else if (key == "boost") aim.boost = ParseFloat(value, aim.boost);
			else if (key == "boost_ticks")
				aim.boostTicks = static_cast<int>(ParseFloat(value, static_cast<float>(aim.boostTicks)));
			else if (key == "max_x_percent") aim.maxXPercent = ParseFloat(value, aim.maxXPercent);
			else if (key == "max_y_percent") aim.maxYPercent = ParseFloat(value, aim.maxYPercent);
			else if (key == "output_deadzone") aim.outputDeadzone = ParseFloat(value, aim.outputDeadzone);
			else if (key == "latency_ms") aim.latencyMs = ParseFloat(value, aim.latencyMs);
			else if (key == "focus_reacquire_ms")
				aim.focusReacquireMs = ParseFloat(value, aim.focusReacquireMs);
			else if (key == "bubble_radius") aim.bubbleRadius = ParseFloat(value, aim.bubbleRadius);
			else if (key == "bubble_strength") aim.bubbleStrength = ParseFloat(value, aim.bubbleStrength);
			else if (key == "class_aim")
			{
				std::stringstream stream(value);
				std::string part;
				std::vector<std::string> fields;
				while (std::getline(stream, part, ':'))
					fields.push_back(Trim(part));

				if (fields.size() >= 5)
				{
					try
					{
						AimSettings::ClassAim rule;
						rule.cls = std::stoi(fields[0]);
						rule.xPercent = std::stof(fields[1]);
						rule.yPercent = std::stof(fields[2]);
						rule.offsetX = std::stof(fields[3]);
						rule.offsetY = std::stof(fields[4]);
						aim.classAims.push_back(rule);
					}
					catch (...)
					{
					}
				}
			}
			else if (key == "far_zoom") aim.farZoom = ParseFloat(value, aim.farZoom);
			else if (key == "night_gain") aim.nightGain = ParseFloat(value, aim.nightGain);
			else if (key == "square_fov") aim.squareFov = ParseBool(value);
			else if (key == "class_priority")
			{
				aim.classPriority.clear();
				std::stringstream stream(value);
				std::string part;
				while (std::getline(stream, part, ','))
				{
					try { aim.classPriority.push_back(std::stoi(Trim(part))); }
					catch (...) {}
				}
			}
			else if (key == "crop_to_model") aim.cropToModel = ParseBool(value);
			else if (key == "detect_scale") aim.detectScale = ParseFloat(value, aim.detectScale);
			else if (key == "detect_confidence") aim.detectConfidence = ParseFloat(value, aim.detectConfidence);
			else if (key == "nms_iou") aim.nmsIou = ParseFloat(value, aim.nmsIou);
			else if (key == "sticky_enabled") aim.stickyEnabled = ParseBool(value);
			else if (key == "sticky_strength") aim.stickyStrength = ParseFloat(value, aim.stickyStrength);
			else if (key == "sticky_ramp_ms") aim.stickyRampMs = ParseFloat(value, aim.stickyRampMs);
			else if (key == "sticky_shoot_only") aim.stickyShootOnly = ParseBool(value);
			else if (key == "sticky_distance_falloff")
				aim.stickyDistanceFalloff = ParseFloat(value, aim.stickyDistanceFalloff);
		}
		else if (section == "model")
		{
			if (key == "path")
				profile.modelPath = Widen(value);
		}
		else if (section == "pad")
		{
			if (key == "hide_physical") profile.hidePhysicalPads = ParseBool(value);
			else if (key == "merge_slots" || key == "merge_slot")
			{
				profile.mergeSlots.clear();
				if (key == "merge_slots")
				{
					std::stringstream stream(value);
					std::string part;
					while (std::getline(stream, part, ','))
					{
						try { profile.mergeSlots.push_back(std::stoi(Trim(part))); }
						catch (...) {}
					}
				}
				// A legacy single-slot pick is ignored: auto-merge is the safe
				// default now that every present pad can be toggled separately.
			}
		}
	}

	profile.Normalize();
	return profile;
}

void input::Profile::Normalize()
{
	innerDeadzone = std::clamp(innerDeadzone, 0.0f, 0.9f);
	outerDeadzone = std::clamp(outerDeadzone, 0.2f, 1.0f);
	curve = std::clamp(curve, 0.1f, 4.0f);
	sensitivity = std::clamp(sensitivity, 0.1f, 3.0f);
	triggerThreshold = std::clamp(triggerThreshold, 0.0f, 0.9f);
	turboHz = std::clamp(turboHz, 1.0f, 30.0f);

	mergeSlots.erase(
		std::remove_if(mergeSlots.begin(), mergeSlots.end(),
			[](int slot) { return slot < 0 || slot >= XUSER_MAX_COUNT; }),
		mergeSlots.end());
	std::sort(mergeSlots.begin(), mergeSlots.end());
	mergeSlots.erase(std::unique(mergeSlots.begin(), mergeSlots.end()), mergeSlots.end());

	aim.damping = std::clamp(aim.damping, 0.0f, 1.0f);
	aim.leadSeconds = std::clamp(aim.leadSeconds, 0.0f, 0.15f);
	aim.releaseRate = std::clamp(aim.releaseRate, 1.0f, 6.0f);
	aim.lockHoldMs = std::clamp(aim.lockHoldMs, 0.0f, 600.0f);
	aim.reverseDeadzone = std::clamp(aim.reverseDeadzone, 1.0f, 1.6f);
	aim.takeover = std::clamp(aim.takeover, 1.0f, 2.5f);
	aim.smoothingMs = std::clamp(aim.smoothingMs, 1.0f, 250.0f);
	aim.boost = std::clamp(aim.boost, 1.0f, 3.0f);
	aim.boostTicks = std::clamp(aim.boostTicks, 0, 30);
	aim.maxXPercent = std::clamp(aim.maxXPercent, 5.0f, 100.0f);
	aim.maxYPercent = std::clamp(aim.maxYPercent, 5.0f, 100.0f);
	aim.outputDeadzone = std::clamp(aim.outputDeadzone, 0.0f, 0.2f);
	aim.latencyMs = std::clamp(aim.latencyMs, 0.0f, 200.0f);
	aim.focusReacquireMs = std::clamp(aim.focusReacquireMs, 0.0f, 2000.0f);
	aim.bubbleRadius = std::clamp(aim.bubbleRadius, 0.0f, 500.0f);
	aim.bubbleStrength = std::clamp(aim.bubbleStrength, 0.0f, 3.0f);
	aim.farZoom = std::clamp(aim.farZoom, 0.5f, 1.0f);
	aim.nightGain = std::clamp(aim.nightGain, 0.0f, 1.5f);
	aim.detectScale = std::clamp(aim.detectScale, 0.5f, 2.0f);
	aim.detectConfidence = std::clamp(aim.detectConfidence, 0.01f, 0.5f);
	aim.nmsIou = std::clamp(aim.nmsIou, 0.1f, 0.9f);
	aim.fovRadius = std::clamp(aim.fovRadius, 20.0f, 800.0f);

	// A class filter outside the model's label range is meaningless; clear it
	// instead of silently rejecting every detection.
	if (aim.targetClass < -1 || aim.targetClass > AmmBankConfig::MaxClassId)
		aim.targetClass = -1;
	for (int& cls : aim.classPriority)
		cls = std::clamp(cls, 0, AmmBankConfig::MaxClassId);

	// EngineX Amm bank ranges.
	aim.amm.fovDeg = std::clamp(aim.amm.fovDeg, 5.0, 180.0);
	aim.amm.sensitivity = std::clamp(aim.amm.sensitivity, 1.0, 100.0);
	aim.amm.yScalePercent = std::clamp(aim.amm.yScalePercent, 10.0, 200.0);
	aim.amm.smoothingMs = std::clamp(aim.amm.smoothingMs, 1.0, 200.0);
	aim.amm.applyTimeMs = std::clamp(aim.amm.applyTimeMs, 1.0, 200.0);
	aim.amm.reverseDzPercent = std::clamp(aim.amm.reverseDzPercent, 0.0, 100.0);
	aim.amm.boost = std::clamp(aim.amm.boost, 1.0, 3.0);
	aim.amm.maxXPercent = std::clamp(aim.amm.maxXPercent, 5.0, 100.0);
	aim.amm.maxYPercent = std::clamp(aim.amm.maxYPercent, 5.0, 100.0);
	aim.amm.maxXCounts = std::clamp(aim.amm.maxXCounts, 10, 32000);
	aim.amm.maxYCounts = std::clamp(aim.amm.maxYCounts, 10, 32000);
	aim.amm.freedomPercent = std::clamp(aim.amm.freedomPercent, 0.0, 100.0);
	aim.amm.predictionTimeMs = std::clamp(aim.amm.predictionTimeMs, 0.0, 150.0);
	aim.amm.predictionSmoothingMs = std::clamp(aim.amm.predictionSmoothingMs, 0.0, 200.0);
	aim.amm.latencyMs = std::clamp(aim.amm.latencyMs, 0.0, 150.0);
	aim.amm.outputDeadzone = std::clamp(aim.amm.outputDeadzone, 0.0, 50.0);
	aim.amm.takeoverPercent = std::clamp(aim.amm.takeoverPercent, 100.0, 300.0);
	aim.amm.targetProcessIntervalUs = std::clamp(aim.amm.targetProcessIntervalUs, 0.0, 5000.0);
	aim.amm.focusLockMs = std::clamp(aim.amm.focusLockMs, 0.0, 600.0);
	aim.amm.focusReacquireMs = std::clamp(aim.amm.focusReacquireMs, 0.0, 800.0);
	aim.amm.focusStrictnessPercent = std::clamp(aim.amm.focusStrictnessPercent, 0.0, 100.0);
	aim.maxStick = std::clamp(aim.maxStick, 0.05f, 1.0f);
	aim.curve = std::clamp(aim.curve, 0.2f, 3.0f);
	aim.sensitivity = std::clamp(aim.sensitivity, 0.1f, 3.0f);
	aim.deadzonePx = std::clamp(aim.deadzonePx, 0.0f, 60.0f);
	aim.aimPointX = std::clamp(aim.aimPointX, 0.0f, 1.0f);
	aim.aimPointY = std::clamp(aim.aimPointY, 0.0f, 1.0f);
	aim.minConfidence = std::clamp(aim.minConfidence, 0.05f, 0.95f);
	aim.detectIntervalMs = std::clamp(aim.detectIntervalMs, 0.0f, 250.0f);

	aim.stickyStrength = std::clamp(aim.stickyStrength, 0.0f, 100.0f);
	aim.stickyRampMs = std::clamp(aim.stickyRampMs, 0.0f, 2000.0f);
	aim.stickyDistanceFalloff = std::clamp(aim.stickyDistanceFalloff, 0.0f, 100.0f);
}

void input::Profile::Save(const std::filesystem::path& path) const
{
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);

	std::ofstream file(path);
	if (!file.is_open())
		return;

	file << "; Assistance controller profile\n";
	file << "[profile]\n";
	file << "name=" << Narrow(name) << "\n";
	file << "enabled=" << (enabled ? 1 : 0) << "\n";
	file << "inner_deadzone=" << innerDeadzone << "\n";
	file << "outer_deadzone=" << outerDeadzone << "\n";
	file << "curve=" << curve << "\n";
	file << "sensitivity=" << sensitivity << "\n";
	file << "trigger_threshold=" << triggerThreshold << "\n";
	file << "invert_left_y=" << (invertLeftY ? 1 : 0) << "\n";
	file << "invert_right_y=" << (invertRightY ? 1 : 0) << "\n";
	file << "stick_to_dpad=" << (stickToDpad ? 1 : 0) << "\n";
	file << "turbo_hz=" << turboHz << "\n";
	file << "\n[remap]\n";
	for (const auto& remap : remaps)
	{
		const std::string from = MaskToName(remap.from);
		const std::string to = MaskToName(remap.to);
		if (!from.empty() && !to.empty())
			file << from << "=" << to << "\n";
	}
	file << "\n[turbo]\nbuttons=";
	for (size_t i = 0; i < turboButtons.size(); ++i)
	{
		if (i > 0)
			file << ",";
		file << MaskToName(turboButtons[i]);
	}
	file << "\n";

	const AimSettings& aim = this->aim;
	file << "\n[aimbot]\n";
	file << "enabled=" << (aim.enabled ? 1 : 0) << "\n";

	// EngineX Amm bank.
	const AmmBankConfig& bank = aim.amm;
	file << "amm_fov_deg=" << bank.fovDeg << "\n";
	file << "amm_sensitivity=" << bank.sensitivity << "\n";
	file << "amm_y_scale=" << bank.yScalePercent << "\n";
	file << "amm_smoothing_ms=" << bank.smoothingMs << "\n";
	file << "amm_apply_time_ms=" << bank.applyTimeMs << "\n";
	file << "amm_reverse_dz=" << bank.reverseDzPercent << "\n";
	file << "amm_boost=" << bank.boost << "\n";
	file << "amm_max_x=" << bank.maxXPercent << "\n";
	file << "amm_max_y=" << bank.maxYPercent << "\n";
	file << "amm_max_x_counts=" << bank.maxXCounts << "\n";
	file << "amm_max_y_counts=" << bank.maxYCounts << "\n";
	file << "amm_freedom=" << bank.freedomPercent << "\n";
	file << "amm_prediction_ms=" << bank.predictionTimeMs << "\n";
	file << "amm_prediction_smoothing_ms=" << bank.predictionSmoothingMs << "\n";
	file << "amm_latency_ms=" << bank.latencyMs << "\n";
	file << "amm_output_deadzone=" << bank.outputDeadzone << "\n";
	file << "amm_takeover=" << bank.takeoverPercent << "\n";
	file << "amm_target_interval_us=" << bank.targetProcessIntervalUs << "\n";
	file << "amm_focus_lock_ms=" << bank.focusLockMs << "\n";
	file << "amm_focus_reacquire_ms=" << bank.focusReacquireMs << "\n";
	file << "amm_focus_strictness=" << bank.focusStrictnessPercent << "\n";

	file << "fov_radius=" << aim.fovRadius << "\n";
	file << "smoothing_ms=" << aim.smoothingMs << "\n";
	file << "max_stick=" << aim.maxStick << "\n";
	file << "curve=" << aim.curve << "\n";
	file << "sensitivity=" << aim.sensitivity << "\n";
	file << "deadzone_px=" << aim.deadzonePx << "\n";
	file << "aim_point_x=" << aim.aimPointX << "\n";
	file << "aim_point_y=" << aim.aimPointY << "\n";
	file << "select_closest=" << (aim.selectClosest ? 1 : 0) << "\n";
	file << "preview_width=" << aim.previewWidth << "\n";
	file << "min_confidence=" << aim.minConfidence << "\n";
	file << "target_class=" << aim.targetClass << "\n";
	const std::string holdName = aim.holdButton == 0 ? "none" : MaskToName(aim.holdButton);
	file << "hold_button=" << (holdName.empty() ? "rs" : holdName) << "\n";
	file << "require_hold=" << (aim.requireHold ? 1 : 0) << "\n";
	file << "detect_interval_ms=" << aim.detectIntervalMs << "\n";
	file << "damping=" << aim.damping << "\n";
	file << "lead_seconds=" << aim.leadSeconds << "\n";
	file << "release_rate=" << aim.releaseRate << "\n";
	file << "lock_hold_ms=" << aim.lockHoldMs << "\n";
	file << "reverse_deadzone=" << aim.reverseDeadzone << "\n";
	file << "takeover=" << aim.takeover << "\n";
	file << "boost=" << aim.boost << "\n";
	file << "boost_ticks=" << aim.boostTicks << "\n";
	file << "max_x_percent=" << aim.maxXPercent << "\n";
	file << "max_y_percent=" << aim.maxYPercent << "\n";
	file << "output_deadzone=" << aim.outputDeadzone << "\n";
	file << "latency_ms=" << aim.latencyMs << "\n";
	file << "focus_reacquire_ms=" << aim.focusReacquireMs << "\n";
	file << "bubble_radius=" << aim.bubbleRadius << "\n";
	file << "bubble_strength=" << aim.bubbleStrength << "\n";
	for (const auto& rule : aim.classAims)
	{
		file << "class_aim=" << rule.cls << ":" << rule.xPercent << ":" << rule.yPercent
			<< ":" << rule.offsetX << ":" << rule.offsetY << "\n";
	}
	file << "far_zoom=" << aim.farZoom << "\n";
	file << "night_gain=" << aim.nightGain << "\n";
	file << "square_fov=" << (aim.squareFov ? 1 : 0) << "\n";
	{
		file << "class_priority=";
		for (size_t i = 0; i < aim.classPriority.size(); ++i)
			file << (i == 0 ? "" : ",") << aim.classPriority[i];
		file << "\n";
	}
	file << "crop_to_model=" << (aim.cropToModel ? 1 : 0) << "\n";
	file << "detect_scale=" << aim.detectScale << "\n";
	file << "detect_confidence=" << aim.detectConfidence << "\n";
	file << "nms_iou=" << aim.nmsIou << "\n";
	file << "sticky_enabled=" << (aim.stickyEnabled ? 1 : 0) << "\n";
	file << "sticky_strength=" << aim.stickyStrength << "\n";
	file << "sticky_ramp_ms=" << aim.stickyRampMs << "\n";
	file << "sticky_shoot_only=" << (aim.stickyShootOnly ? 1 : 0) << "\n";
	file << "sticky_distance_falloff=" << aim.stickyDistanceFalloff << "\n";

	file << "\n[pad]\nhide_physical=" << (hidePhysicalPads ? 1 : 0) << "\n"
		<< "merge_slots=";
	for (size_t i = 0; i < mergeSlots.size(); ++i)
		file << (i == 0 ? "" : ",") << mergeSlots[i];
	file << "\n";

	file << "\n[model]\npath=" << Narrow(modelPath) << "\n";
}

namespace {

template <typename T>
void Take(const nlohmann::json& object, const char* key, T& value)
{
	const auto it = object.find(key);
	if (it == object.end() || it->is_null())
		return;
	try
	{
		value = it->get<T>();
	}
	catch (...)
	{
	}
}

}

bool input::Profile::SaveJson(const std::filesystem::path& path, std::string& error) const
{
	try
	{
		nlohmann::json j;
		j["name"] = Narrow(name);
		j["enabled"] = enabled;
		j["inner_deadzone"] = innerDeadzone;
		j["outer_deadzone"] = outerDeadzone;
		j["curve"] = this->curve;
		j["sensitivity"] = this->sensitivity;
		j["trigger_threshold"] = triggerThreshold;
		j["invert_left_y"] = invertLeftY;
		j["invert_right_y"] = invertRightY;
		j["stick_to_dpad"] = stickToDpad;
		j["turbo_hz"] = turboHz;

		j["remaps"] = nlohmann::json::array();
		for (const auto& remap : remaps)
			j["remaps"].push_back({ {"from", remap.from}, {"to", remap.to} });

		j["turbo_buttons"] = turboButtons;
		j["hide_physical"] = hidePhysicalPads;
		j["merge_slots"] = mergeSlots;
		j["model"] = Narrow(modelPath);

		const AimSettings& a = aim;
		nlohmann::json& aimJson = j["aim"];
		aimJson["enabled"] = a.enabled;
		aimJson["fov_radius"] = a.fovRadius;
		aimJson["smoothing_ms"] = a.smoothingMs;
		aimJson["boost"] = a.boost;
		aimJson["boost_ticks"] = a.boostTicks;
		aimJson["max_x_percent"] = a.maxXPercent;
		aimJson["max_y_percent"] = a.maxYPercent;
		aimJson["output_deadzone"] = a.outputDeadzone;
		aimJson["latency_ms"] = a.latencyMs;
		aimJson["focus_reacquire_ms"] = a.focusReacquireMs;
		aimJson["bubble_radius"] = a.bubbleRadius;
		aimJson["bubble_strength"] = a.bubbleStrength;
		aimJson["max_stick"] = a.maxStick;
		aimJson["curve"] = a.curve;
		aimJson["sensitivity"] = a.sensitivity;
		aimJson["deadzone_px"] = a.deadzonePx;
		aimJson["aim_point_y"] = a.aimPointY;
		aimJson["min_confidence"] = a.minConfidence;
		aimJson["aim_point_x"] = a.aimPointX;
		aimJson["target_class"] = a.targetClass;
		aimJson["select_closest"] = a.selectClosest;
		aimJson["hold_button"] = a.holdButton;
		aimJson["require_hold"] = a.requireHold;
		aimJson["detect_interval_ms"] = a.detectIntervalMs;
		aimJson["damping"] = a.damping;
		aimJson["lead_seconds"] = a.leadSeconds;
		aimJson["release_rate"] = a.releaseRate;
		aimJson["lock_hold_ms"] = a.lockHoldMs;
		aimJson["reverse_deadzone"] = a.reverseDeadzone;
		aimJson["takeover"] = a.takeover;
		aimJson["far_zoom"] = a.farZoom;
		aimJson["night_gain"] = a.nightGain;
		aimJson["square_fov"] = a.squareFov;
		aimJson["class_priority"] = a.classPriority;
		aimJson["crop_to_model"] = a.cropToModel;
		aimJson["detect_scale"] = a.detectScale;
		aimJson["detect_confidence"] = a.detectConfidence;
		aimJson["nms_iou"] = a.nmsIou;
		aimJson["sticky_enabled"] = a.stickyEnabled;
		aimJson["sticky_strength"] = a.stickyStrength;
		aimJson["sticky_ramp_ms"] = a.stickyRampMs;
		aimJson["sticky_shoot_only"] = a.stickyShootOnly;
		aimJson["sticky_distance_falloff"] = a.stickyDistanceFalloff;

		aimJson["class_aims"] = nlohmann::json::array();
		for (const auto& rule : a.classAims)
		{
			aimJson["class_aims"].push_back({
				{"cls", rule.cls},
				{"x_percent", rule.xPercent},
				{"y_percent", rule.yPercent},
				{"offset_x", rule.offsetX},
				{"offset_y", rule.offsetY},
			});
		}

		std::error_code ec;
		std::filesystem::create_directories(path.parent_path(), ec);

		std::ofstream file(path);
		if (!file.is_open())
		{
			error = "could not open " + path.string();
			return false;
		}

		file << j.dump(2);
		return true;
	}
	catch (const std::exception& exception)
	{
		error = exception.what();
		return false;
	}
}

bool input::Profile::LoadJson(const std::filesystem::path& path, std::string& error)
{
	try
	{
		std::ifstream file(path);
		if (!file.is_open())
		{
			error = "could not open " + path.string();
			return false;
		}

		nlohmann::json j;
		file >> j;
		if (!j.is_object())
		{
			error = "config is not a JSON object";
			return false;
		}

		std::string nameValue = Narrow(name);
		Take(j, "name", nameValue);
		name = Widen(nameValue);

		Take(j, "enabled", enabled);
		Take(j, "inner_deadzone", innerDeadzone);
		Take(j, "outer_deadzone", outerDeadzone);
		Take(j, "curve", curve);
		Take(j, "sensitivity", sensitivity);
		Take(j, "trigger_threshold", triggerThreshold);
		Take(j, "invert_left_y", invertLeftY);
		Take(j, "invert_right_y", invertRightY);
		Take(j, "stick_to_dpad", stickToDpad);
		Take(j, "turbo_hz", turboHz);
		Take(j, "hide_physical", hidePhysicalPads);
		Take(j, "merge_slots", mergeSlots);

		std::string modelValue = Narrow(modelPath);
		Take(j, "model", modelValue);
		modelPath = Widen(modelValue);

		if (const auto it = j.find("turbo_buttons"); it != j.end() && it->is_array())
			turboButtons = it->get<std::vector<uint32_t>>();

		remaps.clear();
		if (const auto it = j.find("remaps"); it != j.end() && it->is_array())
		{
			for (const auto& entry : *it)
			{
				Remap remap;
				Take(entry, "from", remap.from);
				Take(entry, "to", remap.to);
				remaps.push_back(remap);
			}
		}

		if (const auto it = j.find("aim"); it != j.end() && it->is_object())
		{
			const nlohmann::json& a = *it;
			AimSettings& aim = this->aim;
			Take(a, "enabled", aim.enabled);
			Take(a, "fov_radius", aim.fovRadius);
			Take(a, "smoothing_ms", aim.smoothingMs);
			Take(a, "boost", aim.boost);
			Take(a, "boost_ticks", aim.boostTicks);
			Take(a, "max_x_percent", aim.maxXPercent);
			Take(a, "max_y_percent", aim.maxYPercent);
			Take(a, "output_deadzone", aim.outputDeadzone);
			Take(a, "latency_ms", aim.latencyMs);
			Take(a, "focus_reacquire_ms", aim.focusReacquireMs);
			Take(a, "bubble_radius", aim.bubbleRadius);
			Take(a, "bubble_strength", aim.bubbleStrength);
			Take(a, "max_stick", aim.maxStick);
			Take(a, "curve", aim.curve);
			Take(a, "sensitivity", aim.sensitivity);
			Take(a, "deadzone_px", aim.deadzonePx);
			Take(a, "aim_point_y", aim.aimPointY);
			Take(a, "min_confidence", aim.minConfidence);
			Take(a, "aim_point_x", aim.aimPointX);
			Take(a, "target_class", aim.targetClass);
			Take(a, "select_closest", aim.selectClosest);
			Take(a, "hold_button", aim.holdButton);
			Take(a, "require_hold", aim.requireHold);
			Take(a, "detect_interval_ms", aim.detectIntervalMs);
			Take(a, "damping", aim.damping);
			Take(a, "lead_seconds", aim.leadSeconds);
			Take(a, "release_rate", aim.releaseRate);
			Take(a, "lock_hold_ms", aim.lockHoldMs);
			Take(a, "reverse_deadzone", aim.reverseDeadzone);
			Take(a, "takeover", aim.takeover);
			Take(a, "far_zoom", aim.farZoom);
			Take(a, "night_gain", aim.nightGain);
			Take(a, "square_fov", aim.squareFov);
			Take(a, "class_priority", aim.classPriority);
			Take(a, "crop_to_model", aim.cropToModel);
			Take(a, "detect_scale", aim.detectScale);
			Take(a, "detect_confidence", aim.detectConfidence);
			Take(a, "nms_iou", aim.nmsIou);
			Take(a, "sticky_enabled", aim.stickyEnabled);
			Take(a, "sticky_strength", aim.stickyStrength);
			Take(a, "sticky_ramp_ms", aim.stickyRampMs);
			Take(a, "sticky_shoot_only", aim.stickyShootOnly);
			Take(a, "sticky_distance_falloff", aim.stickyDistanceFalloff);

			aim.classAims.clear();
			if (const auto rules = a.find("class_aims"); rules != a.end() && rules->is_array())
			{
				for (const auto& entry : *rules)
				{
					AimSettings::ClassAim rule;
					Take(entry, "cls", rule.cls);
					Take(entry, "x_percent", rule.xPercent);
					Take(entry, "y_percent", rule.yPercent);
					Take(entry, "offset_x", rule.offsetX);
					Take(entry, "offset_y", rule.offsetY);
					aim.classAims.push_back(rule);
				}
			}
		}

		Normalize();
		return true;
	}
	catch (const std::exception& exception)
	{
		error = exception.what();
		return false;
	}
}

input::PadState input::PadTransformer::Apply(const PadState& in, float dtSeconds)
{
	PadState out = in;
	const Profile& profile = profile_;

	const float leftTriggerNorm = in.leftTrigger / 255.0f;
	const float rightTriggerNorm = in.rightTrigger / 255.0f;

	// Build a mask that treats triggers as digital inputs for remapping.
	uint32_t inMask = in.buttons;
	if (leftTriggerNorm > profile.triggerThreshold)
		inMask |= kMaskLeftTrigger;
	if (rightTriggerNorm > profile.triggerThreshold)
		inMask |= kMaskRightTrigger;

	uint32_t outMask = inMask;
	bool leftTriggerConsumed = false;
	bool rightTriggerConsumed = false;

	for (const auto& remap : profile.remaps)
	{
		if ((inMask & remap.from) == 0 || remap.from == remap.to)
			continue;

		outMask &= ~remap.from;
		outMask |= remap.to;

		if (remap.from == kMaskLeftTrigger)
			leftTriggerConsumed = true;
		if (remap.from == kMaskRightTrigger)
			rightTriggerConsumed = true;
	}

	if (profile.enabled && !profile.turboButtons.empty())
	{
		turboPhase_ += dtSeconds * profile.turboHz;
		turboPhase_ -= std::floor(turboPhase_);

		if (turboPhase_ >= 0.5f)
		{
			for (uint32_t mask : profile.turboButtons)
				outMask &= ~mask;
		}
	}

	int16_t lx = in.leftX;
	int16_t ly = profile.invertLeftY ? InvertAxis(in.leftY) : in.leftY;
	int16_t rx = in.rightX;
	int16_t ry = profile.invertRightY ? InvertAxis(in.rightY) : in.rightY;

	ApplyStick(lx, ly, profile.innerDeadzone, profile.outerDeadzone, profile.curve, profile.sensitivity);
	ApplyStick(rx, ry, profile.innerDeadzone, profile.outerDeadzone, profile.curve, profile.sensitivity);

	if (profile.stickToDpad)
	{
		constexpr int16_t threshold = 16000;
		if (ly >= threshold) outMask |= XINPUT_GAMEPAD_DPAD_UP;
		if (ly <= -threshold) outMask |= XINPUT_GAMEPAD_DPAD_DOWN;
		if (lx >= threshold) outMask |= XINPUT_GAMEPAD_DPAD_RIGHT;
		if (lx <= -threshold) outMask |= XINPUT_GAMEPAD_DPAD_LEFT;
	}

	out.leftX = lx;
	out.leftY = ly;
	out.rightX = rx;
	out.rightY = ry;
	out.buttons = static_cast<uint16_t>(outMask & 0xFFFF);

	out.leftTrigger = leftTriggerConsumed
		? 0
		: ApplyTrigger(in.leftTrigger, profile.triggerThreshold, profile.sensitivity);
	out.rightTrigger = rightTriggerConsumed
		? 0
		: ApplyTrigger(in.rightTrigger, profile.triggerThreshold, profile.sensitivity);

	if (outMask & kMaskLeftTrigger)
		out.leftTrigger = 255;
	if (outMask & kMaskRightTrigger)
		out.rightTrigger = 255;

	return out;
}
