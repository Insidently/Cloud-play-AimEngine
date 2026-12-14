#pragma once

#include "detect/Preprocessor.h"

#include <onnxruntime_cxx_api.h>

#include <array>
#include <cstdint>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace detect {

// A detection in source (capture) pixel coordinates.
struct Box
{
	float x = 0.0f;
	float y = 0.0f;
	float w = 0.0f;
	float h = 0.0f;
	float score = 0.0f;
	int classId = 0;
};

// Runs a YOLO-family ONNX model (v5 / v8 / v11 style, anchor-free heads) on
// BGRA frames. The frame is letterboxed straight from the caller's mapping
// into a pooled input tensor - no copy of the frame is made - and inference
// happens on a worker thread so the UI tick is never blocked.
class YoloDetector
{
public:
	YoloDetector() = default;
	~YoloDetector();

	YoloDetector(const YoloDetector&) = delete;
	YoloDetector& operator=(const YoloDetector&) = delete;

	bool Load(const std::filesystem::path& path, std::wstring& error);
	void Unload();

	bool Loaded() const { return loaded_; }
	int NumClasses() const { return numClasses_; }
	int InputWidth() const { return inputWidth_; }
	int InputHeight() const { return inputHeight_; }
	const std::wstring& ModelName() const { return modelName_; }
	float LastInferenceMs() const { return lastMs_; }

	// When the caller's FOV fits inside the model input, feed a centred 1:1
	// crop instead of downscaling the whole frame ("zero resize").
	void SetCropToModel(bool enabled) { cropToModel_ = enabled; }
	bool CropToModel() const { return cropToModel_; }

	// Crop size relative to the model input. 1 = 1:1 pixels, below 1 magnifies
	// the region (farther targets), above 1 widens the view.
	void SetDetectionScale(float scale) { detectionScale_ = scale; }

	// Raw detection thresholds, adjustable from the DETECT tab.
	void SetThresholds(float confidence, float iou)
	{
		preNmsConfidence_ = confidence;
		nmsIou_ = iou;
	}

	// Extra gain on dark crops (0 = off). Auto-applied only when the crop is
	// dim, so distant targets keep enough contrast for the detector.
	void SetNightGain(float gain) { nightGain_ = gain; }

	// Declares that the pixels handed to the worker are already a crop taken
	// from (x, y) of a capture of the given size. Boxes are offset back into
	// capture space and the internal centred crop is skipped.
	void SetSourceOrigin(int x, int y, int captureWidth, int captureHeight)
	{
		originX_ = x;
		originY_ = y;
		captureWidth_ = captureWidth;
		captureHeight_ = captureHeight;
		externalCrop_ = true;
	}

	// Preprocesses the frame into a pooled tensor and hands it to the worker.
	// Safe to call every frame; the newest frame always wins. rowPitch is the
	// mapping stride (0 means width * 4).
	void RequestFrame(const uint8_t* bgra, int width, int height, int rowPitch = 0);

	// True while a frame is queued or being inferred. Keeps the caller at one
	// frame in flight, which is what makes the queued frame the freshest one.
	bool Busy();

	// Pops the newest completed result. Returns true when a new result exists.
	bool PollResults(std::vector<Box>& boxes);

private:
	// Three input tensors so the producer, the queued frame and the worker
	// never share a buffer: writing or dropping a frame never waits on the GPU.
	static constexpr int kSlots = 3;

	// Where a preprocessed frame came from, so raw model coordinates can be
	// mapped back onto capture pixels.
	struct Mapping
	{
		Letterbox letterbox;
		int offsetX = 0;
		int offsetY = 0;
		int boundWidth = 0;
		int boundHeight = 0;
	};

	void WorkerLoop();
	bool RunInference(float* tensor, const Mapping& mapping,
		std::vector<Box>& boxes, float& elapsedMs);
	void ApplyNightGain(const uint8_t* bgra, int width, int height, int rowPitch,
		float* tensor, size_t count);

	std::wstring modelName_;
	std::filesystem::path modelPath_;
	int numClasses_ = 0;
	int inputWidth_ = 640;
	int inputHeight_ = 640;
	bool loaded_ = false;
	bool cropToModel_ = false;
	float detectionScale_ = 1.0f;
	float preNmsConfidence_ = 0.05f;
	float nmsIou_ = 0.45f;
	float nightGain_ = 0.0f;
	int originX_ = 0;
	int originY_ = 0;
	int captureWidth_ = 0;
	int captureHeight_ = 0;
	bool externalCrop_ = false;

	// Filled on the first inference: true for [1, C, N] heads (v8/v11),
	// false for [1, N, C] heads (v5, which carries an objectness column).
	bool headIsTransposed_ = true;
	bool headDecoded_ = false;

	float lastMs_ = 0.0f;
	int rawLogCount_ = 0; // logs the top raw scores of the first runs after a load

	Preprocessor preprocessor_;

	std::unique_ptr<Ort::Env> env_;
	std::unique_ptr<Ort::Session> session_;

	// Resolved once per load: rebuilding these per frame allocated strings on
	// every inference.
	std::string inputName_;
	std::array<const char*, 1> inputNames_{};
	std::vector<std::string> outputNames_;
	std::vector<const char*> outputNamePtrs_;

	std::vector<float> slots_[kSlots];
	int writerSlot_ = 0;
	int pendingSlot_ = -1;
	int workerSlot_ = -1;
	Mapping pendingMapping_{};

	std::thread worker_;
	std::mutex mutex_;
	std::condition_variable cv_;
	bool stop_ = false;

	uint64_t resultSeq_ = 0;
	uint64_t consumedSeq_ = 0;
	std::vector<Box> results_;
};

}
