#ifndef _WIN32

#include "gdiplus_qt.h"

#include <QByteArray>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QString>
#include <QTextOption>

#include <algorithm>
#include <cstring>

namespace Gdiplus
{
	namespace
	{
		QString ToQString(const WCHAR* str, INT length)
		{
			if (!str)
				return QString();
			if (length < 0)
				return QString::fromStdWString(std::wstring(str));
			return QString::fromStdWString(std::wstring(str, static_cast<size_t>(length)));
		}

		int QtAlignmentFlags(const StringFormat* fmt)
		{
			int flags = 0;
			const StringAlignment hAlign = fmt ? fmt->Alignment() : StringAlignmentNear;
			const StringAlignment vAlign = fmt ? fmt->LineAlignment() : StringAlignmentNear;
			switch (hAlign)
			{
			case StringAlignmentNear:   flags |= Qt::AlignLeft; break;
			case StringAlignmentCenter: flags |= Qt::AlignHCenter; break;
			case StringAlignmentFar:    flags |= Qt::AlignRight; break;
			}
			switch (vAlign)
			{
			case StringAlignmentNear:   flags |= Qt::AlignTop; break;
			case StringAlignmentCenter: flags |= Qt::AlignVCenter; break;
			case StringAlignmentFar:    flags |= Qt::AlignBottom; break;
			}
			if (!fmt || (fmt->Flags() & StringFormatFlagsNoWrap) == 0)
				flags |= Qt::TextWordWrap;
			return flags;
		}

		QImage ApplyColorMatrixToImage(const QImage& src, const ColorMatrix& m)
		{
			QImage argb = src.convertToFormat(QImage::Format_ARGB32);
			const int w = argb.width();
			const int h = argb.height();
			for (int y = 0; y < h; ++y)
			{
				uint8_t* row = argb.scanLine(y);
				for (int x = 0; x < w; ++x)
				{
					const float b = row[x * 4 + 0] / 255.0f;
					const float g = row[x * 4 + 1] / 255.0f;
					const float r = row[x * 4 + 2] / 255.0f;
					const float a = row[x * 4 + 3] / 255.0f;

					const float nr = r * m.m[0][0] + g * m.m[1][0] + b * m.m[2][0] + a * m.m[3][0] + m.m[4][0];
					const float ng = r * m.m[0][1] + g * m.m[1][1] + b * m.m[2][1] + a * m.m[3][1] + m.m[4][1];
					const float nb = r * m.m[0][2] + g * m.m[1][2] + b * m.m[2][2] + a * m.m[3][2] + m.m[4][2];
					const float na = r * m.m[0][3] + g * m.m[1][3] + b * m.m[2][3] + a * m.m[3][3] + m.m[4][3];

					row[x * 4 + 0] = static_cast<uint8_t>(std::clamp(nb, 0.0f, 1.0f) * 255.0f + 0.5f);
					row[x * 4 + 1] = static_cast<uint8_t>(std::clamp(ng, 0.0f, 1.0f) * 255.0f + 0.5f);
					row[x * 4 + 2] = static_cast<uint8_t>(std::clamp(nr, 0.0f, 1.0f) * 255.0f + 0.5f);
					row[x * 4 + 3] = static_cast<uint8_t>(std::clamp(na, 0.0f, 1.0f) * 255.0f + 0.5f);
				}
			}
			return argb.convertToFormat(QImage::Format_ARGB32_Premultiplied);
		}
	}  // namespace

	void ImageAttributes::SetColorMatrix(const ColorMatrix* matrix, ColorMatrixFlags, ColorAdjustType)
	{
		if (matrix)
		{
			matrix_ = *matrix;
			hasColorMatrix_ = true;
		}
		else
		{
			hasColorMatrix_ = false;
		}
	}

	bool ImageAttributes::IsPureAlphaScale(float& alphaOut) const
	{
		if (!hasColorMatrix_)
		{
			alphaOut = 1.0f;
			return true;
		}
		constexpr float kEps = 1e-4f;
		for (int r = 0; r < 5; ++r)
		{
			for (int c = 0; c < 5; ++c)
			{
				if (r == 3 && c == 3)
					continue;
				const float expected = (r == c) ? 1.0f : 0.0f;
				if (std::fabs(matrix_.m[r][c] - expected) > kEps)
					return false;
			}
		}
		alphaOut = std::clamp(matrix_.m[3][3], 0.0f, 1.0f);
		return true;
	}

	Bitmap::Bitmap(int width, int height, int format)
	{
		if (width <= 0 || height <= 0)
		{
			status_ = InvalidParameter;
			return;
		}
		const QImage::Format qfmt = (format == PixelFormat32bppARGB)
			? QImage::Format_ARGB32
			: QImage::Format_ARGB32_Premultiplied;
		image_ = QImage(width, height, qfmt);
		if (image_.isNull())
		{
			status_ = OutOfMemory;
			return;
		}
		image_.fill(Qt::transparent);
		status_ = Ok;
	}

	Bitmap::Bitmap(int width, int height, int stride, int format, BYTE* scan0)
	{
		if (width <= 0 || height <= 0 || !scan0)
		{
			status_ = InvalidParameter;
			return;
		}
		const QImage::Format qfmt = (format == PixelFormat32bppARGB)
			? QImage::Format_ARGB32
			: QImage::Format_ARGB32_Premultiplied;
		image_ = QImage(scan0, width, height, stride, qfmt);
		status_ = image_.isNull() ? GenericError : Ok;
	}

	Bitmap::Bitmap(const wchar_t* filename)
	{
		if (!filename || !*filename)
		{
			status_ = InvalidParameter;
			return;
		}
		QImage loaded(QString::fromStdWString(filename));
		if (loaded.isNull())
		{
			status_ = GenericError;
			return;
		}
		image_ = loaded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
		status_ = Ok;
	}

	Bitmap::Bitmap(const char* filename)
	{
		if (!filename || !*filename)
		{
			status_ = InvalidParameter;
			return;
		}
		QImage loaded(QString::fromUtf8(filename));
		if (loaded.isNull())
		{
			status_ = GenericError;
			return;
		}
		image_ = loaded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
		status_ = Ok;
	}

	Bitmap* Bitmap::FromMemory(const uint8_t* data, size_t size)
	{
		if (!data || size == 0)
			return nullptr;
		QImage loaded;
		if (!loaded.loadFromData(data, static_cast<int>(size)))
			return nullptr;
		auto* bmp = new Bitmap();
		bmp->image_ = loaded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
		bmp->status_ = bmp->image_.isNull() ? GenericError : Ok;
		return bmp;
	}

	Status Bitmap::LockBits(const Rect* rect, UINT, int format, BitmapData* lockedBitmapData)
	{
		if (!lockedBitmapData || image_.isNull())
			return InvalidParameter;

		const int x = rect ? std::clamp(rect->X, 0, image_.width()) : 0;
		const int y = rect ? std::clamp(rect->Y, 0, image_.height()) : 0;
		const int w = rect ? std::clamp(rect->Width, 0, image_.width() - x) : image_.width();
		const int h = rect ? std::clamp(rect->Height, 0, image_.height() - y) : image_.height();
		if (w <= 0 || h <= 0)
			return InvalidParameter;

		const QImage::Format wantedFmt = (format == PixelFormat32bppARGB)
			? QImage::Format_ARGB32
			: QImage::Format_ARGB32_Premultiplied;

		if (image_.format() == wantedFmt)
		{
			lockedCopy_ = false;
			lockedBitmapData->Width = static_cast<UINT>(w);
			lockedBitmapData->Height = static_cast<UINT>(h);
			lockedBitmapData->Stride = static_cast<INT>(image_.bytesPerLine());
			lockedBitmapData->PixelFormat = format;
			lockedBitmapData->Scan0 = image_.scanLine(y) + x * 4;
			return Ok;
		}

		// Format conversion fallback
		lockedCopy_ = true;
		lockedRect_ = Rect(x, y, w, h);
		lockBuffer_ = image_.copy(x, y, w, h).convertToFormat(wantedFmt);
		lockedBitmapData->Width = static_cast<UINT>(w);
		lockedBitmapData->Height = static_cast<UINT>(h);
		lockedBitmapData->Stride = static_cast<INT>(lockBuffer_.bytesPerLine());
		lockedBitmapData->PixelFormat = format;
		lockedBitmapData->Scan0 = lockBuffer_.bits();
		return Ok;
	}

	Status Bitmap::UnlockBits(BitmapData*)
	{
		if (lockedCopy_)
		{
			QImage converted = lockBuffer_.convertToFormat(image_.format());
			QPainter p(&image_);
			p.setCompositionMode(QPainter::CompositionMode_Source);
			p.drawImage(lockedRect_.X, lockedRect_.Y, converted);
			p.end();
			lockBuffer_ = QImage();
			lockedCopy_ = false;
		}
		return Ok;
	}

	void GraphicsPath::AddArc(float x, float y, float width, float height, float startAngle, float sweepAngle)
	{
		const QRectF rect(x, y, width, height);
		// GDI+ measures angles clockwise from +X (3 o'clock); Qt measures counter-clockwise.
		const double qtStart = -static_cast<double>(startAngle);
		const double qtSweep = -static_cast<double>(sweepAngle);
		if (!figureOpen_)
		{
			path_.arcMoveTo(rect, qtStart);
			figureOpen_ = true;
		}
		path_.arcTo(rect, qtStart, qtSweep);
	}

	void GraphicsPath::AddPolygon(const PointF* points, int count)
	{
		if (!points || count <= 0)
			return;
		QPolygonF poly;
		poly.reserve(count);
		for (int i = 0; i < count; ++i)
			poly.append(QPointF(points[i].X, points[i].Y));
		path_.addPolygon(poly);
		path_.closeSubpath();
		figureOpen_ = false;
	}

	QBrush LinearGradientBrush::ToQBrush() const
	{
		QLinearGradient grad;
		if (mode_ == LinearGradientModeVertical)
		{
			grad.setStart(rect_.X, rect_.Y);
			grad.setFinalStop(rect_.X, rect_.Y + rect_.Height);
		}
		else
		{
			grad.setStart(rect_.X, rect_.Y);
			grad.setFinalStop(rect_.X + rect_.Width, rect_.Y);
		}
		grad.setColorAt(0.0, c1_.ToQColor());
		grad.setColorAt(1.0, c2_.ToQColor());
		return QBrush(grad);
	}

	QPen Pen::ToQPen() const
	{
		QPen pen(color_.ToQColor(), static_cast<qreal>(width_));
		switch (join_)
		{
		case LineJoinRound: pen.setJoinStyle(Qt::RoundJoin); break;
		case LineJoinBevel: pen.setJoinStyle(Qt::BevelJoin); break;
		case LineJoinMiter: pen.setJoinStyle(Qt::MiterJoin); break;
		}
		return pen;
	}

	const FontFamily* FontFamily::GenericSansSerif()
	{
		static const FontFamily kGeneric(L"Sans Serif");
		return &kGeneric;
	}

	Status FontFamily::GetFamilyName(WCHAR name[LF_FACESIZE]) const
	{
		if (!name)
			return InvalidParameter;
		const size_t n = std::min(name_.size(), static_cast<size_t>(LF_FACESIZE - 1));
		std::wmemcpy(name, name_.data(), n);
		name[n] = L'\0';
		return Ok;
	}

	Status PrivateFontCollection::AddMemoryFont(const void* memory, INT length)
	{
		if (!memory || length <= 0)
			return InvalidParameter;
		const QByteArray bytes(static_cast<const char*>(memory), length);
		const int fontId = QFontDatabase::addApplicationFontFromData(bytes);
		if (fontId < 0)
			return GenericError;
		const QStringList loadedFamilies = QFontDatabase::applicationFontFamilies(fontId);
		for (const QString& fam : loadedFamilies)
			families_.push_back(fam.toStdWString());
		return Ok;
	}

	Status PrivateFontCollection::GetFamilies(INT numSought, FontFamily* gpfamilies, INT* numFound) const
	{
		if (!gpfamilies || !numFound || numSought <= 0)
			return InvalidParameter;
		const INT count = std::min(numSought, static_cast<INT>(families_.size()));
		for (INT i = 0; i < count; ++i)
			gpfamilies[i] = FontFamily(families_[static_cast<size_t>(i)]);
		*numFound = count;
		return Ok;
	}

	Font::Font(const FontFamily* family, float emSize, int style, Unit)
		: pixelSize_(emSize)
	{
		const QString famName = family ? QString::fromStdWString(family->Name()) : QStringLiteral("Sans Serif");
		font_ = QFont(famName);
		font_.setPixelSize(std::max(1, static_cast<int>(std::lround(emSize))));
		font_.setBold((style & FontStyleBold) != 0);
		font_.setItalic((style & FontStyleItalic) != 0);
		font_.setHintingPreference(QFont::PreferDefaultHinting);
		font_.setStyleStrategy(QFont::PreferAntialias);
	}

	Graphics::Graphics(Bitmap* bitmap)
		: target_(bitmap ? &bitmap->GetQImage() : nullptr)
	{
		if (target_ && !target_->isNull())
		{
			painter_ = std::make_unique<QPainter>(target_);
			painter_->setRenderHint(QPainter::SmoothPixmapTransform, true);
			painter_->setRenderHint(QPainter::TextAntialiasing, true);
		}
	}

	Graphics::~Graphics()
	{
		if (painter_ && painter_->isActive())
			painter_->end();
	}

	void Graphics::SetSmoothingMode(SmoothingMode mode)
	{
		if (painter_)
			painter_->setRenderHint(QPainter::Antialiasing, mode == SmoothingModeAntiAlias);
	}

	void Graphics::SetInterpolationMode(InterpolationMode mode)
	{
		interpolationMode_ = mode;
		if (painter_)
			painter_->setRenderHint(QPainter::SmoothPixmapTransform, mode != InterpolationModeNearestNeighbor);
	}

	void Graphics::SetCompositingMode(CompositingMode mode)
	{
		if (!painter_)
			return;
		painter_->setCompositionMode(mode == CompositingModeSourceCopy
			? QPainter::CompositionMode_Source
			: QPainter::CompositionMode_SourceOver);
	}

	void Graphics::Flush(FlushIntention)
	{
		// QImage QPainter renders synchronously directly into the backing buffer.
	}

	void Graphics::Clear(const Color& color)
	{
		if (!painter_ || !target_)
			return;
		painter_->save();
		painter_->setClipping(false);
		painter_->setCompositionMode(QPainter::CompositionMode_Source);
		painter_->fillRect(target_->rect(), color.ToQColor());
		painter_->restore();
	}

	void Graphics::SetClip(const Region* region)
	{
		if (!painter_)
			return;
		if (region)
			painter_->setClipPath(region->GetQPainterPath());
		else
			painter_->setClipping(false);
	}

	void Graphics::ResetClip()
	{
		if (painter_)
			painter_->setClipping(false);
	}

	void Graphics::FillRectangle(const Brush* brush, int x, int y, int w, int h)
	{
		if (!painter_ || !brush)
			return;
		painter_->fillRect(QRectF(x, y, w, h), brush->ToQBrush());
	}

	void Graphics::FillRectangle(const Brush* brush, float x, float y, float w, float h)
	{
		if (!painter_ || !brush)
			return;
		painter_->fillRect(QRectF(x, y, w, h), brush->ToQBrush());
	}

	void Graphics::FillEllipse(const Brush* brush, const RectF& rect)
	{
		if (!painter_ || !brush)
			return;
		painter_->save();
		painter_->setPen(Qt::NoPen);
		painter_->setBrush(brush->ToQBrush());
		painter_->drawEllipse(QRectF(rect.X, rect.Y, rect.Width, rect.Height));
		painter_->restore();
	}

	void Graphics::FillEllipse(const Brush* brush, int x, int y, int w, int h)
	{
		FillEllipse(brush, RectF(static_cast<float>(x), static_cast<float>(y),
			static_cast<float>(w), static_cast<float>(h)));
	}

	void Graphics::DrawEllipse(const Pen* pen, const RectF& rect)
	{
		if (!painter_ || !pen)
			return;
		painter_->save();
		painter_->setBrush(Qt::NoBrush);
		painter_->setPen(pen->ToQPen());
		painter_->drawEllipse(QRectF(rect.X, rect.Y, rect.Width, rect.Height));
		painter_->restore();
	}

	void Graphics::FillPath(const Brush* brush, const GraphicsPath* path)
	{
		if (!painter_ || !brush || !path)
			return;
		painter_->fillPath(path->GetQPainterPath(), brush->ToQBrush());
	}

	void Graphics::DrawPath(const Pen* pen, const GraphicsPath* path)
	{
		if (!painter_ || !pen || !path)
			return;
		painter_->strokePath(path->GetQPainterPath(), pen->ToQPen());
	}

	void Graphics::DrawImage(Bitmap* image, int x, int y)
	{
		if (!painter_ || !image || image->GetQImage().isNull())
			return;
		painter_->drawImage(x, y, image->GetQImage());
	}

	void Graphics::DrawImage(Bitmap* image, float x, float y)
	{
		if (!painter_ || !image || image->GetQImage().isNull())
			return;
		painter_->drawImage(QPointF(x, y), image->GetQImage());
	}

	void Graphics::DrawImage(Bitmap* image, int x, int y, int w, int h)
	{
		DrawImage(image, RectF(static_cast<float>(x), static_cast<float>(y),
			static_cast<float>(w), static_cast<float>(h)));
	}

	void Graphics::DrawImage(Bitmap* image, float x, float y, float w, float h)
	{
		DrawImage(image, RectF(x, y, w, h));
	}

	void Graphics::DrawImage(Bitmap* image, const RectF& dest)
	{
		if (!painter_ || !image || image->GetQImage().isNull())
			return;
		const QImage& src = image->GetQImage();
		// High-quality downscale when shrinking large assets smoothly
		if (interpolationMode_ != InterpolationModeNearestNeighbor &&
			(src.width() > dest.Width * 1.5f || src.height() > dest.Height * 1.5f) &&
			dest.Width >= 1.0f && dest.Height >= 1.0f)
		{
			const QImage scaled = src.scaled(
				std::max(1, static_cast<int>(std::lround(dest.Width))),
				std::max(1, static_cast<int>(std::lround(dest.Height))),
				Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
			painter_->drawImage(QRectF(dest.X, dest.Y, dest.Width, dest.Height), scaled);
			return;
		}
		painter_->drawImage(QRectF(dest.X, dest.Y, dest.Width, dest.Height), src);
	}

	void Graphics::DrawImage(Bitmap* image, const Rect& dest, int srcX, int srcY, int srcW, int srcH,
		Unit srcUnit, const ImageAttributes* attrs)
	{
		DrawImage(image,
			RectF(static_cast<float>(dest.X), static_cast<float>(dest.Y),
				static_cast<float>(dest.Width), static_cast<float>(dest.Height)),
			static_cast<float>(srcX), static_cast<float>(srcY),
			static_cast<float>(srcW), static_cast<float>(srcH),
			srcUnit, attrs);
	}

	void Graphics::DrawImage(Bitmap* image, const RectF& dest, float srcX, float srcY, float srcW, float srcH,
		Unit, const ImageAttributes* attrs)
	{
		if (!painter_ || !image || image->GetQImage().isNull())
			return;

		const QRectF targetRect(dest.X, dest.Y, dest.Width, dest.Height);
		const QRectF sourceRect(srcX, srcY, srcW, srcH);

		float pureAlpha = 1.0f;
		const bool hasMatrix = attrs && attrs->HasColorMatrix();
		const bool pureAlphaOnly = !hasMatrix || attrs->IsPureAlphaScale(pureAlpha);

		painter_->save();
		if (pureAlphaOnly && pureAlpha < 1.0f)
			painter_->setOpacity(painter_->opacity() * static_cast<qreal>(pureAlpha));

		if (!pureAlphaOnly)
		{
			const QImage tinted = ApplyColorMatrixToImage(image->GetQImage(), attrs->GetColorMatrix());
			painter_->drawImage(targetRect, tinted, sourceRect);
		}
		else
		{
			const QImage& src = image->GetQImage();
			if (interpolationMode_ != InterpolationModeNearestNeighbor &&
				(srcW > dest.Width * 1.5f || srcH > dest.Height * 1.5f) &&
				dest.Width >= 1.0f && dest.Height >= 1.0f)
			{
				const QRect cropRect = sourceRect.toAlignedRect().intersected(src.rect());
				if (!cropRect.isEmpty())
				{
					const QImage cropped = (cropRect == src.rect()) ? src : src.copy(cropRect);
					const QImage scaled = cropped.scaled(
						std::max(1, static_cast<int>(std::lround(dest.Width))),
						std::max(1, static_cast<int>(std::lround(dest.Height))),
						Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
					painter_->drawImage(targetRect, scaled);
					painter_->restore();
					return;
				}
			}
			painter_->drawImage(targetRect, src, sourceRect);
		}
		painter_->restore();
	}

	void Graphics::DrawString(const WCHAR* string, INT length, const Font* font, const RectF& layoutRect,
		const StringFormat* format, const Brush* brush)
	{
		if (!painter_ || !string || !font || !brush)
			return;
		QString text = ToQString(string, length);
		if (text.isEmpty())
			return;

		painter_->save();
		painter_->setFont(font->GetQFont());
		painter_->setPen(QPen(brush->ToQBrush(), 0));

		const bool noWrap = format && (format->Flags() & StringFormatFlagsNoWrap) != 0;
		const bool noClip = format && (format->Flags() & StringFormatFlagsNoClip) != 0;
		if (noWrap && format && format->Trimming() == StringTrimmingEllipsisCharacter && layoutRect.Width > 0.0f)
		{
			const QFontMetricsF fm(font->GetQFont());
			text = fm.elidedText(text, Qt::ElideRight, static_cast<qreal>(layoutRect.Width));
		}

		int flags = QtAlignmentFlags(format);
		if (noClip)
			flags |= Qt::TextDontClip;
		if (noWrap)
			flags |= Qt::TextSingleLine;

		painter_->drawText(QRectF(layoutRect.X, layoutRect.Y, layoutRect.Width, layoutRect.Height), flags, text);
		painter_->restore();
	}

	void Graphics::MeasureString(const WCHAR* string, INT length, const Font* font, const RectF& layoutRect,
		const StringFormat* format, RectF* boundingBox) const
	{
		if (!boundingBox)
			return;
		*boundingBox = RectF();
		if (!string || !font)
			return;
		const QString text = ToQString(string, length);
		if (text.isEmpty())
			return;

		const QFontMetricsF fm(font->GetQFont());
		const bool noWrap = format && (format->Flags() & StringFormatFlagsNoWrap) != 0;
		if (noWrap)
		{
			// GDI+ MeasureString adds small horizontal overhang padding (~1/6 em each side)
			const qreal advance = fm.horizontalAdvance(text);
			const qreal height = fm.height();
			boundingBox->X = layoutRect.X;
			boundingBox->Y = layoutRect.Y;
			boundingBox->Width = static_cast<float>(advance + 2.0);
			boundingBox->Height = static_cast<float>(height);
			return;
		}

		const int flags = QtAlignmentFlags(format);
		const QRectF bounds = fm.boundingRect(
			QRectF(layoutRect.X, layoutRect.Y, layoutRect.Width, layoutRect.Height), flags, text);
		boundingBox->X = static_cast<float>(bounds.x());
		boundingBox->Y = static_cast<float>(bounds.y());
		boundingBox->Width = static_cast<float>(bounds.width() + 2.0);
		boundingBox->Height = static_cast<float>(bounds.height());
	}
}  // namespace Gdiplus

#endif  // !_WIN32
