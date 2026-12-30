#pragma once

#ifndef _WIN32

#include "win_compat.h"

#include <QColor>
#include <QFont>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QTransform>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

constexpr int PixelFormat32bppPARGB = 0x000E200B;
constexpr int PixelFormat32bppARGB = 0x0026200A;

namespace Gdiplus
{
	enum Status
	{
		Ok = 0,
		GenericError = 1,
		InvalidParameter = 2,
		OutOfMemory = 3,
	};

	enum Unit
	{
		UnitPixel = 2,
	};

	enum FontStyle
	{
		FontStyleRegular = 0,
		FontStyleBold = 1,
		FontStyleItalic = 2,
	};

	enum SmoothingMode
	{
		SmoothingModeDefault = 0,
		SmoothingModeAntiAlias = 4,
	};

	enum InterpolationMode
	{
		InterpolationModeDefault = 0,
		InterpolationModeNearestNeighbor = 5,
		InterpolationModeHighQualityBicubic = 7,
	};

	enum PixelOffsetMode
	{
		PixelOffsetModeDefault = 0,
		PixelOffsetModeHighQuality = 2,
	};

	enum CompositingMode
	{
		CompositingModeSourceOver = 0,
		CompositingModeSourceCopy = 1,
	};

	enum TextRenderingHint
	{
		TextRenderingHintSystemDefault = 0,
		TextRenderingHintAntiAliasGridFit = 3,
	};

	enum FlushIntention
	{
		FlushIntentionFlush = 0,
		FlushIntentionSync = 1,
	};

	enum LineJoin
	{
		LineJoinMiter = 0,
		LineJoinBevel = 1,
		LineJoinRound = 2,
	};

	enum LinearGradientMode
	{
		LinearGradientModeHorizontal = 0,
		LinearGradientModeVertical = 1,
	};

	enum StringAlignment
	{
		StringAlignmentNear = 0,
		StringAlignmentCenter = 1,
		StringAlignmentFar = 2,
	};

	enum StringTrimming
	{
		StringTrimmingNone = 0,
		StringTrimmingCharacter = 1,
		StringTrimmingWord = 2,
		StringTrimmingEllipsisCharacter = 3,
		StringTrimmingEllipsisWord = 4,
	};

	enum StringFormatFlags
	{
		StringFormatFlagsMeasureTrailingSpaces = 0x00000800,
		StringFormatFlagsNoWrap = 0x00001000,
		StringFormatFlagsNoClip = 0x00004000,
	};

	enum ImageLockMode
	{
		ImageLockModeRead = 0x0001,
		ImageLockModeWrite = 0x0002,
	};

	enum WrapMode
	{
		WrapModeTile = 0,
		WrapModeTileFlipXY = 3,
		WrapModeClamp = 4,
	};

	enum ColorMatrixFlags
	{
		ColorMatrixFlagsDefault = 0,
	};

	enum ColorAdjustType
	{
		ColorAdjustTypeDefault = 0,
		ColorAdjustTypeBitmap = 1,
	};

	struct GdiplusStartupInput
	{
		uint32_t GdiplusVersion = 1;
	};

	inline Status GdiplusStartup(ULONG_PTR* token, const GdiplusStartupInput*, void*)
	{
		if (token)
			*token = 1;
		return Ok;
	}

	inline void GdiplusShutdown(ULONG_PTR) {}

	class Color
	{
	public:
		Color() : argb_(0xFF000000u) {}
		Color(BYTE a, BYTE r, BYTE g, BYTE b)
			: argb_((uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b)) {}
		Color(BYTE r, BYTE g, BYTE b)
			: Color(255, r, g, b) {}

		BYTE GetA() const { return static_cast<BYTE>((argb_ >> 24) & 0xFF); }
		BYTE GetR() const { return static_cast<BYTE>((argb_ >> 16) & 0xFF); }
		BYTE GetG() const { return static_cast<BYTE>((argb_ >> 8) & 0xFF); }
		BYTE GetB() const { return static_cast<BYTE>(argb_ & 0xFF); }
		QColor ToQColor() const { return QColor(GetR(), GetG(), GetB(), GetA()); }

	private:
		uint32_t argb_;
	};

	struct PointF
	{
		float X = 0.0f;
		float Y = 0.0f;
		PointF() = default;
		PointF(float x, float y) : X(x), Y(y) {}
	};

	struct Rect
	{
		int X = 0;
		int Y = 0;
		int Width = 0;
		int Height = 0;
		Rect() = default;
		Rect(int x, int y, int w, int h) : X(x), Y(y), Width(w), Height(h) {}
	};

	struct RectF
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
		RectF() = default;
		RectF(float x, float y, float w, float h) : X(x), Y(y), Width(w), Height(h) {}
		void Inflate(float dx, float dy)
		{
			X -= dx;
			Y -= dy;
			Width += dx * 2.0f;
			Height += dy * 2.0f;
		}
	};

	struct ColorMatrix
	{
		float m[5][5];
	};

	class ImageAttributes
	{
	public:
		void SetColorMatrix(const ColorMatrix* matrix, ColorMatrixFlags = ColorMatrixFlagsDefault,
			ColorAdjustType = ColorAdjustTypeDefault);
		void SetWrapMode(WrapMode mode) { wrapMode_ = mode; }

		bool HasColorMatrix() const { return hasColorMatrix_; }
		const ColorMatrix& GetColorMatrix() const { return matrix_; }
		bool IsPureAlphaScale(float& alphaOut) const;
		WrapMode GetWrapMode() const { return wrapMode_; }

	private:
		bool hasColorMatrix_ = false;
		ColorMatrix matrix_{};
		WrapMode wrapMode_ = WrapModeClamp;
	};

	struct BitmapData
	{
		UINT Width = 0;
		UINT Height = 0;
		INT Stride = 0;
		INT PixelFormat = PixelFormat32bppPARGB;
		void* Scan0 = nullptr;
		UINT Reserved = 0;
	};

	class Bitmap
	{
	public:
		Bitmap(int width, int height, int format = PixelFormat32bppPARGB);
		Bitmap(int width, int height, int stride, int format, BYTE* scan0);
		explicit Bitmap(const wchar_t* filename);
		explicit Bitmap(const char* filename);
		static Bitmap* FromMemory(const uint8_t* data, size_t size);

		UINT GetWidth() const { return static_cast<UINT>(image_.width()); }
		UINT GetHeight() const { return static_cast<UINT>(image_.height()); }
		Status GetLastStatus() const { return status_; }

		Status LockBits(const Rect* rect, UINT flags, int format, BitmapData* lockedBitmapData);
		Status UnlockBits(BitmapData* lockedBitmapData);

		QImage& GetQImage() { return image_; }
		const QImage& GetQImage() const { return image_; }

	private:
		Bitmap() = default;
		QImage image_;
		Status status_ = Ok;
		bool lockedCopy_ = false;
		Rect lockedRect_{};
		QImage lockBuffer_;
	};

	class Matrix
	{
	public:
		void Translate(float dx, float dy)
		{
			transform_.translate(dx, dy);
		}
		void Scale(float sx, float sy)
		{
			transform_.scale(sx, sy);
		}
		const QTransform& GetQTransform() const { return transform_; }

	private:
		QTransform transform_;
	};

	class GraphicsPath
	{
	public:
		void Reset()
		{
			path_ = QPainterPath();
			figureOpen_ = false;
		}
		void StartFigure()
		{
			figureOpen_ = false;
		}
		void CloseFigure()
		{
			path_.closeSubpath();
			figureOpen_ = false;
		}
		void AddArc(float x, float y, float width, float height, float startAngle, float sweepAngle);
		void AddEllipse(const RectF& rect)
		{
			path_.addEllipse(QRectF(rect.X, rect.Y, rect.Width, rect.Height));
			figureOpen_ = false;
		}
		void AddPolygon(const PointF* points, int count);
		void Transform(const Matrix* matrix)
		{
			if (matrix)
				path_ = matrix->GetQTransform().map(path_);
		}

		const QPainterPath& GetQPainterPath() const { return path_; }

	private:
		QPainterPath path_;
		bool figureOpen_ = false;
	};

	class Region
	{
	public:
		explicit Region(const GraphicsPath* path)
		{
			if (path)
				clipPath_ = path->GetQPainterPath();
		}
		const QPainterPath& GetQPainterPath() const { return clipPath_; }

	private:
		QPainterPath clipPath_;
	};

	class Brush
	{
	public:
		virtual ~Brush() = default;
		virtual QBrush ToQBrush() const = 0;
	};

	class SolidBrush : public Brush
	{
	public:
		explicit SolidBrush(const Color& color) : color_(color) {}
		QBrush ToQBrush() const override { return QBrush(color_.ToQColor()); }

	private:
		Color color_;
	};

	class LinearGradientBrush : public Brush
	{
	public:
		LinearGradientBrush(const RectF& rect, const Color& color1, const Color& color2, LinearGradientMode mode)
			: rect_(rect), c1_(color1), c2_(color2), mode_(mode) {}
		QBrush ToQBrush() const override;

	private:
		RectF rect_;
		Color c1_;
		Color c2_;
		LinearGradientMode mode_;
	};

	class Pen
	{
	public:
		Pen(const Color& color, float width = 1.0f)
			: color_(color), width_(width) {}
		void SetLineJoin(LineJoin join) { join_ = join; }
		QPen ToQPen() const;

	private:
		Color color_;
		float width_ = 1.0f;
		LineJoin join_ = LineJoinMiter;
	};

	class FontFamily
	{
	public:
		FontFamily() = default;
		explicit FontFamily(const std::wstring& name) : name_(name) {}
		static const FontFamily* GenericSansSerif();
		Status GetFamilyName(WCHAR name[LF_FACESIZE]) const;
		const std::wstring& Name() const { return name_; }

	private:
		std::wstring name_ = L"Sans Serif";
	};

	class PrivateFontCollection
	{
	public:
		Status AddMemoryFont(const void* memory, INT length);
		INT GetFamilyCount() const { return static_cast<INT>(families_.size()); }
		Status GetFamilies(INT numSought, FontFamily* gpfamilies, INT* numFound) const;

	private:
		std::vector<std::wstring> families_;
	};

	class Font
	{
	public:
		Font(const FontFamily* family, float emSize, int style = FontStyleRegular, Unit = UnitPixel);
		const QFont& GetQFont() const { return font_; }
		float PixelSize() const { return pixelSize_; }

	private:
		QFont font_;
		float pixelSize_ = 16.0f;
	};

	class StringFormat
	{
	public:
		explicit StringFormat(int formatFlags = 0) : flags_(formatFlags) {}
		void SetAlignment(StringAlignment align) { align_ = align; }
		void SetLineAlignment(StringAlignment align) { lineAlign_ = align; }
		void SetTrimming(StringTrimming trimming) { trimming_ = trimming; }

		int Flags() const { return flags_; }
		StringAlignment Alignment() const { return align_; }
		StringAlignment LineAlignment() const { return lineAlign_; }
		StringTrimming Trimming() const { return trimming_; }

	private:
		int flags_ = 0;
		StringAlignment align_ = StringAlignmentNear;
		StringAlignment lineAlign_ = StringAlignmentNear;
		StringTrimming trimming_ = StringTrimmingNone;
	};

	class Graphics
	{
	public:
		explicit Graphics(Bitmap* bitmap);
		~Graphics();

		Graphics(const Graphics&) = delete;
		Graphics& operator=(const Graphics&) = delete;

		void SetSmoothingMode(SmoothingMode mode);
		void SetInterpolationMode(InterpolationMode mode);
		void SetPixelOffsetMode(PixelOffsetMode) {}
		void SetCompositingMode(CompositingMode mode);
		void SetTextRenderingHint(TextRenderingHint) {}
		void Flush(FlushIntention = FlushIntentionFlush);

		void Clear(const Color& color);
		void SetClip(const Region* region);
		void ResetClip();

		void FillRectangle(const Brush* brush, int x, int y, int w, int h);
		void FillRectangle(const Brush* brush, float x, float y, float w, float h);
		void FillEllipse(const Brush* brush, const RectF& rect);
		void FillEllipse(const Brush* brush, int x, int y, int w, int h);
		void DrawEllipse(const Pen* pen, const RectF& rect);
		void FillPath(const Brush* brush, const GraphicsPath* path);
		void DrawPath(const Pen* pen, const GraphicsPath* path);

		void DrawImage(Bitmap* image, int x, int y);
		void DrawImage(Bitmap* image, float x, float y);
		void DrawImage(Bitmap* image, int x, int y, int w, int h);
		void DrawImage(Bitmap* image, float x, float y, float w, float h);
		void DrawImage(Bitmap* image, const RectF& dest);
		void DrawImage(Bitmap* image, const Rect& dest, int srcX, int srcY, int srcW, int srcH,
			Unit srcUnit, const ImageAttributes* attrs = nullptr);
		void DrawImage(Bitmap* image, const RectF& dest, float srcX, float srcY, float srcW, float srcH,
			Unit srcUnit, const ImageAttributes* attrs = nullptr);

		void DrawString(const WCHAR* string, INT length, const Font* font, const RectF& layoutRect,
			const StringFormat* format, const Brush* brush);
		void MeasureString(const WCHAR* string, INT length, const Font* font, const RectF& layoutRect,
			const StringFormat* format, RectF* boundingBox) const;
		void MeasureString(const WCHAR* string, INT length, const Font* font, const PointF& origin,
			const StringFormat* format, RectF* boundingBox) const
		{
			MeasureString(string, length, font, RectF(origin.X, origin.Y, 10000.0f, 10000.0f), format, boundingBox);
		}

	private:
		QImage* target_ = nullptr;
		std::unique_ptr<QPainter> painter_;
		InterpolationMode interpolationMode_ = InterpolationModeHighQualityBicubic;
	};
}  // namespace Gdiplus

#endif  // !_WIN32
