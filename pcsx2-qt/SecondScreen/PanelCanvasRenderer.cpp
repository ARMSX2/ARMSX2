// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "PrecompiledHeader.h"

#include "SecondScreen/PanelCanvasRenderer.h"
#include "SecondScreen/GamePanelsABI.h"

#include <QtGui/QFont>
#include <QtGui/QFontMetricsF>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QRadialGradient>
#include <QtGui/QTransform>

#include <algorithm>
#include <cstring>
#include <vector>

namespace SecondScreen
{
	namespace
	{
		class StreamReader
		{
		public:
			StreamReader(const uint8_t* data, int len)
				: m_data(data)
				, m_len(len)
			{
			}

			bool AtEnd() const { return m_pos >= m_len; }
			bool Ok() const { return m_ok; }
			void Fail() { m_ok = false; }

			uint8_t ReadU8()
			{
				if (!m_ok || m_len - m_pos < 1)
				{
					m_ok = false;
					return 0;
				}
				return m_data[m_pos++];
			}

			int32_t ReadI32()
			{
				if (!m_ok || m_len - m_pos < 4)
				{
					m_ok = false;
					return 0;
				}
				uint32_t v = static_cast<uint32_t>(m_data[m_pos]) |
				             (static_cast<uint32_t>(m_data[m_pos + 1]) << 8) |
				             (static_cast<uint32_t>(m_data[m_pos + 2]) << 16) |
				             (static_cast<uint32_t>(m_data[m_pos + 3]) << 24);
				m_pos += 4;
				return static_cast<int32_t>(v);
			}

			uint32_t ReadU32() { return static_cast<uint32_t>(ReadI32()); }

			float ReadF32()
			{
				const uint32_t bits = ReadU32();
				float out = 0.0f;
				std::memcpy(&out, &bits, sizeof(out));
				return out;
			}

			QString ReadString()
			{
				const int32_t byte_len = ReadI32();
				if (!m_ok || byte_len < 0 || byte_len > m_len - m_pos)
				{
					m_ok = false;
					return {};
				}
				QString s = QString::fromUtf8(reinterpret_cast<const char*>(m_data + m_pos), byte_len);
				m_pos += byte_len;
				return s;
			}

			const uint8_t* ReadBytes(int count)
			{
				if (!m_ok || count < 0 || count > m_len - m_pos)
				{
					m_ok = false;
					return nullptr;
				}
				const uint8_t* ptr = m_data + m_pos;
				m_pos += count;
				return ptr;
			}

		private:
			const uint8_t* m_data;
			int m_len;
			int m_pos = 0;
			bool m_ok = true;
		};

		QColor ColorFromArgb(uint32_t argb)
		{
			return QColor::fromRgba(static_cast<QRgb>(argb));
		}

		QFont MakeFont(const QString& family, float pixel_size, int style)
		{
			QFont font;
			if (family == QStringLiteral("serif"))
				font.setFamily(QStringLiteral("DejaVu Serif"));
			else
				font.setFamily(QStringLiteral("DejaVu Sans"));
			font.setPixelSize(std::max(1, static_cast<int>(std::lround(pixel_size))));
			if (family == QStringLiteral("sans-serif-black"))
				font.setWeight(QFont::Black);
			else if ((style & 1) != 0)
				font.setWeight(QFont::Bold);
			else if (family == QStringLiteral("sans-serif-medium"))
				font.setWeight(QFont::Medium);
			else
				font.setWeight(QFont::Normal);
			font.setItalic((style & 2) != 0);
			return font;
		}

		struct DecodedPaint
		{
			uint32_t color = 0xff000000u;
			uint8_t style = 0; // 0=FILL, 1=STROKE, 2=FILL_AND_STROKE
			float stroke_width = 0.0f;
			uint8_t cap = 0;
			uint8_t join = 0;
			bool antialias = true;
			uint32_t tint = 0;
			QBrush brush;
			const QImage* clamp_bitmap = nullptr;
			QTransform bitmap_transform;
		};

		void FillClampedBitmap(QPainter& painter, const QPainterPath& clip_shape, const QImage& img, const QTransform& transform, bool antialias)
		{
			if (img.isNull() || img.width() <= 0 || img.height() <= 0)
				return;
			const QRectF bounds = clip_shape.boundingRect();
			bool invertible = false;
			const QTransform inv = transform.inverted(&invertible);
			if (!invertible)
				return;
			const QRectF local = inv.mapRect(bounds);
			const qreal w = static_cast<qreal>(img.width());
			const qreal h = static_cast<qreal>(img.height());

			painter.save();
			painter.setRenderHint(QPainter::Antialiasing, antialias);
			painter.setClipPath(clip_shape, Qt::IntersectClip);
			painter.setTransform(transform, true);

			// Extend the 4 corners and 4 edges to match Android's Shader.TileMode.CLAMP.
			const qreal x0 = std::min<qreal>(0.0, local.left() - 2.0);
			const qreal y0 = std::min<qreal>(0.0, local.top() - 2.0);
			const qreal x1 = std::max<qreal>(w, local.right() + 2.0);
			const qreal y1 = std::max<qreal>(h, local.bottom() + 2.0);

			if (x0 < 0.0 && y0 < 0.0)
				painter.fillRect(QRectF(x0, y0, -x0, -y0), QColor::fromRgba(img.pixel(0, 0)));
			if (x1 > w && y0 < 0.0)
				painter.fillRect(QRectF(w, y0, x1 - w, -y0), QColor::fromRgba(img.pixel(img.width() - 1, 0)));
			if (x0 < 0.0 && y1 > h)
				painter.fillRect(QRectF(x0, h, -x0, y1 - h), QColor::fromRgba(img.pixel(0, img.height() - 1)));
			if (x1 > w && y1 > h)
				painter.fillRect(QRectF(w, h, x1 - w, y1 - h), QColor::fromRgba(img.pixel(img.width() - 1, img.height() - 1)));

			if (y0 < 0.0)
				painter.drawImage(QRectF(0.0, y0, w, -y0), img, QRectF(0.0, 0.0, w, 1.0));
			if (y1 > h)
				painter.drawImage(QRectF(0.0, h, w, y1 - h), img, QRectF(0.0, h - 1.0, w, 1.0));
			if (x0 < 0.0)
				painter.drawImage(QRectF(x0, 0.0, -x0, h), img, QRectF(0.0, 0.0, 1.0, h));
			if (x1 > w)
				painter.drawImage(QRectF(w, 0.0, x1 - w, h), img, QRectF(w - 1.0, 0.0, 1.0, h));

			painter.drawImage(QPointF(0.0, 0.0), img);
			painter.restore();
		}

		DecodedPaint ReadPaint(StreamReader& r, const QHash<int32_t, QImage>& bitmaps)
		{
			DecodedPaint p;
			p.color = r.ReadU32();
			p.style = r.ReadU8();
			p.stroke_width = r.ReadF32();
			p.cap = r.ReadU8();
			p.join = r.ReadU8();
			p.antialias = r.ReadU8() != 0;
			p.tint = r.ReadU32();
			const uint8_t shader = r.ReadU8();

			p.brush = QBrush(ColorFromArgb(p.color));
			if (shader == SHADER_LINEAR)
			{
				const float x0 = r.ReadF32();
				const float y0 = r.ReadF32();
				const float x1 = r.ReadF32();
				const float y1 = r.ReadF32();
				const int32_t count = r.ReadI32();
				if (count <= 0 || count > 256)
				{
					r.Fail();
					return p;
				}
				std::vector<uint32_t> colors(static_cast<size_t>(count));
				for (int32_t i = 0; i < count; i++)
					colors[static_cast<size_t>(i)] = r.ReadU32();
				const bool has_pos = r.ReadU8() != 0;
				std::vector<float> pos;
				if (has_pos)
				{
					pos.resize(static_cast<size_t>(count));
					for (int32_t i = 0; i < count; i++)
						pos[static_cast<size_t>(i)] = r.ReadF32();
				}
				if (!r.Ok())
					return p;
				QLinearGradient grad(x0, y0, x1, y1);
				grad.setSpread(QGradient::PadSpread);
				for (size_t i = 0; i < colors.size(); i++)
				{
					const qreal stop = has_pos
						? std::clamp(static_cast<qreal>(pos[i]), 0.0, 1.0)
						: (colors.size() > 1 ? static_cast<qreal>(i) / static_cast<qreal>(colors.size() - 1) : 0.0);
					grad.setColorAt(stop, ColorFromArgb(colors[i]));
				}
				p.brush = QBrush(grad);
			}
			else if (shader == SHADER_RADIAL)
			{
				const float cx = r.ReadF32();
				const float cy = r.ReadF32();
				const float radius = std::max(0.001f, r.ReadF32());
				const int32_t count = r.ReadI32();
				if (count <= 0 || count > 256)
				{
					r.Fail();
					return p;
				}
				std::vector<uint32_t> colors(static_cast<size_t>(count));
				for (int32_t i = 0; i < count; i++)
					colors[static_cast<size_t>(i)] = r.ReadU32();
				const bool has_pos = r.ReadU8() != 0;
				std::vector<float> pos;
				if (has_pos)
				{
					pos.resize(static_cast<size_t>(count));
					for (int32_t i = 0; i < count; i++)
						pos[static_cast<size_t>(i)] = r.ReadF32();
				}
				if (!r.Ok())
					return p;
				QRadialGradient grad(cx, cy, radius);
				grad.setSpread(QGradient::PadSpread);
				for (size_t i = 0; i < colors.size(); i++)
				{
					const qreal stop = has_pos
						? std::clamp(static_cast<qreal>(pos[i]), 0.0, 1.0)
						: (colors.size() > 1 ? static_cast<qreal>(i) / static_cast<qreal>(colors.size() - 1) : 0.0);
					grad.setColorAt(stop, ColorFromArgb(colors[i]));
				}
				p.brush = QBrush(grad);
			}
			else if (shader == SHADER_BITMAP)
			{
				const int32_t bmp_id = r.ReadI32();
				const uint8_t tile_x = r.ReadU8();
				const uint8_t tile_y = r.ReadU8();
				const float sx = r.ReadF32();
				const float sy = r.ReadF32();
				const float tx = r.ReadF32();
				const float ty = r.ReadF32();
				auto it = bitmaps.constFind(bmp_id);
				if (it != bitmaps.constEnd())
				{
					QTransform t;
					t.translate(tx, ty);
					t.scale(sx, sy);
					QBrush b(*it);
					b.setTransform(t);
					p.brush = b;
					if (tile_x == TILE_CLAMP && tile_y == TILE_CLAMP)
					{
						p.clamp_bitmap = &(*it);
						p.bitmap_transform = t;
					}
				}
			}
			else if (shader != SHADER_NONE)
			{
				r.Fail();
			}
			return p;
		}

		QPainterPath ReadPath(StreamReader& r)
		{
			QPainterPath path;
			path.setFillRule(Qt::WindingFill);
			const int32_t cmd_count = r.ReadI32();
			if (cmd_count < 0 || cmd_count > 65536)
			{
				r.Fail();
				return path;
			}
			const uint8_t* cmds = r.ReadBytes(cmd_count);
			const int32_t coord_count = r.ReadI32();
			if (coord_count < 0 || coord_count > 131072)
			{
				r.Fail();
				return path;
			}
			std::vector<float> coords(static_cast<size_t>(coord_count));
			for (int32_t i = 0; i < coord_count; i++)
				coords[static_cast<size_t>(i)] = r.ReadF32();
			if ((!cmds && cmd_count > 0) || !r.Ok())
				return path;

			size_t ci = 0;
			for (int32_t i = 0; i < cmd_count; i++)
			{
				switch (cmds[i])
				{
					case PATH_MOVE:
						if (ci + 2 > coords.size())
						{
							r.Fail();
							return path;
						}
						path.moveTo(coords[ci], coords[ci + 1]);
						ci += 2;
						break;
					case PATH_LINE:
						if (ci + 2 > coords.size())
						{
							r.Fail();
							return path;
						}
						path.lineTo(coords[ci], coords[ci + 1]);
						ci += 2;
						break;
					case PATH_QUAD:
						if (ci + 4 > coords.size())
						{
							r.Fail();
							return path;
						}
						path.quadTo(coords[ci], coords[ci + 1], coords[ci + 2], coords[ci + 3]);
						ci += 4;
						break;
					case PATH_CUBIC:
						if (ci + 6 > coords.size())
						{
							r.Fail();
							return path;
						}
						path.cubicTo(coords[ci], coords[ci + 1], coords[ci + 2], coords[ci + 3], coords[ci + 4], coords[ci + 5]);
						ci += 6;
						break;
					case PATH_CIRCLE:
						if (ci + 3 > coords.size())
						{
							r.Fail();
							return path;
						}
						path.addEllipse(QPointF(coords[ci], coords[ci + 1]), coords[ci + 2], coords[ci + 2]);
						ci += 3;
						break;
					case PATH_CLOSE:
						path.closeSubpath();
						break;
					default:
						r.Fail();
						return path;
				}
			}
			return path;
		}

		void ApplyPaint(QPainter& painter, const DecodedPaint& p)
		{
			painter.setRenderHint(QPainter::Antialiasing, p.antialias);
			if (p.style == 0) // FILL
			{
				painter.setPen(Qt::NoPen);
				painter.setBrush(p.brush);
			}
			else
			{
				QPen pen(p.brush, p.stroke_width > 0.0f ? p.stroke_width : 1.0f);
				pen.setCapStyle(p.cap == 1 ? Qt::RoundCap : (p.cap == 2 ? Qt::SquareCap : Qt::FlatCap));
				pen.setJoinStyle(p.join == 1 ? Qt::RoundJoin : (p.join == 2 ? Qt::BevelJoin : Qt::MiterJoin));
				painter.setPen(pen);
				painter.setBrush(p.style == 2 ? p.brush : Qt::NoBrush);
			}
		}

		QImage TintSubImage(const QImage& src, const QRect& src_rect, uint32_t tint_argb)
		{
			QImage sub = src.copy(src_rect);
			QPainter tp(&sub);
			tp.setCompositionMode(QPainter::CompositionMode_SourceIn);
			tp.fillRect(sub.rect(), ColorFromArgb(tint_argb));
			tp.end();
			return sub;
		}
	} // namespace

	void PanelCanvasRenderer::ClearBitmaps()
	{
		m_bitmaps.clear();
	}

	float PanelCanvasRenderer::MeasureText(const char* utf8, int len, float size, const char* family, int style)
	{
		if (!utf8 || len <= 0)
			return 0.0f;
		const QString text = QString::fromUtf8(utf8, len);
		const QString fam = family ? QString::fromUtf8(family) : QStringLiteral("sans-serif");
		const QFontMetricsF fm(MakeFont(fam, size, style));
		return static_cast<float>(fm.horizontalAdvance(text));
	}

	bool PanelCanvasRenderer::Render(QImage& target, const uint8_t* stream, int stream_len, int bar_height, const BarInfo& bar)
	{
		if (target.isNull() || !stream || stream_len < 8)
			return false;

		StreamReader r(stream, stream_len);
		const uint32_t magic = r.ReadU32();
		const uint32_t version = r.ReadU32();
		if (!r.Ok() || magic != DRAW_STREAM_MAGIC || version != DRAW_STREAM_VERSION)
			return false;

		QPainter painter(&target);
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.setRenderHint(QPainter::TextAntialiasing, true);
		painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
		painter.fillRect(target.rect(), ColorFromArgb(bar.ground_argb));

		while (!r.AtEnd() && r.Ok())
		{
			const uint8_t op = r.ReadU8();
			switch (op)
			{
				case OP_CLEAR_BITMAPS:
					m_bitmaps.clear();
					break;
				case OP_UPLOAD_BITMAP:
				{
					const int32_t id = r.ReadI32();
					const int32_t w = r.ReadI32();
					const int32_t h = r.ReadI32();
					if (!r.Ok() || w <= 0 || h <= 0 || w > 4096 || h > 4096)
						return false;
					const int64_t byte_count = static_cast<int64_t>(w) * static_cast<int64_t>(h) * 4;
					if (byte_count > 64 * 1024 * 1024)
						return false;
					const uint8_t* raw = r.ReadBytes(static_cast<int>(byte_count));
					if (!raw)
						return false;
					QImage img(w, h, QImage::Format_ARGB32);
					if (img.isNull())
						return false;
					for (int y = 0; y < h; y++)
						std::memcpy(img.scanLine(y), raw + static_cast<size_t>(y) * static_cast<size_t>(w) * 4, static_cast<size_t>(w) * 4);
					QImage premul = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
					if (premul.isNull())
						return false;
					m_bitmaps.insert(id, std::move(premul));
					break;
				}
				case OP_SAVE:
					painter.save();
					break;
				case OP_RESTORE:
					painter.restore();
					break;
				case OP_TRANSLATE:
				{
					const float dx = r.ReadF32();
					const float dy = r.ReadF32();
					painter.translate(dx, dy);
					break;
				}
				case OP_SCALE:
				{
					const float sx = r.ReadF32();
					const float sy = r.ReadF32();
					painter.scale(sx, sy);
					break;
				}
				case OP_SCALE_PIVOT:
				{
					const float sx = r.ReadF32();
					const float sy = r.ReadF32();
					const float px = r.ReadF32();
					const float py = r.ReadF32();
					painter.translate(px, py);
					painter.scale(sx, sy);
					painter.translate(-px, -py);
					break;
				}
				case OP_ROTATE:
				{
					const float deg = r.ReadF32();
					painter.rotate(deg);
					break;
				}
				case OP_ROTATE_PIVOT:
				{
					const float deg = r.ReadF32();
					const float px = r.ReadF32();
					const float py = r.ReadF32();
					painter.translate(px, py);
					painter.rotate(deg);
					painter.translate(-px, -py);
					break;
				}
				case OP_CLIP_RECT:
				{
					const float l = r.ReadF32();
					const float t = r.ReadF32();
					const float right = r.ReadF32();
					const float b = r.ReadF32();
					painter.setClipRect(QRectF(l, t, right - l, b - t), Qt::IntersectClip);
					break;
				}
				case OP_CLIP_PATH:
				{
					const QPainterPath path = ReadPath(r);
					painter.setClipPath(path, Qt::IntersectClip);
					break;
				}
				case OP_DRAW_COLOR:
				{
					const uint32_t col = r.ReadU32();
					painter.save();
					painter.resetTransform();
					painter.fillRect(target.rect(), ColorFromArgb(col));
					painter.restore();
					break;
				}
				case OP_DRAW_PAINT:
				{
					const DecodedPaint p = ReadPaint(r, m_bitmaps);
					painter.fillRect(QRectF(-4096, -4096, 8192, 8192), p.brush);
					break;
				}
				case OP_DRAW_RECT:
				{
					const float l = r.ReadF32();
					const float t = r.ReadF32();
					const float right = r.ReadF32();
					const float b = r.ReadF32();
					const DecodedPaint p = ReadPaint(r, m_bitmaps);
					if (!r.Ok())
						return false;
					const QRectF rect(l, t, right - l, b - t);
					if (p.clamp_bitmap && p.style == 0)
					{
						QPainterPath clip;
						clip.addRect(rect);
						FillClampedBitmap(painter, clip, *p.clamp_bitmap, p.bitmap_transform, p.antialias);
					}
					else
					{
						ApplyPaint(painter, p);
						painter.drawRect(rect);
					}
					break;
				}
				case OP_DRAW_ROUND_RECT:
				{
					const float l = r.ReadF32();
					const float t = r.ReadF32();
					const float right = r.ReadF32();
					const float b = r.ReadF32();
					const float rx = r.ReadF32();
					const float ry = r.ReadF32();
					const DecodedPaint p = ReadPaint(r, m_bitmaps);
					if (!r.Ok())
						return false;
					const QRectF rect(l, t, right - l, b - t);
					if (p.clamp_bitmap && p.style == 0)
					{
						QPainterPath clip;
						clip.addRoundedRect(rect, rx, ry);
						FillClampedBitmap(painter, clip, *p.clamp_bitmap, p.bitmap_transform, p.antialias);
					}
					else
					{
						ApplyPaint(painter, p);
						painter.drawRoundedRect(rect, rx, ry);
					}
					break;
				}
				case OP_DRAW_CIRCLE:
				{
					const float cx = r.ReadF32();
					const float cy = r.ReadF32();
					const float radius = r.ReadF32();
					const DecodedPaint p = ReadPaint(r, m_bitmaps);
					if (!r.Ok())
						return false;
					if (p.clamp_bitmap && p.style == 0)
					{
						QPainterPath clip;
						clip.addEllipse(QPointF(cx, cy), radius, radius);
						FillClampedBitmap(painter, clip, *p.clamp_bitmap, p.bitmap_transform, p.antialias);
					}
					else
					{
						ApplyPaint(painter, p);
						painter.drawEllipse(QPointF(cx, cy), radius, radius);
					}
					break;
				}
				case OP_DRAW_LINE:
				{
					const float x0 = r.ReadF32();
					const float y0 = r.ReadF32();
					const float x1 = r.ReadF32();
					const float y1 = r.ReadF32();
					const DecodedPaint p = ReadPaint(r, m_bitmaps);
					if (!r.Ok())
						return false;
					QPen pen(p.brush, p.stroke_width > 0.0f ? p.stroke_width : 1.0f);
					pen.setCapStyle(p.cap == 1 ? Qt::RoundCap : (p.cap == 2 ? Qt::SquareCap : Qt::FlatCap));
					painter.setPen(pen);
					painter.setBrush(Qt::NoBrush);
					painter.drawLine(QPointF(x0, y0), QPointF(x1, y1));
					break;
				}
				case OP_DRAW_PATH:
				{
					const QPainterPath path = ReadPath(r);
					const DecodedPaint p = ReadPaint(r, m_bitmaps);
					if (!r.Ok())
						return false;
					if (p.clamp_bitmap && p.style == 0)
					{
						FillClampedBitmap(painter, path, *p.clamp_bitmap, p.bitmap_transform, p.antialias);
					}
					else
					{
						ApplyPaint(painter, p);
						painter.drawPath(path);
					}
					break;
				}
				case OP_DRAW_TEXT:
				{
					const float x = r.ReadF32();
					const float y = r.ReadF32();
					const float text_size = r.ReadF32();
					const uint8_t align = r.ReadU8();
					const uint8_t style = r.ReadU8();
					const QString family = r.ReadString();
					const uint32_t col = r.ReadU32();
					const QString text = r.ReadString();
					const QFont font = MakeFont(family, text_size, style);
					painter.setFont(font);
					painter.setPen(ColorFromArgb(col));
					painter.setBrush(Qt::NoBrush);
					float draw_x = x;
					if (align == 1 || align == 2) // CENTER or RIGHT
					{
						const QFontMetricsF fm(font);
						const float w = static_cast<float>(fm.horizontalAdvance(text));
						draw_x -= (align == 2) ? w : (w * 0.5f);
					}
					painter.drawText(QPointF(draw_x, y), text);
					break;
				}
				case OP_DRAW_BITMAP:
				{
					const int32_t id = r.ReadI32();
					const bool has_src = r.ReadU8() != 0;
					const int32_t sx0 = r.ReadI32();
					const int32_t sy0 = r.ReadI32();
					const int32_t sx1 = r.ReadI32();
					const int32_t sy1 = r.ReadI32();
					const float dx0 = r.ReadF32();
					const float dy0 = r.ReadF32();
					const float dx1 = r.ReadF32();
					const float dy1 = r.ReadF32();
					const bool filter = r.ReadU8() != 0;
					const uint32_t tint = r.ReadU32();

					auto it = m_bitmaps.constFind(id);
					if (it != m_bitmaps.constEnd())
					{
						const QImage& img = *it;
						const QRect src_rect = has_src ? QRect(sx0, sy0, sx1 - sx0, sy1 - sy0) : img.rect();
						const QRectF dst_rect(dx0, dy0, dx1 - dx0, dy1 - dy0);
						painter.setRenderHint(QPainter::SmoothPixmapTransform, filter);
						if (tint != 0)
						{
							const QImage tinted = TintSubImage(img, src_rect, tint);
							painter.drawImage(dst_rect, tinted, tinted.rect());
						}
						else
						{
							painter.drawImage(dst_rect, img, src_rect);
						}
					}
					break;
				}
				default:
					return false;
			}
		}

		// Draw top status bar over the background continuation rendered above the gauges.
		m_toggle_rect = QRectF();
		if (bar_height > 0)
		{
			painter.resetTransform();
			painter.setClipping(false);
			painter.setRenderHint(QPainter::Antialiasing, true);

			const int w = target.width();
			const int pad = std::max(14, bar_height / 3);
			const QFont bar_font = MakeFont(QStringLiteral("sans-serif"), static_cast<float>(bar_height) * 0.42f, 1);
			const QFontMetricsF fm(bar_font);
			const qreal baseline = (bar_height + fm.ascent() - fm.descent()) * 0.5;
			const QColor text_color = ColorFromArgb(bar.text_argb);
			const QColor accent_color = ColorFromArgb(bar.accent_argb);
			const QColor ground_color = ColorFromArgb(bar.ground_argb);

			painter.setFont(bar_font);
			painter.setPen(text_color);

			qreal left_x = pad;
			if (!bar.clock_text.isEmpty())
			{
				painter.drawText(QPointF(left_x, baseline), bar.clock_text);
				left_x += fm.horizontalAdvance(bar.clock_text) + pad;
			}

			qreal right_x = w - pad;
			if (!bar.toggle_text.isEmpty())
			{
				const qreal btn_w = fm.horizontalAdvance(bar.toggle_text) + pad * 1.4;
				const qreal btn_h = bar_height * 0.68;
				const qreal btn_y = (bar_height - btn_h) * 0.5;
				const QRectF btn(right_x - btn_w, btn_y, btn_w, btn_h);
				m_toggle_rect = QRectF(btn.left() - pad * 0.5, 0.0, btn.width() + pad, static_cast<qreal>(bar_height));
				painter.setPen(QPen(accent_color, 1.5));
				painter.setBrush(ground_color);
				painter.drawRoundedRect(btn, btn_h * 0.35, btn_h * 0.35);
				painter.setPen(accent_color);
				painter.drawText(btn, Qt::AlignCenter, bar.toggle_text);
				right_x = btn.left() - pad;
			}

			if (bar.battery_percent >= 0)
			{
				const QString pct_text = QStringLiteral("%1%").arg(bar.battery_percent);
				const qreal pw = fm.horizontalAdvance(pct_text);
				painter.setPen(text_color);
				painter.drawText(QPointF(right_x - pw, baseline), pct_text);
				right_x -= pw + 8.0;

				// Vector battery glyph so Linux fonts without U+25B0/U+25B1 never show missing-glyph boxes.
				const qreal bh = std::max(12.0, bar_height * 0.34);
				const qreal bw = bh * 1.9;
				const qreal by = (bar_height - bh) * 0.5;
				const qreal bx = right_x - bw - 3.0;
				painter.setPen(QPen(text_color, 1.5));
				painter.setBrush(Qt::NoBrush);
				painter.drawRoundedRect(QRectF(bx, by, bw, bh), 2.5, 2.5);
				painter.setPen(Qt::NoPen);
				painter.setBrush(text_color);
				painter.drawRect(QRectF(bx + bw + 0.5, by + bh * 0.28, 2.5, bh * 0.44));

				const qreal fill_frac = std::clamp(bar.battery_percent / 100.0, 0.0, 1.0);
				const qreal inner_w = (bw - 4.0) * fill_frac;
				if (inner_w > 0.5)
				{
					const QColor fill_col = bar.battery_charging
						? accent_color
						: (bar.battery_percent <= 15 ? QColor(0xe5, 0x48, 0x4d) : text_color);
					painter.setBrush(fill_col);
					painter.drawRoundedRect(QRectF(bx + 2.0, by + 2.0, inner_w, bh - 4.0), 1.5, 1.5);
				}
				right_x = bx - pad;
			}

			if (!bar.status_text.isEmpty() && right_x > left_x + 40.0)
			{
				QColor dim_text = text_color;
				dim_text.setAlphaF(0.75);
				painter.setPen(dim_text);
				const QString elided = fm.elidedText(bar.status_text, Qt::ElideRight, right_x - left_x);
				painter.drawText(QRectF(left_x, 0.0, right_x - left_x, static_cast<qreal>(bar_height)), Qt::AlignCenter, elided);
			}
		}

		painter.end();
		return r.Ok();
	}
} // namespace SecondScreen
