#include "input/AimAssist.h"

#include "detect/YoloDetector.h"

#include <algorithm>
#include <cmath>

namespace input {

namespace {

int16_t ClampStick(float value)
{
	return static_cast<int16_t>(std::clamp(static_cast<long long>(std::lround(value)), -32767LL, 32767LL));
}

float LerpFactor(float dtSeconds, float timeConstantMs)
{
	const float tau = std::max(0.001f, timeConstantMs / 1000.0f);
	return std::clamp(1.0f - std::exp(-std::max(0.0f, dtSeconds) / tau), 0.0f, 1.0f);
}

}

const AmmClassRule* AimSettings::ClassRule(int classId) const
{
	for (const auto& rule : amm.classRules)
	{
		if (rule.cls == classId)
			return &rule;
	}
	return nullptr;
}

std::pair<float, float> AimSettings::AimPointForClass(const detect::Box& box) const
{
	float fractionX = aimPointX;
	float fractionY = aimPointY;
	float offsetX = 0.0f;
	float offsetY = 0.0f;

	if (const AmmClassRule* rule = ClassRule(box.classId))
	{
		fractionX = static_cast<float>(rule->aimXPercent / 100.0);
		fractionY = static_cast<float>(rule->aimYPercent / 100.0);
		offsetX = static_cast<float>(rule->aimOffsetX);
		offsetY = static_cast<float>(rule->aimOffsetY);
	}

	return std::pair<float, float>(
		box.x + box.w * fractionX + offsetX,
		box.y + box.h * fractionY + offsetY);
}

AmmReceiverParams AimSettings::ReceiverParamsForClass(int classId) const
{
	AmmReceiverParams p = AmmReceiverParams::Defaults();

	p.smoothingDivisor = std::max(0.1, amm.smoothingMs);
	p.applyTimeMs = std::max(0.1, amm.applyTimeMs);
	p.latencyTicks = static_cast<int>(std::lround(amm.latencyMs / std::max(1.0, amm.applyTimeMs)));
	p.boostTicks = 1;
	p.predictionTimeMs = amm.predictionTimeMs;
	p.predictionSmoothing = amm.predictionSmoothingMs;
	p.limitX = amm.maxXPercent;
	p.limitY = amm.maxYPercent;
	p.reverseDzPercent = amm.reverseDzPercent;
	p.outputDeadzone = amm.outputDeadzone;
	p.freedomPercent = amm.freedomPercent;
	p.takeoverPercent = amm.takeoverPercent;

	if (const AmmClassRule* rule = ClassRule(classId))
	{
		p.bubbleX = rule->bubbleX;
		p.bubbleY = rule->bubbleY;
		p.bubbleStrength = rule->bubbleStrength;
	}

	return p;
}

bool AimController::MatchesFilter(const detect::Box& box) const
{
	if (box.score < settings_.minConfidence)
		return false;
	// Out-of-range ids are treated as "any class" so a bad profile value can
	// never stop the lock from acquiring.
	if (settings_.targetClass >= 0
		&& settings_.targetClass <= AmmBankConfig::MaxClassId
		&& box.classId != settings_.targetClass)
		return false;
	return true;
}

float AimController::IoU(const detect::Box& a, const detect::Box& b)
{
	const float left = (std::max)(a.x, b.x);
	const float top = (std::max)(a.y, b.y);
	const float right = (std::min)(a.x + a.w, b.x + b.w);
	const float bottom = (std::min)(a.y + a.h, b.y + b.h);

	const float intersection = (std::max)(0.0f, right - left) * (std::max)(0.0f, bottom - top);
	if (intersection <= 0.0f)
		return 0.0f;

	const float unionArea = a.w * a.h + b.w * b.h - intersection;
	if (unionArea <= 0.0f)
		return 0.0f;

	return intersection / unionArea;
}

std::pair<float, float> AimController::AimPoint(const detect::Box& box) const
{
	return settings_.AimPointForClass(box);
}

void AimController::OnDetections(const std::vector<detect::Box>& boxes, int captureWidth,
	int captureHeight, float dtSeconds)
{
	captureWidth_ = captureWidth;
	captureHeight_ = captureHeight;

	if (!settings_.enabled || captureWidth <= 0 || captureHeight <= 0)
	{
		Reset();
		return;
	}

	const float centerX = captureWidth * 0.5f;
	const float centerY = captureHeight * 0.5f;
	const float fovLimit = settings_.fovRadius * 1.05f;
	const float dt = (std::max)(dtSeconds, 0.0f);

	auto aimPoint = [this](const detect::Box& box) { return AimPoint(box); };

	auto distanceFromCrosshair = [&](const detect::Box& box)
	{
		const auto point = aimPoint(box);
		const float dx = point.first - centerX;
		const float dy = point.second - centerY;
		return std::sqrt(dx * dx + dy * dy);
	};

	auto isFarTarget = [&](const detect::Box& box)
	{
		return (std::max)(box.w, box.h) < settings_.fovRadius * 0.35f;
	};

	auto boxDistance = [](const detect::Box& a, const detect::Box& b)
	{
		const float ax = a.x + a.w * 0.5f;
		const float ay = a.y + a.h * 0.5f;
		const float bx = b.x + b.w * 0.5f;
		const float by = b.y + b.h * 0.5f;
		return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
	};

	auto lockSeconds = [&](const detect::Box& box)
	{
		const float seconds = static_cast<float>(settings_.amm.focusLockMs / 1000.0);
		return isFarTarget(box) ? seconds * 1.6f : seconds;
	};

	auto insideFov = [&](const detect::Box& box)
	{
		const auto point = aimPoint(box);
		const float dx = point.first - centerX;
		const float dy = point.second - centerY;
		return settings_.squareFov
			? (std::fabs(dx) <= fovLimit && std::fabs(dy) <= fovLimit)
			: (dx * dx + dy * dy <= fovLimit * fovLimit);
	};

	if (boxes.empty())
	{
		if (hasTarget_)
		{
			lostSeconds_ += dt;
			const float focusLimit = lockSeconds(targetBox_)
				+ static_cast<float>(settings_.amm.focusReacquireMs / 1000.0);
			if (lostSeconds_ <= focusLimit)
			{
				stale_ = true;
				targetIndex_ = -1;
				targetDistance_ = distanceFromCrosshair(targetBox_);
				return;
			}
		}

		hasTarget_ = false;
		stale_ = false;
		targetIndex_ = -1;
		lostSeconds_ = 0.0f;
		pendingHits_ = 0;
		return;
	}

	if (!hasTarget_)
	{
		const detect::Box& box = boxes.front();
		if (!MatchesFilter(box) || !insideFov(box))
		{
			pendingHits_ = 0;
			hasTarget_ = false;
			targetIndex_ = -1;
			return;
		}

		const float reattach = (std::max)(10.0f, 1.1f * (std::max)(box.w, box.h));
		if (pendingHits_ > 0 && boxDistance(box, pendingBox_) <= reattach)
			++pendingHits_;
		else
			pendingHits_ = 1;

		pendingBox_ = box;

		const int confirmations = isFarTarget(box) ? 2 : 1;
		if (pendingHits_ < confirmations)
		{
			hasTarget_ = false;
			targetIndex_ = -1;
			return;
		}

		targetBox_ = box;
		targetIndex_ = 0;
		hasTarget_ = true;
		stale_ = false;
		lostSeconds_ = 0.0f;
		pendingHits_ = 0;
		ticksSinceLock_ = 0;
		targetDistance_ = distanceFromCrosshair(box);
		return;
	}

	int match = -1;
	float bestNormalised = 1e9f;

	for (int i = 0; i < static_cast<int>(boxes.size()); ++i)
	{
		const detect::Box& box = boxes[i];
		if (box.classId != targetBox_.classId)
			continue;

		if (box.score < settings_.minConfidence * 0.8f)
			continue;

		const auto previous = aimPoint(targetBox_);
		const auto current = aimPoint(box);
		const float dx = current.first - previous.first;
		const float dy = current.second - previous.second;
		const float size = (std::max)(8.0f, (std::max)(box.w, box.h));
		const float normalised = std::sqrt(dx * dx + dy * dy) / size;

		if (normalised < bestNormalised)
		{
			bestNormalised = normalised;
			match = i;
		}
	}

	const float associationLimit = isFarTarget(targetBox_) ? 2.6f : 1.6f;
	if (match >= 0 && bestNormalised <= associationLimit)
	{
		targetBox_ = boxes[match];
		targetIndex_ = match;
		hasTarget_ = true;
		stale_ = false;
		lostSeconds_ = 0.0f;
		targetDistance_ = distanceFromCrosshair(targetBox_);
		return;
	}

	lostSeconds_ += dt;
	const float reacquireSeconds = static_cast<float>(
		(settings_.amm.focusLockMs + settings_.amm.focusReacquireMs) / 1000.0);
	if (lostSeconds_ <= reacquireSeconds)
	{
		stale_ = true;
		targetIndex_ = -1;
		targetDistance_ = distanceFromCrosshair(targetBox_);
		return;
	}

	hasTarget_ = false;
	stale_ = false;
	targetIndex_ = -1;
	lostSeconds_ = 0.0f;
}

// Proportional controller. Each tick moves a fraction of the *remaining* error
// toward the aim point, so the correction can never overshoot the target: as
// the error shrinks the step shrinks with it. No capture/inference latency is
// compensated for - only the configured prediction time - because adding the
// measured latency made the correction lead past the target and swing back.
PadState AimController::Apply(const PadState& user, float dtSeconds)
{
	PadState out = user;

	if (!settings_.enabled || !user.connected)
	{
		stickyGain_ = 1.0f;
		aimX_ = 0.0f;
		aimY_ = 0.0f;
		return out;
	}

	constexpr uint32_t kLeftTriggerMask = 1u << 16;
	constexpr uint32_t kRightTriggerMask = 1u << 17;
	constexpr uint8_t kTriggerThreshold = 30;

	bool holdPressed = settings_.holdButton == 0
		|| (user.buttons & settings_.holdButton) != 0;
	if ((settings_.holdButton & kRightTriggerMask) != 0
		&& user.rightTrigger > kTriggerThreshold)
		holdPressed = true;
	if ((settings_.holdButton & kLeftTriggerMask) != 0
		&& user.leftTrigger > kTriggerThreshold)
		holdPressed = true;

	const bool holding = !settings_.requireHold || holdPressed;

	const AmmBankConfig& bank = settings_.amm;
	const AmmReceiverParams params = settings_.ReceiverParamsForClass(
		hasTarget_ ? targetBox_.classId : -1);

	const float dt = std::max(0.0f, dtSeconds);

	// Time since the correction was last computed from a real detection.
	sinceBatch_ += dt;

	float desiredX = 0.0f;
	float desiredY = 0.0f;
	float tickDistance = 0.0f;
	bool engaged = false;
	const bool activeTarget = holding && hasTarget_ && !stale_
		&& captureWidth_ > 0 && captureHeight_ > 0 && dt > 1e-5f;

	if (activeTarget)
	{
		const float centerX = captureWidth_ * 0.5f;
		const float centerY = captureHeight_ * 0.5f;

		const auto point = AimPoint(targetBox_);
		float errorX = point.first - centerX;
		float errorY = point.second - centerY;

		const float distance = std::sqrt(errorX * errorX + errorY * errorY);
		tickDistance = distance;

		// Only a new inference frame means the target actually moved. Compare the
		// box with the one the held correction was computed from.
		const float boxMove = (std::max)((std::max)(
			std::fabs(targetBox_.x - batchBox_.x), std::fabs(targetBox_.y - batchBox_.y)),
			(std::max)(std::fabs(targetBox_.w - batchBox_.w), std::fabs(targetBox_.h - batchBox_.h)));
		// The timeout also covers a box that is not moving on screen: never hold
		// a command indefinitely, recompute at least every ~60 ms.
		const bool newBatch = !haveBatch_ || boxMove > 0.3f || sinceBatch_ > 0.06f;

		// Interval between inference frames, used as the control period.
		const float interval = std::clamp(sinceBatch_, 0.006f, 0.05f);

		// Prediction is opt-in only (PredictionTimeMs); the pipeline latency is
		// deliberately not added, it is what caused the left/right sway.
		const float lead = std::clamp(static_cast<float>(bank.predictionTimeMs / 1000.0), 0.0f, 0.15f);
		if (lead > 0.0f && havePrevious_)
		{
			const float alpha = LerpFactor(dt, static_cast<float>(params.predictionSmoothing));
			const float velocityX = std::clamp((errorX - previousErrorX_) / dt, -6000.0f, 6000.0f);
			const float velocityY = std::clamp((errorY - previousErrorY_) / dt, -6000.0f, 6000.0f);

			velocityX_ += (velocityX - velocityX_) * alpha;
			velocityY_ += (velocityY - velocityY_) * alpha;

			// Never lead further than the error itself, so a noisy velocity
			// cannot push the aim beyond the target.
			errorX += std::clamp(velocityX_ * lead, -distance, distance);
			errorY += std::clamp(velocityY_ * lead, -distance, distance);
		}
		else
		{
			velocityX_ = 0.0f;
			velocityY_ = 0.0f;
		}

		previousErrorX_ = point.first - centerX;
		previousErrorY_ = point.second - centerY;
		havePrevious_ = true;

		// Settle inside the reverse deadzone instead of hunting around it.
		const float settlePx = static_cast<float>(params.reverseDzPercent / 100.0) * settings_.fovRadius;

		if (distance <= settlePx)
		{
			desiredX = 0.0f;
			desiredY = 0.0f;
			engaged = true;
		}
		else if (newBatch)
		{
			// Pixels to stick units: the FOV edge maps to full travel.
			const float unitsPerPixel = 32767.0f / (std::max)(1.0f, settings_.fovRadius);

			const float sensitivity = std::clamp(static_cast<float>(bank.sensitivity / 25.0), 0.05f, 8.0f);
			const float yScale = std::clamp(static_cast<float>(bank.yScalePercent / 100.0), 0.1f, 2.0f);

			// One step per inference frame, timed by the interval between frames.
			const float tau = std::clamp(static_cast<float>(bank.smoothingMs / 1000.0), 0.006f, 0.4f);
			float step = 1.0f - std::exp(-interval / tau);

			// Damping: if the error is already shrinking, the camera is still
			// catching up with the last command, so stop pushing and let it land.
			if (haveBatch_ && distance < batchDistance_ * 0.98f)
				step *= 0.55f;

			// Boost only right after acquisition.
			if (ticksSinceLock_ < (std::max)(1, params.boostTicks))
				step *= std::max(1.0f, static_cast<float>(bank.boost));

			// Sticky and bubble act as small gains on the same step.
			if (settings_.stickyEnabled)
			{
				const float targetSize = (std::max)(targetBox_.w, targetBox_.h);
				const float onTargetRadius = targetSize * 2.0f + 40.0f;
				if (distance <= onTargetRadius)
				{
					const float strength01 = std::clamp(settings_.stickyStrength, 0.0f, 100.0f);
					const float peak = 1.0f + strength01 / 50.0f;
					const float falloff = std::clamp(settings_.stickyDistanceFalloff / 100.0f, 0.0f, 1.0f);
					const float sizeRef = (std::max)(1.0f, settings_.fovRadius * 0.5f);
					const float farFactor = std::clamp(1.0f - targetSize / sizeRef, 0.0f, 1.0f);
					const float peakGain = 1.0f + (peak - 1.0f) * (1.0f - falloff * farFactor);

					const float rampSeconds = std::clamp(settings_.stickyRampMs, 0.0f, 2000.0f) / 1000.0f;
					const float rate = rampSeconds <= 0.001f
						? 1e9f
						: (peakGain - 1.0f) / rampSeconds;
					stickyGain_ = std::clamp(stickyGain_ + rate * dt, 1.0f, (std::max)(1.0f, peakGain));

					if (!(settings_.stickyShootOnly && user.rightTrigger <= kTriggerThreshold))
						step *= stickyGain_;
				}
			}

			if (params.bubbleStrength > 0)
			{
				const float bx = static_cast<float>(params.bubbleX);
				const float by = static_cast<float>(params.bubbleY);
				const float radius = std::sqrt(bx * bx + by * by);
				if (radius <= 0.0f || distance <= radius)
					step *= 1.0f + std::clamp(params.bubbleStrength / 100.0f, 0.0f, 2.0f);
			}

			// Never take a step bigger than the remaining error, and never
			// snap the whole way in one tick: this is what stops the overshoot
			// and the left/right oscillation.
			step = std::clamp(step, 0.0f, 0.85f);

			desiredX = errorX * unitsPerPixel * step * sensitivity;
			desiredY = errorY * unitsPerPixel * step * sensitivity * yScale;

			const float maxX = std::clamp(static_cast<float>(params.limitX / 100.0), 0.01f, 1.0f) * 32767.0f;
			const float maxY = std::clamp(static_cast<float>(params.limitY / 100.0), 0.01f, 1.0f) * 32767.0f;
			desiredX = std::clamp(desiredX, -maxX, maxX);
			desiredY = std::clamp(desiredY, -maxY, maxY);

			engaged = true;
		}
	}
	else
	{
		havePrevious_ = false;
		stickyGain_ = (std::max)(1.0f, stickyGain_ - 3.0f * dt);

		// Let the correction decay fast once the target is gone instead of
		// holding the last stick value.
		const float release = std::clamp(dt / 0.03f, 0.0f, 1.0f);
		aimX_ += (0.0f - aimX_) * release;
		aimY_ += (0.0f - aimY_) * release;
	}

	// A fresh command is only produced when a new box arrives. Between inference
	// frames the last command is held, the way a player holds the stick while
	// the camera is still turning - re-deriving it every render tick from the
	// same stale box is what made it push past the target and swing back.
	if (engaged)
	{
		aimX_ = desiredX;
		aimY_ = desiredY;

		if (activeTarget)
		{
			haveBatch_ = true;
			batchBox_ = targetBox_;
			batchDistance_ = tickDistance;
			sinceBatch_ = 0.0f;
		}
	}
	else if (activeTarget && haveBatch_)
	{
		// Hold the previous command until the next detection frame.
	}
	else
	{
		aimX_ = 0.0f;
		aimY_ = 0.0f;
		haveBatch_ = false;
	}

	const float outputDeadzone = std::clamp(static_cast<float>(params.outputDeadzone / 100.0), 0.0f, 0.5f) * 32767.0f;
	if (std::fabs(aimX_) < outputDeadzone)
		aimX_ = 0.0f;
	if (std::fabs(aimY_) < outputDeadzone)
		aimY_ = 0.0f;

	if (hasTarget_ && ticksSinceLock_ < 1000000)
		++ticksSinceLock_;

	// Takeover and freedom: the player has to push harder than the assist by
	// TakeoverPercent, and FreedomPercent scales how much it yields.
	const float assistMagnitude = std::sqrt(aimX_ * aimX_ + aimY_ * aimY_);
	const float manualMagnitude = std::sqrt(static_cast<float>(user.rightX) * user.rightX
		+ static_cast<float>(user.rightY) * user.rightY);

	const float freedom = std::clamp(static_cast<float>(params.freedomPercent / 100.0), 0.0f, 1.0f);
	const float takeover = std::clamp(static_cast<float>(params.takeoverPercent / 100.0), 1.0f, 3.0f);
	const float takeoverMagnitude = assistMagnitude * takeover;

	float authority = takeoverMagnitude > 1.0f
		? std::clamp(1.0f - manualMagnitude / takeoverMagnitude, 0.0f, 1.0f)
		: 1.0f;

	authority = std::clamp(authority + (1.0f - freedom) * (1.0f - authority), 0.0f, 1.0f);

	out.rightX = ClampStick(user.rightX + aimX_ * authority);
	out.rightY = ClampStick(user.rightY - aimY_ * authority);
	return out;
}

void AimController::Reset()
{
	hasTarget_ = false;
	targetIndex_ = -1;
	targetDistance_ = 0.0f;
	aimX_ = 0.0f;
	aimY_ = 0.0f;
	previousErrorX_ = 0.0f;
	previousErrorY_ = 0.0f;
	previousDistance_ = 0.0f;
	havePrevious_ = false;
	haveBatch_ = false;
	sinceBatch_ = 0.0f;
	pendingHits_ = 0;
	ticksSinceLock_ = 0;
	stickyGain_ = 1.0f;
	stale_ = false;
}

}
