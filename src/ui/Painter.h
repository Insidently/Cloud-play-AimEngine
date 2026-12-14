#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>

namespace ui {

enum class Ink
{
	Bg,
	Panel,
	PanelAlt,
	Stroke,
	StrokeStrong,
	Text,
	Muted,
	Accent,
	AccentSoft,
	Ok,
	OkSoft,
	Warn,
	WarnSoft,
	Danger,
	DangerSoft,
	Track,
	Scrim,
	White,
};

enum class Font
{
	Title,
	Heading,
	Body,
	Small,
	Mono,
};

class Painter
{
public:
	bool Init(ID2D1DeviceContext* context, IDWriteFactory* dwrite);
	void Bind(ID2D1DeviceContext* context) { context_ = context; }
	// Scales the whole UI (text and widgets) with the window size.
	void SetScale(float scale);

	ID2D1DeviceContext* Context() const { return context_; }
	ID2D1SolidColorBrush* Brush(Ink ink) const;

	void Clear(Ink ink);
	// Re-tints the accent brushes so the overlay follows the menu colour.
	void SetAccent(unsigned rgb);

	void FillRect(const D2D1_RECT_F& rect, Ink ink);
	void FillRound(const D2D1_RECT_F& rect, float radius, Ink ink);
	void FillRound(const D2D1_RECT_F& rect, float radius, Ink ink, float opacity);
	void StrokeRound(const D2D1_RECT_F& rect, float radius, Ink ink, float width = 1.0f);
	void Panel(const D2D1_RECT_F& rect, float radius, Ink fill, Ink stroke, float strokeWidth = 1.0f);

	// Clips subsequent drawing to a rectangle (used by the scrolling panel).
	void PushClip(const D2D1_RECT_F& rect);
	void PopClip();

	void Text(const std::wstring& text, const D2D1_RECT_F& rect, Font font, Ink ink,
		DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING);
	void TextAt(const std::wstring& text, float x, float centerY, float width, Font font, Ink ink);
	void TextRight(const std::wstring& text, float right, float centerY, float width, Font font, Ink ink);

	void Line(float x1, float y1, float x2, float y2, Ink ink, float width = 1.0f);
	void StrokeRect(const D2D1_RECT_F& rect, Ink ink, float width = 1.0f);
	void Ring(float cx, float cy, float radius, Ink ink, float width = 1.0f);
	void Dot(float cx, float cy, float radius, Ink ink);
	void Bar(const D2D1_RECT_F& rect, float fraction, Ink trackInk, Ink fillInk, float radius = 3.0f);

	D2D1_SIZE_F Measure(const std::wstring& text, Font font);
	std::wstring Ellipsize(const std::wstring& text, Font font, float maxWidth);
	float Pill(float x, float y, const std::wstring& text, Ink fill, Ink textInk, float height = 22.0f);

private:
	IDWriteTextFormat* Format(Font font) const;

	ID2D1DeviceContext* context_ = nullptr;
	IDWriteFactory* dwrite_ = nullptr;
	int clipDepth_ = 0;
	ID2D1SolidColorBrush* brushes_[18]{};
	IDWriteTextFormat* title_ = nullptr;
	IDWriteTextFormat* heading_ = nullptr;
	IDWriteTextFormat* body_ = nullptr;
	IDWriteTextFormat* small_ = nullptr;
	IDWriteTextFormat* mono_ = nullptr;
};

}
