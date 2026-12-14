#pragma once

#include "detect/YoloDetector.h"
#include "input/PadState.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace input {

// ---------------------------------------------------------------------------
// Parameter model ported 1:1 from EngineX.Amm (EngineX_full):
//   AmmClassRule, AmmPriorityLevel, AmmBankConfig, AmmReceiverParams.
// Names, defaults and ranges follow their decompiled model.
// ---------------------------------------------------------------------------

// Per-class aim rule: aim point as a fraction of the box plus pixel offsets,
// an optional bubble around the aim point and the class rule mode.
struct AmmClassRule
{
	int cls = 0;
	int mode = 1;
	double aimXPercent = 50.0;
	double aimYPercent = 80.0;
	int aimOffsetX = 0;
	int aimOffsetY = 0;
	int bubbleX = 0;
	int bubbleY = 0;
	int bubbleStrength = 0;

	bool IsDefaultPreset() const
	{
		return mode == 1 && aimXPercent == 50.0 && aimYPercent == 80.0 &&
			aimOffsetX == 0 && aimOffsetY == 0 &&
			bubbleX == 0 && bubbleY == 0 && bubbleStrength == 0;
	}
};

// One priority tier: class ids that rank equally, best tier first.
struct AmmPriorityLevel
{
	std::vector<int> classIds;
};

// The full bank of aim settings, as their menu edits it.
struct AmmBankConfig
{
	static constexpr int MaxClassId = 79;
	static constexpr int DefaultDpi = 3200;

	double sensitivity = 25.0;
	double fovDeg = 90.0;
	double yScalePercent = 100.0;
	double smoothingMs = 20.0;
	double applyTimeMs = 20.0;
	double reverseDzPercent = 0.0;
	double boost = 1.0;
	double maxXPercent = 100.0;
	double maxYPercent = 100.0;
	int maxXCounts = 100;
	int maxYCounts = 100;
	double freedomPercent = 100.0;
	double predictionTimeMs = 0.0;
	double predictionSmoothingMs = 20.0;
	double latencyMs = 0.0;
	double outputDeadzone = 0.0;
	double takeoverPercent = 142.0;
	double targetProcessIntervalUs = 0.0;
	double focusLockMs = 250.0;
	double focusReacquireMs = 250.0;
	double focusStrictnessPercent = 100.0;

	std::vector<AmmClassRule> classRules;
	std::vector<AmmPriorityLevel> priorityLevels;
	std::vector<double> adsFovSlots{ 60.0, 50.0, 40.0, 30.0, 20.0 };
};

// Parameters handed to the receiver each tick. Their native receiver takes this
// struct verbatim; the values are derived from the bank above.
struct AmmReceiverParams
{
	double smoothingDivisor = 33.0;
	int latencyTicks = 0;
	int boostTicks = 1;
	double predictionTimeMs = 0.0;
	double predictionSmoothing = 15.0;
	int bubbleX = 0;
	int bubbleY = 0;
	int bubbleStrength = 0;
	double limitX = 100.0;
	double limitY = 100.0;
	double reverseDzPercent = 0.0;
	double outputDeadzone = 0.0;
	double freedomPercent = 100.0;
	int manualReductionMode = 0;
	double takeoverPercent = 142.0;
	double applyTimeMs = 33.0;

	static AmmReceiverParams Defaults()
	{
		return AmmReceiverParams{};
	}
};

// All tunables for the aim assist. The aim itself is driven by amm; the fields
// below it are the detection and pad-integration settings Assistance needs.
struct AimSettings
{
	bool enabled = true;

	AmmBankConfig amm;

	// Where the aim point sits inside a box, as a fraction of its width and
	// height. Used when no class rule overrides it, so the overlay, targeting
	// and the controller all aim at the same pixel.
	float aimPointX = 0.5f;
	float aimPointY = 0.8f;

	// FOV circle radius in capture pixels (mirrors amm.fovDeg).
	float fovRadius = 150.0f;

	// Legacy mirror of the old controller settings. The aim maths no longer use
	// them - they are kept so the Direct2D fallback panel and older profile keys
	// still load - and they default to the matching bank values.
	float smoothingMs = 20.0f;
	float applyTimeMs = 20.0f;
	float boost = 1.0f;
	int boostTicks = 1;
	float maxStick = 0.45f;
	float curve = 1.0f;
	float sensitivity = 1.0f;
	float deadzonePx = 4.0f;
	float damping = 0.45f;
	float leadSeconds = 0.04f;
	float releaseRate = 2.5f;
	float lockHoldMs = 250.0f;
	float reverseDeadzone = 1.25f;
	float takeover = 1.42f;
	float maxXPercent = 100.0f;
	float maxYPercent = 100.0f;
	float outputDeadzone = 0.0f;
	float latencyMs = 0.0f;
	float focusReacquireMs = 250.0f;
	float bubbleRadius = 0.0f;
	float bubbleStrength = 0.0f;

	struct ClassAim
	{
		int cls = 0;
		float xPercent = 0.5f;
		float yPercent = 0.8f;
		float offsetX = 0.0f;
		float offsetY = 0.0f;
	};
	std::vector<ClassAim> classAims;

	// Extra sticky target control on top of their model.
	bool stickyEnabled = false;
	float stickyStrength = 60.0f;
	float stickyRampMs = 500.0f;
	bool stickyShootOnly = false;
	float stickyDistanceFalloff = 0.0f;

	// Detection region and thresholds.
	bool cropToModel = true;
	float detectScale = 1.0f;
	float farZoom = 0.75f;
	float nightGain = 0.6f;
	bool squareFov = false;

	// Targeting filters.
	float minConfidence = 0.45f;
	int targetClass = -1;
	bool selectClosest = false;
	uint32_t holdButton = XINPUT_GAMEPAD_RIGHT_THUMB;
	bool requireHold = false;
	std::vector<int> classPriority;

	float detectIntervalMs = 33.0f;
	float detectConfidence = 0.05f;
	float nmsIou = 0.45f;

	// Preview width in the menu (capture view), 200..900 px.
	float previewWidth = 420.0f;

	// Pixels per degree of FOV. 90 degrees is the 150px FOV this app has always
	// used, so their default 90 maps onto the familiar radius instead of
	// blowing the detection region up to the whole screen.
	static constexpr float PixelsPerDegree = 150.0f / 90.0f;

	void SyncFovFromDegrees() { fovRadius = static_cast<float>(amm.fovDeg) * PixelsPerDegree; }
	void SyncDegreesFromFov() { amm.fovDeg = fovRadius / PixelsPerDegree; }

	AmmReceiverParams ReceiverParamsForClass(int classId) const;
	const AmmClassRule* ClassRule(int classId) const;
	std::pair<float, float> AimPointForClass(const detect::Box& box) const;
};

// Picks a target from the latest detections and emits a smoothed correction
// vector that is blended into the user's right stick before it reaches the
// virtual pad.
class AimController
{
public:
	void SetSettings(const AimSettings& settings) { settings_ = settings; }
	const AimSettings& Settings() const { return settings_; }

	// Feed a fresh detection batch (capture pixel coordinates). Selects or
	// keeps the locked target. Call once per frame.
	void OnDetections(const std::vector<detect::Box>& boxes, int captureWidth, int captureHeight,
		float dtSeconds);

	// Blends the aim correction into the user state's right stick and returns
	// the modified state. The left stick, triggers and buttons pass through.
	PadState Apply(const PadState& user, float dtSeconds);

	bool HasTarget() const { return hasTarget_; }
	// Only a freshly sighted target is drawable: during the coast window the
	// lock is kept for identity, but the box is not shown and not aimed at.
	const detect::Box* Target() const { return hasTarget_ && !stale_ ? &targetBox_ : nullptr; }
	int TargetIndex() const { return targetIndex_; }
	float TargetDistancePx() const { return targetDistance_; }

	// Current smoothed correction, in stick units (-32767 .. 32767), after
	// shaping. Zero when no correction is being emitted.
	float AimX() const { return aimX_; }
	float AimY() const { return aimY_; }

	// Pipeline latency (capture age + inference) used to advance prediction.
	void SetMeasuredLatencySeconds(float seconds)
	{
		measuredLatencySeconds_ = seconds > 0.0f ? seconds : 0.0f;
	}

	// Clears the locked target and the smoothed vector (model swap, disable).
	void Reset();

private:
	bool MatchesFilter(const detect::Box& box) const;
	static float IoU(const detect::Box& a, const detect::Box& b);
	std::pair<float, float> AimPoint(const detect::Box& box) const;

	AimSettings settings_;

	detect::Box targetBox_{};
	int targetIndex_ = -1;
	bool hasTarget_ = false;
	float targetDistance_ = 0.0f;

	int captureWidth_ = 0;
	int captureHeight_ = 0;

	// Smoothed correction in stick units (already sign- and magnitude-shaped).
	float aimX_ = 0.0f;
	float aimY_ = 0.0f;

	// Previous error, for lead prediction and damping.
	float previousErrorX_ = 0.0f;
	float previousErrorY_ = 0.0f;
	float previousDistance_ = 0.0f;
	bool havePrevious_ = false;

	// The box the current correction was computed from. The step is held until
	// the next inference frame arrives instead of being recomputed every render
	// tick: the camera lags the capture, so re-applying a stale error is what
	// drove the aim past the target and back.
	detect::Box batchBox_{};
	bool haveBatch_ = false;
	float batchDistance_ = 0.0f;
	float sinceBatch_ = 0.0f;

	// Target velocity, used to coast the lock through detection gaps.
	float velocityX_ = 0.0f;
	float velocityY_ = 0.0f;
	bool haveVelocity_ = false;
	float lostSeconds_ = 0.0f;

	// Acquisition confirmation: a weak/far candidate has to be seen on
	// consecutive frames before it becomes the lock, so noise cannot acquire.
	detect::Box pendingBox_{};
	int pendingHits_ = 0;

	// Ticks since the current lock was acquired, for the initial boost.
	int ticksSinceLock_ = 0;
	float measuredLatencySeconds_ = 0.0f;

	// Time-ramped sticky gain (1x .. peak) applied to the correction while the
	// target stays under the crosshair; decays back to 1x when it is lost.
	float stickyGain_ = 1.0f;

	// True when no detection matched this update; the lock is coasted for
	// association only, with the aim output and the box suppressed.
	bool stale_ = false;
};

}
