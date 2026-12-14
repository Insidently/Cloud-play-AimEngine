#include "ui/Painter.h"

#include <d2d1helper.h>

#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace {

D2D1_COLOR_F Color(unsigned rgb, float alpha = 1.0f)
{
	return D2D1::ColorF(rgb, alpha);
}

IDWriteTextFormat* MakeFormat(IDWriteFactory* factory, const wchar_t* family,
	DWRITE_FONT_WEIGHT weight, float size)
{
	IDWriteTextFormat* format = nullptr;
	if (FAILED(factory->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
		DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format)))
		return nullptr;

	format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
	format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
	return format;
}

}

void ui::Painter::SetAccent(unsigned rgb)
{
	if (context_ == nullptr)
		return;

	const int accent = static_cast<int>(Ink::Accent);
	const int accentSoft = static_cast<int>(Ink::AccentSoft);

	for (int index : { accent, accentSoft })
	{
		if (brushes_[index] != nullptr)
		{
			brushes_[index]->Release();
			brushes_[index] = nullptr;
		}
	}

	context_->CreateSolidColorBrush(D2D1::ColorF(rgb, 1.0f), &brushes_[accent]);
	context_->CreateSolidColorBrush(D2D1::ColorF(rgb, 0.16f), &brushes_[accentSoft]);
}

bool ui::Painter::Init(ID2D1DeviceContext* context, IDWriteFactory* dwrite)
{
	context_ = context;
	dwrite_ = dwrite;
	if (context_ == nullptr || dwrite_ == nullptr)
		return false;

	const D2D1_COLOR_F colors[] = {
		Color(0x0E0F11),                 // Bg
		Color(0x16171A),                 // Panel
		Color(0x1D1F24),                 // PanelAlt
		Color(0x2B2E34),                 // Stroke
		Color(0x3C4048),                 // StrokeStrong
		Color(0xE9ECF1),                 // Text
		Color(0x8A909B),                 // Muted
		Color(0xCE7388),                 // Accent (matches the menu default)
		Color(0xCE7388, 0.16f),          // AccentSoft
		Color(0x5BD68A),                 // Ok
		Color(0x5BD68A, 0.14f),          // OkSoft
		Color(0xE8B33C),                 // Warn
		Color(0xE8B33C, 0.14f),          // WarnSoft
		Color(0xFF6B6B),                 // Danger
		Color(0xFF6B6B, 0.16f),          // DangerSoft
		Color(0x22252B),                 // Track
		Color(0x000000, 0.72f),          // Scrim
		Color(0xFFFFFF),                 // White
	};

	for (size_t i = 0; i < std::size(colors); ++i)
	{
		if (FAILED(context_->CreateSolidColorBrush(colors[i], &brushes_[i])))
			return false;
	}

	title_ = MakeFormat(dwrite_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 19.0f);
	heading_ = MakeFormat(dwrite_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f);
	body_ = MakeFormat(dwrite_, L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 13.0f);
	small_ = MakeFormat(dwrite_, L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 11.0f);
	mono_ = MakeFormat(dwrite_, L"Consolas", DWRITE_FONT_WEIGHT_NORMAL, 11.5f);

	return title_ && heading_ && body_ && small_ && mono_;
}

ID2D1SolidColorBrush* ui::Painter::Brush(Ink ink) const
{
	return brushes_[static_cast<int>(ink)];
}

IDWriteTextFormat* ui::Painter::Format(Font font) const
{
	switch (font)
	{
	case Font::Title: return title_;
	case Font::Heading: return heading_;
	case Font::Body: return body_;
	case Font::Small: return small_;
	case Font::Mono: return mono_;
	}
	return body_;
}

void ui::Painter::Clear(Ink ink)
{
	if (context_)
		context_->Clear(Brush(ink)->GetColor());
}

void ui::Painter::FillRect(const D2D1_RECT_F& rect, Ink ink)
{
	if (context_)
		context_->FillRectangle(&rect, Brush(ink));
}

void ui::Painter::FillRound(const D2D1_RECT_F& rect, float radius, Ink ink)
{
	if (context_)
		context_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), Brush(ink));
}

void ui::Painter::FillRound(const D2D1_RECT_F& rect, float radius, Ink ink, float opacity)
{
	if (context_ == nullptr)
		return;

	auto* brush = Brush(ink);
	if (brush == nullptr)
		return;

	const float previous = brush->GetOpacity();
	brush->SetOpacity(std::clamp(opacity, 0.0f, 1.0f));
	context_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush);
	brush->SetOpacity(previous);
}

void ui::Painter::SetScale(float scale)
{
	if (context_ != nullptr)
		context_->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
}

void ui::Painter::PushClip(const D2D1_RECT_F& rect)
{
	if (context_ == nullptr)
		return;
	context_->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
	++clipDepth_;
}

void ui::Painter::PopClip()
{
	if (context_ == nullptr || clipDepth_ <= 0)
		return;
	context_->PopAxisAlignedClip();
	--clipDepth_;
}

void ui::Painter::StrokeRound(const D2D1_RECT_F& rect, float radius, Ink ink, float width)
{
	if (context_)
		context_->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), Brush(ink), width);
}

void ui::Painter::Panel(const D2D1_RECT_F& rect, float radius, Ink fill, Ink stroke, float strokeWidth)
{
	FillRound(rect, radius, fill);
	StrokeRound(rect, radius, stroke, strokeWidth);
}

void ui::Painter::Text(const std::wstring& text, const D2D1_RECT_F& rect, Font font, Ink ink,
	DWRITE_TEXT_ALIGNMENT alignment)
{
	if (context_ == nullptr || text.empty())
		return;

	IDWriteTextFormat* format = Format(font);
	format->SetTextAlignment(alignment);
	context_->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), format, &rect,
		Brush(ink), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void ui::Painter::TextAt(const std::wstring& text, float x, float centerY, float width, Font font, Ink ink)
{
	Text(text, D2D1::RectF(x, centerY - 10.0f, x + width, centerY + 10.0f), font, ink);
}

void ui::Painter::TextRight(const std::wstring& text, float right, float centerY, float width,
	Font font, Ink ink)
{
	Text(text, D2D1::RectF(right - width, centerY - 10.0f, right, centerY + 10.0f), font, ink,
		DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void ui::Painter::Line(float x1, float y1, float x2, float y2, Ink ink, float width)
{
	if (context_)
		context_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), Brush(ink), width);
}

void ui::Painter::StrokeRect(const D2D1_RECT_F& rect, Ink ink, float width)
{
	if (context_)
		context_->DrawRectangle(&rect, Brush(ink), width);
}

void ui::Painter::Ring(float cx, float cy, float radius, Ink ink, float width)
{
	if (context_)
		context_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), Brush(ink), width);
}

void ui::Painter::Dot(float cx, float cy, float radius, Ink ink)
{
	if (context_)
		context_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), Brush(ink));
}

void ui::Painter::Bar(const D2D1_RECT_F& rect, float fraction, Ink trackInk, Ink fillInk, float radius)
{
	FillRound(rect, radius, trackInk);

	fraction = std::clamp(fraction, 0.0f, 1.0f);
	if (fraction <= 0.0f)
		return;

	const float width = (rect.right - rect.left) * fraction;
	FillRound(D2D1::RectF(rect.left, rect.top, rect.left + std::max(width, radius * 2.0f), rect.bottom),
		radius, fillInk);
}

D2D1_SIZE_F ui::Painter::Measure(const std::wstring& text, Font font)
{
	if (dwrite_ == nullptr || text.empty())
		return D2D1::SizeF(0.0f, 0.0f);

	ComPtr<IDWriteTextLayout> layout;
	if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
		Format(font), 4096.0f, 256.0f, &layout)))
		return D2D1::SizeF(0.0f, 0.0f);

	DWRITE_TEXT_METRICS metrics{};
	layout->GetMetrics(&metrics);
	return D2D1::SizeF(metrics.widthIncludingTrailingWhitespace, metrics.height);
}

std::wstring ui::Painter::Ellipsize(const std::wstring& text, Font font, float maxWidth)
{
	if (text.empty() || maxWidth <= 0.0f)
		return {};

	if (Measure(text, font).width <= maxWidth)
		return text;

	const std::wstring suffix = L"...";
	std::wstring trimmed = text;
	while (!trimmed.empty() && Measure(trimmed + suffix, font).width > maxWidth)
		trimmed.pop_back();

	return trimmed + suffix;
}

float ui::Painter::Pill(float x, float y, const std::wstring& text, Ink fill, Ink textInk, float height)
{
	const D2D1_SIZE_F size = Measure(text, Font::Small);
	const float width = size.width + 20.0f;

	const D2D1_RECT_F rect = D2D1::RectF(x, y, x + width, y + height);
	FillRound(rect, height * 0.5f, fill);
	Text(text, rect, Font::Small, textInk, DWRITE_TEXT_ALIGNMENT_CENTER);

	return width;
}
