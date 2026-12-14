#include "detect/Preprocessor.h"

#include <algorithm>
#include <cstring>

namespace {

// Grey letterbox fill in source byte units.
constexpr float kPadByte = 114.0f;

}

void detect::Preprocessor::SetByteRange(bool byteRange)
{
	divisor_ = byteRange ? 1.0f : 255.0f;
	inverse_ = 1.0f / divisor_;
	pad_ = kPadByte / divisor_;
}

bool detect::Preprocessor::Configure(int inputWidth, int inputHeight)
{
	if (inputWidth <= 0 || inputHeight <= 0)
		return false;

	if (inputWidth == inputWidth_ && inputHeight == inputHeight_)
		return true;

	inputWidth_ = inputWidth;
	inputHeight_ = inputHeight;

	tableSourceWidth_ = 0;
	tableSourceHeight_ = 0;
	tableWidth_ = 0;
	tableHeight_ = 0;
	bandSums_.clear();

	return true;
}

void detect::Preprocessor::BuildTables(int width, int height, int dstWidth, int dstHeight)
{
	columnFirst_.resize(static_cast<size_t>(dstWidth));
	columnLast_.resize(static_cast<size_t>(dstWidth));
	columnInv_.resize(static_cast<size_t>(dstWidth));

	// Same spans the per-pixel version used to recompute with an integer
	// division on every destination pixel.
	for (int x = 0; x < dstWidth; ++x)
	{
		const int first = (x * width) / dstWidth;
		const int last = (std::max)(first + 1, ((x + 1) * width) / dstWidth);

		columnFirst_[static_cast<size_t>(x)] = first;
		columnLast_[static_cast<size_t>(x)] = last;
		columnInv_[static_cast<size_t>(x)] = 1.0f / static_cast<float>(last - first);
	}

	rowFirst_.resize(static_cast<size_t>(dstHeight));
	rowLast_.resize(static_cast<size_t>(dstHeight));
	rowInv_.resize(static_cast<size_t>(dstHeight));

	for (int y = 0; y < dstHeight; ++y)
	{
		const int first = (y * height) / dstHeight;
		const int last = (std::max)(first + 1, ((y + 1) * height) / dstHeight);

		rowFirst_[static_cast<size_t>(y)] = first;
		rowLast_[static_cast<size_t>(y)] = last;
		rowInv_[static_cast<size_t>(y)] = inverse_ / static_cast<float>(last - first);
	}

	bandSums_.assign(static_cast<size_t>(dstWidth) * static_cast<size_t>(dstHeight) * 3u, 0u);

	tableSourceWidth_ = width;
	tableSourceHeight_ = height;
	tableWidth_ = dstWidth;
	tableHeight_ = dstHeight;
	tableDivisor_ = divisor_;
}

bool detect::Preprocessor::Run(const uint8_t* bgra, int width, int height, int rowPitch,
	float* dst, size_t count, Letterbox& letterbox)
{
	if (!Ready() || bgra == nullptr || dst == nullptr || width <= 0 || height <= 0)
		return false;

	if (count < TensorFloats())
		return false;

	if (rowPitch <= 0)
		rowPitch = width * 4;

	// Letterbox the whole frame into the model input, centred.
	const float scale = (std::min)(static_cast<float>(inputWidth_) / static_cast<float>(width),
		static_cast<float>(inputHeight_) / static_cast<float>(height));

	int dstWidth = static_cast<int>(static_cast<float>(width) * scale + 0.5f);
	int dstHeight = static_cast<int>(static_cast<float>(height) * scale + 0.5f);
	dstWidth = std::clamp(dstWidth, 1, inputWidth_);
	dstHeight = std::clamp(dstHeight, 1, inputHeight_);

	const int padX = (inputWidth_ - dstWidth) / 2;
	const int padY = (inputHeight_ - dstHeight) / 2;

	letterbox.scale = scale;
	letterbox.padX = padX;
	letterbox.padY = padY;
	letterbox.sourceWidth = width;
	letterbox.sourceHeight = height;

	const size_t plane = static_cast<size_t>(inputWidth_) * static_cast<size_t>(inputHeight_);

	// Planes are NCHW in RGB order, which is what YOLO exports expect.
	float* rPlane = dst;
	float* gPlane = rPlane + plane;
	float* bPlane = gPlane + plane;

	const int stride = inputWidth_;

	// Only the letterbox bars are repainted: the tensor buffer is recycled
	// between frames, so the interior is overwritten by the resample below.
	if (padY > 0)
	{
		for (int y = 0; y < padY; ++y)
		{
			const size_t row = static_cast<size_t>(y) * static_cast<size_t>(stride);
			std::fill_n(bPlane + row, stride, pad_);
			std::fill_n(gPlane + row, stride, pad_);
			std::fill_n(rPlane + row, stride, pad_);
		}

		for (int y = padY + dstHeight; y < inputHeight_; ++y)
		{
			const size_t row = static_cast<size_t>(y) * static_cast<size_t>(stride);
			std::fill_n(bPlane + row, stride, pad_);
			std::fill_n(gPlane + row, stride, pad_);
			std::fill_n(rPlane + row, stride, pad_);
		}
	}

	if (padX > 0)
	{
		const int rightBar = stride - padX - dstWidth;

		for (int y = padY; y < padY + dstHeight; ++y)
		{
			const size_t row = static_cast<size_t>(y) * static_cast<size_t>(stride);

			std::fill_n(bPlane + row, padX, pad_);
			std::fill_n(gPlane + row, padX, pad_);
			std::fill_n(rPlane + row, padX, pad_);

			if (rightBar > 0)
			{
				const size_t tail = row + static_cast<size_t>(padX + dstWidth);
				std::fill_n(bPlane + tail, rightBar, pad_);
				std::fill_n(gPlane + tail, rightBar, pad_);
				std::fill_n(rPlane + tail, rightBar, pad_);
			}
		}
	}

	if (dstWidth == width && dstHeight == height)
	{
		// 1:1, no resampling at all.
		for (int y = 0; y < dstHeight; ++y)
		{
			const uint8_t* row = bgra + static_cast<size_t>(y) * static_cast<size_t>(rowPitch);
			const size_t base = static_cast<size_t>(y + padY) * static_cast<size_t>(stride)
				+ static_cast<size_t>(padX);

			for (int x = 0; x < dstWidth; ++x)
			{
				bPlane[base + x] = static_cast<float>(row[x * 4 + 0]) * inverse_;
				gPlane[base + x] = static_cast<float>(row[x * 4 + 1]) * inverse_;
				rPlane[base + x] = static_cast<float>(row[x * 4 + 2]) * inverse_;
			}
		}

		return true;
	}

	if (scale < 1.0f)
	{
		// Downscale: area average every source pixel that falls into a
		// destination pixel. Point/bilinear sampling at 4-8x reduction drops
		// thin or small objects entirely, so the whole box is still averaged -
		// it is just walked once per source pixel instead of once per
		// destination pixel.
		if (width != tableSourceWidth_ || height != tableSourceHeight_ ||
			dstWidth != tableWidth_ || dstHeight != tableHeight_ || divisor_ != tableDivisor_)
			BuildTables(width, height, dstWidth, dstHeight);

		const size_t band = static_cast<size_t>(dstWidth) * static_cast<size_t>(dstHeight);
		uint32_t* sums = bandSums_.data();

		for (int y = 0; y < dstHeight; ++y)
		{
			uint32_t* bandB = sums + static_cast<size_t>(y) * static_cast<size_t>(dstWidth);
			uint32_t* bandG = bandB + band;
			uint32_t* bandR = bandG + band;

			std::fill_n(bandB, dstWidth, 0u);
			std::fill_n(bandG, dstWidth, 0u);
			std::fill_n(bandR, dstWidth, 0u);

			for (int sy = rowFirst_[static_cast<size_t>(y)];
				sy < rowLast_[static_cast<size_t>(y)]; ++sy)
			{
				const uint8_t* row = bgra + static_cast<size_t>(sy) * static_cast<size_t>(rowPitch);

				for (int x = 0; x < dstWidth; ++x)
				{
					const uint8_t* pixel = row + static_cast<size_t>(columnFirst_[static_cast<size_t>(x)]) * 4;
					const uint8_t* end = row + static_cast<size_t>(columnLast_[static_cast<size_t>(x)]) * 4;

					uint32_t blue = 0;
					uint32_t green = 0;
					uint32_t red = 0;

					// Four bytes per pixel: one load, three masks.
					for (; pixel < end; pixel += 4)
					{
						uint32_t value = 0;
						std::memcpy(&value, pixel, sizeof(value));

						blue += value & 0xFFu;
						green += (value >> 8) & 0xFFu;
						red += (value >> 16) & 0xFFu;
					}

					bandB[x] += blue;
					bandG[x] += green;
					bandR[x] += red;
				}
			}

			const float rowScale = rowInv_[static_cast<size_t>(y)];
			const size_t base = static_cast<size_t>(y + padY) * static_cast<size_t>(stride)
				+ static_cast<size_t>(padX);

			for (int x = 0; x < dstWidth; ++x)
			{
				const float factor = rowScale * columnInv_[static_cast<size_t>(x)];
				bPlane[base + x] = static_cast<float>(bandB[x]) * factor;
				gPlane[base + x] = static_cast<float>(bandG[x]) * factor;
				rPlane[base + x] = static_cast<float>(bandR[x]) * factor;
			}
		}

		return true;
	}

	// Upscale (source smaller than the model input): bilinear magnification.
	const float srcPerDstX = static_cast<float>(width) / static_cast<float>(dstWidth);
	const float srcPerDstY = static_cast<float>(height) / static_cast<float>(dstHeight);

	for (int y = 0; y < dstHeight; ++y)
	{
		float srcY = (static_cast<float>(y) + 0.5f) * srcPerDstY - 0.5f;
		if (srcY < 0.0f)
			srcY = 0.0f;

		const int y0 = static_cast<int>(srcY);
		const int y1 = (std::min)(y0 + 1, height - 1);
		const float fy = srcY - static_cast<float>(y0);

		const uint8_t* row0 = bgra + static_cast<size_t>(y0) * static_cast<size_t>(rowPitch);
		const uint8_t* row1 = bgra + static_cast<size_t>(y1) * static_cast<size_t>(rowPitch);

		const size_t base = static_cast<size_t>(y + padY) * static_cast<size_t>(stride)
			+ static_cast<size_t>(padX);

		for (int x = 0; x < dstWidth; ++x)
		{
			float srcX = (static_cast<float>(x) + 0.5f) * srcPerDstX - 0.5f;
			if (srcX < 0.0f)
				srcX = 0.0f;

			const int x0 = static_cast<int>(srcX);
			const int x1 = (std::min)(x0 + 1, width - 1);
			const float fx = srcX - static_cast<float>(x0);

			const uint8_t* p00 = row0 + static_cast<size_t>(x0) * 4;
			const uint8_t* p10 = row0 + static_cast<size_t>(x1) * 4;
			const uint8_t* p01 = row1 + static_cast<size_t>(x0) * 4;
			const uint8_t* p11 = row1 + static_cast<size_t>(x1) * 4;

			const float w00 = (1.0f - fx) * (1.0f - fy);
			const float w10 = fx * (1.0f - fy);
			const float w01 = (1.0f - fx) * fy;
			const float w11 = fx * fy;

			bPlane[base + x] = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11) * inverse_;
			gPlane[base + x] = (p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11) * inverse_;
			rPlane[base + x] = (p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11) * inverse_;
		}
	}

	return true;
}
