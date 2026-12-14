#include "detect/YoloDetector.h"

#include "util/Log.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>

namespace detect {

namespace {

constexpr int kMaxBoxes = 64;


std::wstring ToWide(const char* value)
{
	if (value == nullptr)
		return {};

	const int size = MultiByteToWideChar(CP_UTF8, 0, value, -1, nullptr, 0);
	if (size <= 0)
		return {};

	std::wstring result(static_cast<size_t>(size - 1), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, value, -1, result.data(), size);
	return result;
}

float IoU(const Box& a, const Box& b)
{
	const float left = (std::max)(a.x, b.x);
	const float top = (std::max)(a.y, b.y);
	const float right = (std::min)(a.x + a.w, b.x + b.w);
	const float bottom = (std::min)(a.y + a.h, b.y + b.h);

	const float intersection = (std::max)(0.0f, right - left) * (std::max)(0.0f, bottom - top);
	if (intersection <= 0.0f)
		return 0.0f;

	const float areaA = a.w * a.h;
	const float areaB = b.w * b.h;
	const float unionArea = areaA + areaB - intersection;
	if (unionArea <= 0.0f)
		return 0.0f;

	return intersection / unionArea;
}

void Nms(std::vector<Box>& boxes, float iouThreshold)
{
	std::sort(boxes.begin(), boxes.end(),
		[](const Box& a, const Box& b) { return a.score > b.score; });

	std::vector<Box> kept;
	kept.reserve(boxes.size());
	for (const auto& candidate : boxes)
	{
		if ((int)kept.size() >= kMaxBoxes)
			break;

		bool suppressed = false;
		for (const auto& existing : kept)
		{
			if (existing.classId != candidate.classId)
				continue;
			if (IoU(existing, candidate) > iouThreshold)
			{
				suppressed = true;
				break;
			}
		}

		if (!suppressed)
			kept.push_back(candidate);
	}

	boxes.swap(kept);
}

}

YoloDetector::~YoloDetector()
{
	Unload();
}

bool YoloDetector::Load(const std::filesystem::path& path, std::wstring& error)
{
	util::Log(L"[ort] load begin: %ls", path.wstring().c_str());
	Unload();
	util::Log(L"[ort] unload done");

	// Helios / Engine Builder ship ".ennx" weights as an encrypted container
	// (magic "ENNX"), not as an ONNX protobuf. Only renamed ONNX files can be
	// read here, so name the real reason instead of a protobuf parse failure.
	{
		std::ifstream header(path, std::ios::binary);
		char magic[4]{};
		if (header.read(magic, 4) && std::memcmp(magic, "ENNX", 4) == 0)
		{
			error = L"This .ennx file is encrypted Helios/Engine Builder weights - "
				L"export the model as .onnx instead";
			util::Log(L"[ort] %ls", error.c_str());
			return false;
		}
	}

	try
	{
		if (!env_)
			env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "Assistance");

		std::vector<std::string> available = Ort::GetAvailableProviders();

		{
			std::string joined;
			for (const auto& provider : available)
				joined += (joined.empty() ? "" : ", ") + provider;
			util::Log(L"[ort] providers: %hs", joined.c_str());
		}

		// Prefer an accelerated provider when this build of ONNX Runtime ships
		// one; otherwise the same session is created on the CPU. TensorRT is
		// tried first because it has the lowest latency on NVIDIA hardware.
		const std::filesystem::path engineCache = path.parent_path() / L"trt_cache";

		// TensorRT needs its options structure built through the C API; the
		// generic AppendExecutionProvider only covers a few providers.
		auto appendTensorRt = [](Ort::SessionOptions& options, const std::string& cachePath) -> bool
		{
			const OrtApi& api = Ort::GetApi();
			OrtTensorRTProviderOptionsV2* tensorrt = nullptr;
			OrtStatus* status = api.CreateTensorRTProviderOptions(&tensorrt);
			if (status != nullptr || tensorrt == nullptr)
			{
				if (status != nullptr)
					api.ReleaseStatus(status);
				return false;
			}

			const char* keys[] = {
				"trt_fp16_enable", "trt_engine_cache_enable", "trt_engine_cache_path",
				"trt_timing_cache_enable", "trt_max_workspace_size"
			};
			const char* values[] = { "1", "1", cachePath.c_str(), "1", "2147483648" };

			status = api.UpdateTensorRTProviderOptions(tensorrt, keys, values, 5);
			if (status == nullptr)
				status = api.SessionOptionsAppendExecutionProvider_TensorRT_V2(options, tensorrt);

			api.ReleaseTensorRTProviderOptions(tensorrt);

			if (status != nullptr)
			{
				api.ReleaseStatus(status);
				return false;
			}
			return true;
		};

		auto appendCuda = [](Ort::SessionOptions& options) -> bool
		{
			const OrtApi& api = Ort::GetApi();
			OrtCUDAProviderOptionsV2* cuda = nullptr;
			OrtStatus* status = api.CreateCUDAProviderOptions(&cuda);
			if (status != nullptr || cuda == nullptr)
			{
				if (status != nullptr)
					api.ReleaseStatus(status);
				return false;
			}

			const char* keys[] = { "device_id", "arena_extend_strategy", "cudnn_conv_algo_search" };
			const char* values[] = { "0", "kSameAsRequested", "EXHAUSTIVE" };

			status = api.UpdateCUDAProviderOptions(cuda, keys, values, 3);
			if (status == nullptr)
				status = api.SessionOptionsAppendExecutionProvider_CUDA_V2(options, cuda);

			api.ReleaseCUDAProviderOptions(cuda);

			if (status != nullptr)
			{
				api.ReleaseStatus(status);
				return false;
			}
			return true;
		};

		auto openSession = [&](const char* provider) -> std::unique_ptr<Ort::Session>
		{
			Ort::SessionOptions options;
			options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);

			if (provider != nullptr)
			{
				const std::string name = provider;
				bool appended = false;

				if (name.find("Tensorrt") != std::string::npos)
					appended = appendTensorRt(options, engineCache.string());
				else if (name.find("CUDA") != std::string::npos)
					appended = appendCuda(options);
				else
				{
					options.AppendExecutionProvider(provider, {});
					appended = true;
				}

				if (!appended)
				{
					util::Log(L"[ort] %hs could not be enabled", provider);
					return nullptr;
				}

				util::Log(L"[ort] using execution provider: %hs", provider);
			}
			else
			{
				util::Log(L"[ort] using execution provider: CPUExecutionProvider");
			}

			return std::make_unique<Ort::Session>(*env_, path.wstring().c_str(), options);
		};

		util::Log(L"[ort] creating session");

		const char* candidates[] = { "TensorrtExecutionProvider", "CUDAExecutionProvider", "DmlExecutionProvider" };
		for (const char* provider : candidates)
		{
			if (session_ != nullptr)
				break;
			if (std::find(available.begin(), available.end(), provider) == available.end())
				continue;

			try
			{
				session_ = openSession(provider);
			}
			catch (const Ort::Exception& exception)
			{
				util::Log(L"[ort] %hs unavailable: %hs", provider, exception.what());
			}
		}

		if (session_ == nullptr)
			session_ = openSession(nullptr);

		util::Log(L"[ort] session created");
	}
	catch (const Ort::Exception& exception)
	{
		error = L"ONNX Runtime: " + ToWide(exception.what());
		return false;
	}

	// Static input size when the model declares one; dynamic heads fall back
	// to 640 x 640, which is what nearly every YOLO export uses.
	try
	{
		auto typeInfo = session_->GetInputTypeInfo(0);
		auto tensorInfo = typeInfo.GetTensorTypeAndShapeInfo();
		const auto dims = tensorInfo.GetShape();
		if (dims.size() == 4)
		{
			if (dims[2] > 1)
				inputHeight_ = static_cast<int>(dims[2]);
			if (dims[3] > 1)
				inputWidth_ = static_cast<int>(dims[3]);
		}
	}
	catch (...)
	{
		// Keep the defaults.
	}

	util::Log(L"[ort] model input: %d x %d", inputHeight_, inputWidth_);

	// Resolved once per load: ONNX Runtime returns fresh string copies from
	// GetInputNames / GetOutputNames, and asking for them on every frame was
	// allocating inside the inference loop.
	try
	{
		inputName_ = session_->GetInputNames().at(0);
		inputNames_[0] = inputName_.c_str();

		for (const auto& name : session_->GetOutputNames())
			outputNames_.push_back(name);
		for (const auto& name : outputNames_)
			outputNamePtrs_.push_back(name.c_str());
	}
	catch (const Ort::Exception& exception)
	{
		error = L"ONNX Runtime: " + ToWide(exception.what());
		return false;
	}

	modelPath_ = path;
	modelName_ = path.filename().wstring();
	numClasses_ = 0;
	headDecoded_ = false;
	rawLogCount_ = 0;
	lastMs_ = 0.0f;
	loaded_ = true;

	// Always normalise to 0..1, which is what the YOLO exports used here are
	// trained on. Feeding raw 0..255 saturates every anchor to a score of 1.0
	// and fills the screen with boxes instead of finding the one target.
	preprocessor_.Configure(inputWidth_, inputHeight_);
	preprocessor_.SetByteRange(false);

	{
		std::lock_guard<std::mutex> lock(mutex_);
		stop_ = false;
		results_.clear();
		resultSeq_ = 0;
		consumedSeq_ = 0;

		// Tensor pool for the copy-free frame handoff, seeded with the grey
		// letterbox value so the bars are already correct before frame one.
		const std::vector<float> blank(preprocessor_.TensorFloats(), 114.0f / 255.0f);
		for (auto& slot : slots_)
			slot = blank;

		writerSlot_ = 0;
		pendingSlot_ = -1;
		workerSlot_ = -1;
	}

	worker_ = std::thread([this] { WorkerLoop(); });
	return true;
}

void YoloDetector::Unload()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stop_ = true;
		pendingSlot_ = -1;
	}
	cv_.notify_all();

	if (worker_.joinable())
		worker_.join();

	session_.reset();

	inputName_.clear();
	outputNames_.clear();
	outputNamePtrs_.clear();

	std::lock_guard<std::mutex> lock(mutex_);
	results_.clear();
	resultSeq_ = 0;
	consumedSeq_ = 0;
	writerSlot_ = 0;
	pendingSlot_ = -1;
	workerSlot_ = -1;

	loaded_ = false;
	numClasses_ = 0;
	headDecoded_ = false;
	lastMs_ = 0.0f;
}

void YoloDetector::RequestFrame(const uint8_t* bgra, int width, int height, int rowPitch)
{
	if (!loaded_ || bgra == nullptr || width <= 0 || height <= 0)
		return;

	if (!preprocessor_.Ready())
		return;

	if (rowPitch <= 0)
		rowPitch = width * 4;

	// Which rectangle of the supplied pixels the model actually sees, and
	// where it sits in capture space.
	int srcX = 0;
	int srcY = 0;
	int srcW = width;
	int srcH = height;
	int offsetX = 0;
	int offsetY = 0;
	int boundWidth = width;
	int boundHeight = height;

	if (externalCrop_)
	{
		// The caller already cropped around the crosshair, so the whole buffer
		// is the region and boxes carry the capture origin.
		offsetX = originX_;
		offsetY = originY_;
		boundWidth = captureWidth_ > 0 ? captureWidth_ : width;
		boundHeight = captureHeight_ > 0 ? captureHeight_ : height;
	}
	else if (cropToModel_)
	{
		// Centred crop, detectionScale_ below 1 magnifies (farther targets).
		const float zoom = std::clamp(detectionScale_, 0.5f, 2.0f);
		srcW = (std::min)(width, static_cast<int>(std::lround(inputWidth_ * zoom)));
		srcH = (std::min)(height, static_cast<int>(std::lround(inputHeight_ * zoom)));
		srcX = (width - srcW) / 2;
		srcY = (height - srcH) / 2;
		offsetX = srcX;
		offsetY = srcY;
	}

	const uint8_t* source = bgra
		+ static_cast<size_t>(srcY) * static_cast<size_t>(rowPitch)
		+ static_cast<size_t>(srcX) * 4;

	// The frame is resampled straight out of the mapping into a pooled tensor.
	float* target = nullptr;
	size_t capacity = 0;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		target = slots_[writerSlot_].data();
		capacity = slots_[writerSlot_].size();
	}

	if (target == nullptr)
		return;

	Mapping mapping;
	if (!preprocessor_.Run(source, srcW, srcH, rowPitch, target, capacity, mapping.letterbox))
		return;

	mapping.offsetX = offsetX;
	mapping.offsetY = offsetY;
	mapping.boundWidth = boundWidth;
	mapping.boundHeight = boundHeight;

	ApplyNightGain(source, srcW, srcH, rowPitch, target, capacity);

	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stop_)
			return;

		// The slot just filled becomes the pending frame. If an older frame is
		// still queued its slot is recycled as the next write target, so the
		// newest capture always wins without ever waiting on the worker.
		const int previous = pendingSlot_;
		pendingSlot_ = writerSlot_;
		pendingMapping_ = mapping;

		if (previous >= 0)
		{
			writerSlot_ = previous;
		}
		else
		{
			for (int i = 0; i < kSlots; ++i)
			{
				if (i != pendingSlot_ && i != workerSlot_)
				{
					writerSlot_ = i;
					break;
				}
			}
		}
	}

	cv_.notify_one();
}

bool YoloDetector::Busy()
{
	std::lock_guard<std::mutex> lock(mutex_);
	return pendingSlot_ >= 0 || workerSlot_ >= 0;
}

bool YoloDetector::PollResults(std::vector<Box>& boxes)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (resultSeq_ == consumedSeq_)
		return false;

	consumedSeq_ = resultSeq_;
	boxes = results_;
	return true;
}

void YoloDetector::WorkerLoop()
{
	util::Log(L"[ort] worker started");

	try
	{
		while (true)
		{
			Mapping mapping;
			float* tensor = nullptr;
			{
				std::unique_lock<std::mutex> lock(mutex_);
				cv_.wait(lock, [this] { return stop_ || pendingSlot_ >= 0; });
				if (stop_)
					break;

				workerSlot_ = pendingSlot_;
				pendingSlot_ = -1;
				mapping = pendingMapping_;
				tensor = slots_[workerSlot_].data();
			}

			std::vector<Box> boxes;
			float elapsedMs = 0.0f;
			const bool ok = RunInference(tensor, mapping, boxes, elapsedMs);

			int detected = 0;
			bool logRun = false;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				workerSlot_ = -1;

				if (ok)
				{
					detected = static_cast<int>(boxes.size());
					results_ = std::move(boxes);
					lastMs_ = elapsedMs;
					++resultSeq_;
					logRun = resultSeq_ < 3;
				}
			}

			if (logRun)
				util::Log(L"[ort] inference ok: %d boxes in %.0f ms", detected, elapsedMs);
		}
	}
	catch (const std::exception& exception)
	{
		util::Log(L"[ort] worker died: %hs", exception.what());
	}
	catch (...)
	{
		util::Log(L"[ort] worker died: unknown exception");
	}

	util::Log(L"[ort] worker stopped");
}

// Night boost: if the crop is dim, raise its gain so distant targets keep
// enough contrast. Estimated on a sparse luma grid, applied to the tensor.
void YoloDetector::ApplyNightGain(const uint8_t* bgra, int width, int height, int rowPitch,
	float* tensor, size_t count)
{
	if (nightGain_ <= 0.001f || bgra == nullptr || width <= 0 || height <= 0 || tensor == nullptr)
		return;

	double sum = 0.0;
	int samples = 0;
	for (int y = 0; y < height; y += 8)
	{
		const uint8_t* row = bgra + static_cast<size_t>(y) * static_cast<size_t>(rowPitch);
		for (int x = 0; x < width; x += 8)
		{
			sum += 0.299 * row[x * 4 + 2] + 0.587 * row[x * 4 + 1] + 0.114 * row[x * 4 + 0];
			++samples;
		}
	}

	const float luma = samples > 0 ? static_cast<float>(sum / samples) / 255.0f : 1.0f;
	constexpr float kTargetLuma = 0.42f;
	float gain = 1.0f;
	if (luma > 1e-3f && luma < kTargetLuma)
		gain = (std::min)(1.0f + nightGain_, kTargetLuma / luma);

	if (gain <= 1.001f)
		return;

	for (size_t i = 0; i < count; ++i)
		tensor[i] = (std::min)(1.0f, tensor[i] * gain);
}

bool YoloDetector::RunInference(float* tensor, const Mapping& mapping,
	std::vector<Box>& boxes, float& elapsedMs)
{
	const auto start = std::chrono::steady_clock::now();

	if (session_ == nullptr || tensor == nullptr)
		return false;

	const int inW = inputWidth_;
	const int inH = inputHeight_;

	const float scale = mapping.letterbox.scale;
	const int padX = mapping.letterbox.padX;
	const int padY = mapping.letterbox.padY;

	const std::array<int64_t, 4> inputShape{1, 3, inH, inW};
	const size_t tensorSize = static_cast<size_t>(3) * inW * inH;

	boxes.clear();
	try
	{
		auto memoryInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
		auto inputTensor = Ort::Value::CreateTensor<float>(memoryInfo.GetConst(), tensor,
			tensorSize, inputShape.data(), inputShape.size());

		auto outputs = session_->Run(Ort::RunOptions{nullptr}, inputNames_.data(), &inputTensor, 1,
			outputNamePtrs_.data(), outputNamePtrs_.size());
		if (outputs.empty())
			return false;

		auto shapeInfo = outputs[0].GetTensorTypeAndShapeInfo();
		const auto dims = shapeInfo.GetShape();
		if (dims.size() != 3 || dims[0] != 1)
			return false;

		const int64_t a = dims[1];
		const int64_t b = dims[2];
		float* data = outputs[0].GetTensorMutableData<float>();

		// [1, C, N] heads (v8/v11) are transposed; [1, N, C] heads (v5) are not.
		// The detection count is always the larger of the two trailing dims.
		headIsTransposed_ = b > a;
		const int64_t count = headIsTransposed_ ? b : a;
		const int64_t channels = headIsTransposed_ ? a : b;

		if (!headDecoded_)
		{
			numClasses_ = static_cast<int>(channels) - (headIsTransposed_ ? 4 : 5);
			util::Log(L"[ort] head: transposed=%d channels=%lld detections=%lld classes=%d",
				headIsTransposed_ ? 1 : 0, channels, count, numClasses_);
			if (numClasses_ <= 0 || numClasses_ > 300)
				return false;
			headDecoded_ = true;
		}

		const int classCount = numClasses_;
		const int classStart = headIsTransposed_ ? 4 : 5;

		// Track the strongest raw scores so a silent model is diagnosable.
		float topScores[3]{};
		int topClasses[3]{};
		float topBox[4]{};

		for (int64_t i = 0; i < count; ++i)
		{
			// [1, C, N] stores each channel contiguously, so channel c of
			// detection i is data[c * N + i]; [1, N, C] stores each detection
			// contiguously, so it is data[i * C + c].
			auto at = [&](int channel) -> float
			{
				const size_t index = headIsTransposed_
					? static_cast<size_t>(channel) * static_cast<size_t>(count) + i
					: static_cast<size_t>(i) * channels + channel;
				return data[index];
			};

			float bestScore = 0.0f;
			int bestClass = -1;
			for (int c = 0; c < classCount; ++c)
			{
				const float value = at(classStart + c);
				if (value > bestScore)
				{
					bestScore = value;
					bestClass = c;
				}
			}

			const float objectness = headIsTransposed_ ? 1.0f : at(4);
			const float confidence = objectness * bestScore;

			if (bestClass >= 0 && confidence > topScores[0])
			{
				topScores[2] = topScores[1];
				topClasses[2] = topClasses[1];
				topScores[1] = topScores[0];
				topClasses[1] = topClasses[0];
				topScores[0] = confidence;
				topClasses[0] = bestClass;
				for (int k = 0; k < 4; ++k)
					topBox[k] = at(k);
			}

			if (confidence < preNmsConfidence_ || bestClass < 0)
				continue;

			const float cx = at(0);
			const float cy = at(1);
			const float bw = at(2);
			const float bh = at(3);
			if (bw <= 0.0f || bh <= 0.0f)
				continue;

			// Back from the letterboxed model space to those pixels, then onto
			// the capture the region was taken from.
			Box box;
			box.x = (cx - bw * 0.5f - static_cast<float>(padX)) / scale
				+ static_cast<float>(mapping.offsetX);
			box.y = (cy - bh * 0.5f - static_cast<float>(padY)) / scale
				+ static_cast<float>(mapping.offsetY);
			box.w = bw / scale;
			box.h = bh / scale;

			if (box.x >= mapping.boundWidth || box.y >= mapping.boundHeight
				|| box.x + box.w <= 0.0f || box.y + box.h <= 0.0f)
				continue;

			box.x = (std::max)(0.0f, box.x);
			box.y = (std::max)(0.0f, box.y);
			box.w = (std::min)(box.w, mapping.boundWidth - box.x);
			box.h = (std::min)(box.h, mapping.boundHeight - box.y);

			box.score = confidence;
			box.classId = bestClass;
			boxes.push_back(box);
		}

		Nms(boxes, nmsIou_);

		if (rawLogCount_ < 8)
		{
			++rawLogCount_;
			util::Log(L"[ort] raw top: %.2f(c%d) box[%.1f %.1f %.1f %.1f] region=%dx%d -> %d boxes",
				topScores[0], topClasses[0], topBox[0], topBox[1], topBox[2], topBox[3],
				mapping.letterbox.sourceWidth, mapping.letterbox.sourceHeight,
				static_cast<int>(boxes.size()));
		}
	}
	catch (const Ort::Exception& exception)
	{
		util::Log(L"[ort] inference failed: %hs", exception.what());
		return false;
	}

	elapsedMs = std::chrono::duration_cast<std::chrono::microseconds>(
		std::chrono::steady_clock::now() - start).count() / 1000.0f;
	return true;
}

}
