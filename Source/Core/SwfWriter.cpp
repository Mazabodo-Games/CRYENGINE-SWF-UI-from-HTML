#include "SwfWriter.h"
#include "Font.h"

#include <QtEndian>
#include <algorithm>
#include <cmath>

namespace HtmlToSwf
{

namespace
{
const double kPi = 3.14159265358979323846;

class BitWriter
{
public:
	void UB(int bits, quint32 value)
	{
		for (int i = bits - 1; i >= 0; --i)
		{
			m_acc = (m_acc << 1) | ((value >> i) & 1);
			if (++m_n == 8)
			{
				m_out.append(char(m_acc));
				m_acc = 0;
				m_n = 0;
			}
		}
	}
	void SB(int bits, qint32 value) { UB(bits, quint32(value) & (bits >= 32 ? 0xFFFFFFFFu : ((1u << bits) - 1))); }
	QByteArray Bytes()
	{
		if (m_n)
		{
			m_out.append(char(m_acc << (8 - m_n)));
			m_acc = 0;
			m_n = 0;
		}
		return m_out;
	}

private:
	QByteArray m_out;
	quint32 m_acc = 0;
	int m_n = 0;
};

int SBits(std::initializer_list<qint64> values)
{
	int n = 1;
	for (qint64 v : values)
	{
		int need = 1;
		qint64 m = v >= 0 ? v : -v - 1;
		while (m) { ++need; m >>= 1; }
		n = std::max(n, need);
	}
	return n;
}

int UBits(quint32 v)
{
	int n = 1;
	while (v >> n) ++n;
	return n;
}

int Tw(double px) { return int(std::lround(px * 20.0)); }
qint32 Fixed16(double v) { return qint32(std::lround(v * 65536.0)); }

void U8(QByteArray& b, int v) { b.append(char(v & 0xFF)); }
void U16(QByteArray& b, int v) { b.append(char(v & 0xFF)); b.append(char((v >> 8) & 0xFF)); }
void U32(QByteArray& b, quint32 v) { for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 0xFF)); }
void CStr(QByteArray& b, const QString& s) { b.append(s.toUtf8()); b.append('\0'); }
void Rgba(QByteArray& b, const Color& c)
{
	U8(b, c.r); U8(b, c.g); U8(b, c.b);
	U8(b, int(std::lround(std::max(0.0, std::min(1.0, c.a)) * 255)));
}

QByteArray Rect(double x0, double x1, double y0, double y1)
{
	const qint64 v[4] = { Tw(x0), Tw(x1), Tw(y0), Tw(y1) };
	const int n = SBits({ v[0], v[1], v[2], v[3] });
	BitWriter bw;
	bw.UB(5, n);
	for (qint64 x : v)
		bw.SB(n, qint32(x));
	return bw.Bytes();
}

// a,b,c,d as in x' = a*x + c*y + tx, y' = b*x + d*y + ty; translation in twips.
QByteArray Matrix(double a, double b, double c, double d, int tx, int ty)
{
	BitWriter bw;
	if (a != 1.0 || d != 1.0)
	{
		const qint32 fa = Fixed16(a), fd = Fixed16(d);
		const int n = SBits({ fa, fd });
		bw.UB(1, 1); bw.UB(5, n); bw.SB(n, fa); bw.SB(n, fd);
	}
	else
		bw.UB(1, 0);
	if (b != 0.0 || c != 0.0)
	{
		const qint32 fb = Fixed16(b), fc = Fixed16(c);
		const int n = SBits({ fb, fc });
		bw.UB(1, 1); bw.UB(5, n); bw.SB(n, fb); bw.SB(n, fc);
	}
	else
		bw.UB(1, 0);
	const int n = (tx || ty) ? SBits({ tx, ty }) : 0;
	bw.UB(5, n);
	if (n)
	{
		bw.SB(n, tx);
		bw.SB(n, ty);
	}
	return bw.Bytes();
}

// Fill sides depend on the contour direction; pick the side from the largest contour so that paths drawn either way fill.
bool LargestContourClockwise(const VectorPath& path)
{
	double best = 0, bestArea = 0, area = 0, px = 0, py = 0, sx = 0, sy = 0;
	auto flush = [&]() {
		area += px * sy - sx * py;
		if (std::fabs(area) > best) { best = std::fabs(area); bestArea = area; }
		area = 0;
	};
	bool open = false;
	for (const PathSegment& s : path.segments)
	{
		if (s.type == PathSegment::Move)
		{
			if (open) flush();
			open = true;
			sx = px = s.x; sy = py = s.y;
			continue;
		}
		if (s.type == PathSegment::Quad)
		{
			area += px * s.cy - s.cx * py;
			area += s.cx * s.y - s.x * s.cy;
		}
		else
			area += px * s.y - s.x * py;
		px = s.x; py = s.y;
	}
	if (open) flush();
	return bestArea >= 0; // positive shoelace sum with y down = clockwise on screen
}

void WriteEdges(BitWriter& bw, const VectorPath& path, int fillBits, int fill0, int fill1, double scale)
{
	int cx = 0, cy = 0;
	bool first = true;
	for (const PathSegment& s : path.segments)
	{
		if (s.type == PathSegment::Move)
		{
			const int x = int(std::lround(s.x * scale)), y = int(std::lround(s.y * scale));
			bw.UB(1, 0); bw.UB(1, 0); bw.UB(1, 0);
			bw.UB(1, first ? 1 : 0); bw.UB(1, first ? 1 : 0); bw.UB(1, 1);
			const int n = SBits({ x, y });
			bw.UB(5, n); bw.SB(n, x); bw.SB(n, y);
			if (first)
			{
				bw.UB(fillBits, fill0);
				bw.UB(fillBits, fill1);
			}
			first = false;
			cx = x; cy = y;
		}
		else if (s.type == PathSegment::Line)
		{
			const int x = int(std::lround(s.x * scale)), y = int(std::lround(s.y * scale));
			const int dx = x - cx, dy = y - cy;
			if (!dx && !dy) continue;
			const int n = std::max(2, SBits({ dx, dy }));
			bw.UB(1, 1); bw.UB(1, 1); bw.UB(4, n - 2); bw.UB(1, 1);
			bw.SB(n, dx); bw.SB(n, dy);
			cx = x; cy = y;
		}
		else
		{
			const int qx = int(std::lround(s.cx * scale)), qy = int(std::lround(s.cy * scale));
			const int x = int(std::lround(s.x * scale)), y = int(std::lround(s.y * scale));
			const int a = qx - cx, b = qy - cy, c = x - qx, d = y - qy;
			if (!a && !b && !c && !d) continue;
			if ((!a && !b) || (!c && !d))
			{
				const int dx = x - cx, dy = y - cy;
				if (!dx && !dy) continue;
				const int n = std::max(2, SBits({ dx, dy }));
				bw.UB(1, 1); bw.UB(1, 1); bw.UB(4, n - 2); bw.UB(1, 1);
				bw.SB(n, dx); bw.SB(n, dy);
			}
			else
			{
				const int n = std::max(2, SBits({ a, b, c, d }));
				bw.UB(1, 1); bw.UB(1, 0); bw.UB(4, n - 2);
				bw.SB(n, a); bw.SB(n, b); bw.SB(n, c); bw.SB(n, d);
			}
			cx = x; cy = y;
		}
	}
	bw.UB(6, 0);
}

QByteArray FilterBytes(const Filter& f)
{
	QByteArray b;
	if (f.kind == Filter::DropShadow)
	{
		U8(b, 0);
		Rgba(b, f.color);
		U32(b, quint32(Fixed16(f.blurX))); U32(b, quint32(Fixed16(f.blurY)));
		U32(b, quint32(Fixed16(f.angleDeg * kPi / 180.0))); U32(b, quint32(Fixed16(f.distance)));
		U16(b, int(std::lround(f.strength * 256)));
		U8(b, (f.inner ? 0x80 : 0) | 0x20 | 1);
	}
	else if (f.kind == Filter::Blur)
	{
		U8(b, 1);
		U32(b, quint32(Fixed16(f.blurX))); U32(b, quint32(Fixed16(f.blurY)));
		U8(b, 1 << 3);
	}
	else
	{
		U8(b, 2);
		Rgba(b, f.color);
		U32(b, quint32(Fixed16(f.blurX))); U32(b, quint32(Fixed16(f.blurY)));
		U16(b, int(std::lround(f.strength * 256)));
		U8(b, (f.inner ? 0x80 : 0) | 0x20 | 1);
	}
	return b;
}
} // namespace

QByteArray SwfWriter::Tag(int code, const QByteArray& body)
{
	QByteArray t;
	const bool forceLong = code == 6 || code == 20 || code == 21 || code == 35 || code == 36;
	if (body.size() < 63 && !forceLong)
		U16(t, (code << 6) | body.size());
	else
	{
		U16(t, (code << 6) | 0x3F);
		U32(t, quint32(body.size()));
	}
	t.append(body);
	return t;
}

QByteArray SwfWriter::FontTag(const Font& font, int id)
{
	const QList<uint> chars = font.EmbeddedChars();
	QHash<uint, int>& index = m_glyphIndex[&font];
	QList<QByteArray> shapes;
	QList<VectorPath> paths;
	for (int i = 0; i < chars.size(); ++i)
	{
		index.insert(chars[i], i);
		// DefineFont3 stores glyphs in a 1024 EM at 20x resolution (20480 units per EM).
		VectorPath p = font.GlyphPath(chars[i], 20480.0);
		BitWriter bw;
		bw.UB(4, 1); bw.UB(4, 0);
		if (p.IsEmpty())
			bw.UB(6, 0);
		else
		{
			const bool cw = LargestContourClockwise(p);
			WriteEdges(bw, p, 1, cw ? 0 : 1, cw ? 1 : 0, 1.0);
		}
		shapes.append(bw.Bytes());
		paths.append(p);
	}
	QByteArray body;
	U16(body, id);
	U8(body, 0x80 | 0x08 | 0x04 | (font.italic ? 0x02 : 0) | (font.bold ? 0x01 : 0));
	U8(body, 1);
	const QByteArray name = font.familyName.toLatin1();
	U8(body, name.size());
	body.append(name);
	U16(body, chars.size());
	quint32 offset = quint32(4 * chars.size() + 4);
	for (const QByteArray& s : shapes)
	{
		U32(body, offset);
		offset += quint32(s.size());
	}
	U32(body, offset);
	for (const QByteArray& s : shapes)
		body.append(s);
	for (uint c : chars)
		U16(body, int(c));
	const double unit = 20480.0 / font.unitsPerEm;
	U16(body, int(std::lround(font.ascent * unit)));
	U16(body, int(std::lround(font.descent * unit)));
	U16(body, int(std::lround(font.lineGap * unit)));
	for (uint c : chars)
		U16(body, std::min(32767, int(std::lround(font.GlyphAdvanceUnits(c) * unit))));
	for (const VectorPath& p : paths)
	{
		double x0, y0, x1, y1;
		p.Bounds(x0, y0, x1, y1);
		body.append(Rect(x0 / 20, x1 / 20, y0 / 20, y1 / 20));
	}
	U16(body, 0);
	return Tag(75, body);
}

QByteArray SwfWriter::BitmapTag(int id, const QImage& source)
{
	const QImage img = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	QByteArray pixels;
	pixels.reserve(img.width() * img.height() * 4);
	for (int y = 0; y < img.height(); ++y)
	{
		const QRgb* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
		for (int x = 0; x < img.width(); ++x)
		{
			const QRgb p = line[x];
			pixels.append(char(qAlpha(p))); pixels.append(char(qRed(p)));
			pixels.append(char(qGreen(p))); pixels.append(char(qBlue(p)));
		}
	}
	QByteArray body;
	U16(body, id);
	U8(body, 5);
	U16(body, img.width());
	U16(body, img.height());
	body.append(qCompress(pixels, 9).mid(4)); // qCompress prefixes a 4-byte length to the zlib stream
	return Tag(36, body);
}

QByteArray SwfWriter::ShapeTag(int id, const VectorPath& path, const Paint& fill, const Scene& scene)
{
	QByteArray style;
	U8(style, 1);
	switch (fill.kind)
	{
	case Paint::Solid:
		U8(style, 0x00);
		Rgba(style, fill.color);
		break;
	case Paint::Linear:
	case Paint::Radial:
	{
		const bool radial = fill.kind == Paint::Radial;
		U8(style, radial ? 0x12 : 0x10);
		if (radial)
		{
			const double sx = fill.x1 * 20 / 16384.0, sy = fill.y1 * 20 / 16384.0;
			style.append(Matrix(sx, 0, 0, sy, Tw(fill.x0), Tw(fill.y0)));
		}
		else
		{
			const double dx = (fill.x1 - fill.x0) * 20, dy = (fill.y1 - fill.y0) * 20;
			const double len = std::max(1.0, std::hypot(dx, dy)), s = len / 32768.0;
			const double ca = dx / len, sa = dy / len;
			style.append(Matrix(ca * s, sa * s, -sa * s, ca * s, Tw((fill.x0 + fill.x1) / 2), Tw((fill.y0 + fill.y1) / 2)));
		}
		std::vector<GradientStop> stops = fill.stops;
		if (stops.size() > 15)
			stops.resize(15);
		U8(style, int(stops.size()));
		for (const GradientStop& s : stops)
		{
			U8(style, int(std::lround(std::max(0.0, std::min(1.0, s.position)) * 255)));
			Rgba(style, s.color);
		}
		break;
	}
	case Paint::Bitmap:
	{
		U8(style, 0x41);
		U16(style, m_bitmapIds.value(fill.bitmapIndex));
		const QImage& img = scene.bitmaps[size_t(fill.bitmapIndex)];
		const double sx = fill.bw * 20 / std::max(1, img.width()), sy = fill.bh * 20 / std::max(1, img.height());
		style.append(Matrix(sx, 0, 0, sy, Tw(fill.bx), Tw(fill.by)));
		break;
	}
	default:
		U8(style, 0x00);
		Rgba(style, Color{ 0, 0, 0, 0 });
	}
	U8(style, 0); // no line styles

	double x0, y0, x1, y1;
	path.Bounds(x0, y0, x1, y1);
	QByteArray body;
	U16(body, id);
	body.append(Rect(x0, x1, y0, y1));
	body.append(style);
	BitWriter bw;
	bw.UB(4, 1); bw.UB(4, 0);
	const bool cw = LargestContourClockwise(path);
	WriteEdges(bw, path, 1, cw ? 0 : 1, cw ? 1 : 0, 20.0);
	body.append(bw.Bytes());
	return Tag(32, body);
}

QByteArray SwfWriter::TextTag(int id, const Node& node)
{
	double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
	int maxGlyph = 1;
	qint64 maxAdv = 1;
	for (const GlyphRun& r : node.runs)
	{
		double w = 0;
		for (size_t i = 0; i < r.glyphs.size(); ++i)
		{
			w += r.advances[i];
			maxGlyph = std::max(maxGlyph, m_glyphIndex[r.font].value(uint(r.glyphs[i]), 0));
			maxAdv = std::max<qint64>(maxAdv, std::llabs(Tw(r.advances[i])));
		}
		x0 = std::min(x0, r.x); x1 = std::max(x1, r.x + w);
		y0 = std::min(y0, r.baseline - r.font->AscentPx(r.size));
		y1 = std::max(y1, r.baseline + r.font->DescentPx(r.size));
	}
	if (node.runs.empty())
		x0 = x1 = y0 = y1 = 0;
	const int gbits = UBits(quint32(maxGlyph));
	const int abits = SBits({ maxAdv, -maxAdv });
	QByteArray body;
	U16(body, id);
	body.append(Rect(x0, x1, y0, y1));
	body.append(Matrix(1, 0, 0, 1, 0, 0));
	U8(body, gbits);
	U8(body, abits);
	for (const GlyphRun& r : node.runs)
	{
		const int fontId = m_fontIds.value(r.font);
		const QHash<uint, int>& index = m_glyphIndex[r.font];
		// A text record holds at most 255 glyphs; long runs are split.
		double x = r.x;
		for (size_t start = 0; start < r.glyphs.size(); start += 255)
		{
			const size_t count = std::min<size_t>(255, r.glyphs.size() - start);
			U8(body, 0x80 | 0x08 | 0x04 | 0x02 | 0x01);
			U16(body, fontId);
			Rgba(body, r.color);
			U16(body, Tw(x));
			U16(body, Tw(r.baseline));
			U16(body, Tw(r.size));
			U8(body, int(count));
			BitWriter bw;
			for (size_t i = start; i < start + count; ++i)
			{
				bw.UB(gbits, quint32(index.value(uint(r.glyphs[i]), 0)));
				bw.SB(abits, Tw(r.advances[i]));
				x += r.advances[i];
			}
			body.append(bw.Bytes());
		}
	}
	U8(body, 0);
	return Tag(33, body);
}

QByteArray SwfWriter::EditTextTag(int id, const Node& node)
{
	QByteArray body;
	U16(body, id);
	body.append(Rect(0, node.boxW, 0, node.boxH));
	int flags1 = 0x80 | 0x08 | 0x04 | 0x01;
	if (node.multiline)
		flags1 |= 0x40 | 0x20;
	U8(body, flags1);
	U8(body, 0x20 | 0x10 | 0x01);
	U16(body, m_fontIds.value(node.font));
	U16(body, Tw(node.fontSize));
	Rgba(body, node.textColor);
	U8(body, node.align);
	U16(body, 0); U16(body, 0); U16(body, 0); U16(body, 0);
	CStr(body, "");
	CStr(body, node.text);
	return Tag(37, body);
}

QByteArray SwfWriter::DefineNode(const Node& node, const Scene& scene, int& outId)
{
	QByteArray defs;
	outId = m_nextId++;
	switch (node.type)
	{
	case Node::Shape:
		if (node.fill.kind == Paint::Bitmap && !m_bitmapIds.contains(node.fill.bitmapIndex))
		{
			const int bid = outId;
			outId = m_nextId++;
			m_bitmapIds.insert(node.fill.bitmapIndex, bid);
			defs.append(BitmapTag(bid, scene.bitmaps[size_t(node.fill.bitmapIndex)]));
		}
		defs.append(ShapeTag(outId, node.path, node.fill, scene));
		break;
	case Node::Text:
		defs.append(TextTag(outId, node));
		break;
	case Node::EditText:
		defs.append(EditTextTag(outId, node));
		break;
	default:
		break;
	}
	return defs;
}

QByteArray SwfWriter::Place(const Node& node, int depth, int id)
{
	const bool needsPO3 = !node.filters.empty() || !node.blendMode.isEmpty();
	int flags = 0x02 | 0x04;
	if (node.alpha < 0.999)
		flags |= 0x08;
	if (!node.name.isEmpty())
		flags |= 0x20;
	QByteArray body;
	U8(body, flags);
	if (needsPO3)
		U8(body, (node.filters.empty() ? 0 : 0x01) | (node.blendMode.isEmpty() ? 0 : 0x02));
	U16(body, depth);
	U16(body, id);
	const double r = node.rotationDeg * kPi / 180.0;
	body.append(Matrix(node.scaleX * std::cos(r), node.scaleX * std::sin(r), -node.scaleY * std::sin(r), node.scaleY * std::cos(r),
	                   Tw(node.x), Tw(node.y)));
	if (flags & 0x08)
	{
		BitWriter bw;
		bw.UB(1, 0); bw.UB(1, 1);
		const int a = int(std::lround(std::max(0.0, node.alpha) * 256));
		const int n = SBits({ 256, a });
		bw.UB(4, n);
		bw.SB(n, 256); bw.SB(n, 256); bw.SB(n, 256); bw.SB(n, a);
		body.append(bw.Bytes());
	}
	if (!node.name.isEmpty())
		CStr(body, node.name);
	if (!node.filters.empty())
	{
		U8(body, int(node.filters.size()));
		for (const Filter& f : node.filters)
			body.append(FilterBytes(f));
	}
	if (!node.blendMode.isEmpty())
	{
		const QString m = node.blendMode.toLower();
		U8(body, m == "multiply" ? 3 : m == "screen" ? 4 : m == "add" || m == "plus-lighter" ? 8 : m == "lighten" ? 5 : m == "darken" ? 6 : 1);
	}
	return Tag(needsPO3 ? 70 : 26, body);
}

QByteArray SwfWriter::EmitChildren(const Node& parent, const Scene& scene, const QString& parentPath, QStringList& hiddenClips)
{
	QByteArray control;
	int depth = 1;
	for (const auto& child : parent.children)
	{
		int id = 0;
		const QString path = child->name.isEmpty() ? QString() : (parentPath.isEmpty() ? child->name : parentPath + "." + child->name);
		if (child->type == Node::Group)
		{
			const QByteArray inner = EmitChildren(*child, scene, path, hiddenClips);
			id = m_nextId++;
			QByteArray body;
			U16(body, id);
			U16(body, 1);
			body.append(inner);
			body.append(Tag(1, QByteArray()));
			body.append(Tag(0, QByteArray()));
			m_defs.append(Tag(39, body));
		}
		else
			m_defs.append(DefineNode(*child, scene, id));
		if (!child->visible && !path.isEmpty())
			hiddenClips.append(path);
		control.append(Place(*child, depth++, id));
	}
	return control;
}

QByteArray SwfWriter::Write(const Scene& scene, const QList<Font*>& fonts, const QByteArray& actions, QStringList& hiddenClips)
{
	m_defs.clear();
	m_nextId = 1;
	m_fontIds.clear();
	m_glyphIndex.clear();
	m_bitmapIds.clear();
	for (const Font* f : fonts)
	{
		const int id = m_nextId++;
		m_fontIds.insert(f, id);
		m_defs.append(FontTag(*f, id));
	}
	const QByteArray display = EmitChildren(scene.root, scene, QString(), hiddenClips);

	QByteArray body = Rect(0, scene.width, 0, scene.height);
	U16(body, int(std::lround(scene.fps * 256)));
	U16(body, 1);
	QByteArray attrs;
	U32(attrs, 0);
	body.append(Tag(69, attrs)); // FileAttributes: ActionScript 2, local playback
	QByteArray bg;
	U8(bg, scene.background.r); U8(bg, scene.background.g); U8(bg, scene.background.b);
	body.append(Tag(9, bg));
	body.append(m_defs);
	body.append(display);
	QByteArray act = actions;
	if (act.isEmpty() || act.back() != '\0')
		act.append('\0');
	body.append(Tag(12, act));
	body.append(Tag(1, QByteArray()));
	body.append(Tag(0, QByteArray()));

	QByteArray out("CWS");
	out.append(char(8));
	U32(out, quint32(8 + body.size()));
	out.append(qCompress(body, 9).mid(4));
	return out;
}

} // namespace HtmlToSwf
