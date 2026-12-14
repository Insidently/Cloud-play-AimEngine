#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace detect {

// Where a frame landed inside the model input, used to map raw model
// coordinates back onto source pixels.
struct Letterbox
{
	float scale = 1.0f;
	int padX = 0;
	int padY = 0;
	int sourceWidth = 0;
	int sourceHeight = 0;
};

// Letterboxes a BGRA frame into the NCHW float tensor a YOLO model expects.
// The source/destination spans are computed once per size, and the downscale
// sweeps the source exactly once in order, so resampling a 1080p frame into a
// 256px input stays a single sequential pass with no divisions in the loop.
class Preprocessor
{
public:
	bool Configure(int inputWidth, int inputHeight);
	bool Ready() const { return inputWidth_ > 0 && inputHeight_ > 0; }

	// YOLO exports disagree on what they want: most take 0..1 pixels, but some
	// are exported without the normalisation baked in and expect raw 0..255.
	// Feeding the wrong one leaves every class score at zero.
	void SetByteRange(bool byteRange);
	bool ByteRange() const { return divisor_ == 1.0f; }

	int InputWidth() const { return inputWidth_; }
	int InputHeight() const { return inputHeight_; }
	size_t TensorFloats() const
	{
		return static_cast<size_t>(inputWidth_) * static_cast<size_t>(inputHeight_) * 3u;
	}

	// dst must hold TensorFloats() floats in NCHW order and is fully written
	// (including the grey letterbox bars).
	bool Run(const uint8_t* bgra, int width, int height, int rowPitch,
		float* dst, size_t count, Letterbox& letterbox);

private:
	void BuildTables(int width, int height, int dstWidth, int dstHeight);

	int inputWidth_ = 0;
	int inputHeight_ = 0;

	// Pixel divisor: 255 for 0..1 models, 1 for raw 0..255 models.
	float divisor_ = 255.0f;
	float inverse_ = 1.0f / 255.0f;
	float pad_ = 114.0f / 255.0f;

	// Source geometry the tables were built for.
	int tableSourceWidth_ = 0;
	int tableSourceHeight_ = 0;
	int tableWidth_ = 0;
	int tableHeight_ = 0;
	float tableDivisor_ = 255.0f;

	// Source span per destination column/row, with the reciprocal of the span
	// so the scale-out needs one multiply per pixel.
	std::vector<int> columnFirst_;
	std::vector<int> columnLast_;
	std::vector<float> columnInv_;
	std::vector<int> rowFirst_;
	std::vector<int> rowLast_;
	std::vector<float> rowInv_;

	// Per-destination-row accumulators, three channels of dstWidth entries.
	std::vector<uint32_t> bandSums_;
};

}
