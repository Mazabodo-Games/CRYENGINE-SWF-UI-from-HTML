#include "Font.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <algorithm>

namespace HtmlToSwf
{

quint16 Font::U16(int o) const
{
	if (o < 0 || o + 2 > m_data.size())
		return 0;
	const uchar* p = reinterpret_cast<const uchar*>(m_data.constData()) + o;
	return quint16((p[0] << 8) | p[1]);
}

quint32 Font::U32(int o) const
{
	return (quint32(U16(o)) << 16) | U16(o + 2);
}

int Font::Table(const char* tag) const
{
	const int count = U16(m_base + 4);
	for (int i = 0; i < count; ++i)
	{
		const int rec = m_base + 12 + i * 16;
		if (rec + 16 > m_data.size())
			break;
		if (memcmp(m_data.constData() + rec, tag, 4) == 0)
			return int(U32(rec + 8));
	}
	return -1;
}

bool Font::Load(const QString& filePath, QString& error)
{
	QFile f(filePath);
	if (!f.open(QIODevice::ReadOnly))
	{
		error = QString("Cannot open font %1").arg(filePath);
		return false;
	}
	m_data = f.readAll();
	path = filePath;
	m_base = 0;
	if (m_data.startsWith("ttcf"))
		m_base = int(U32(12)); // first font of a collection
	if (Table("CFF ") >= 0 && Table("glyf") < 0)
	{
		error = QString("%1 has PostScript (CFF) outlines; use a TrueType (.ttf) font").arg(QFileInfo(filePath).fileName());
		return false;
	}
	const int head = Table("head"), hhea = Table("hhea"), cmap = Table("cmap");
	m_glyf = Table("glyf");
	m_loca = Table("loca");
	m_hmtx = Table("hmtx");
	if (head < 0 || hhea < 0 || cmap < 0 || m_glyf < 0 || m_loca < 0 || m_hmtx < 0)
	{
		error = QString("%1 is not a usable TrueType font").arg(filePath);
		return false;
	}
	unitsPerEm = U16(head + 18);
	m_locaFormat = S16(head + 50);
	ascent = S16(hhea + 4);
	descent = -S16(hhea + 6);
	lineGap = S16(hhea + 8);
	m_numHMetrics = U16(hhea + 34);

	// Character map: prefer the full Unicode table (3,10 format 12), then BMP (3,1 format 4).
	int best = -1, bestScore = -1;
	const int numTables = U16(cmap + 2);
	for (int i = 0; i < numTables; ++i)
	{
		const int rec = cmap + 4 + i * 8;
		const int platform = U16(rec), encoding = U16(rec + 2);
		const int sub = cmap + int(U32(rec + 4));
		const int format = U16(sub);
		int score = -1;
		if (format == 12 && (platform == 3 || platform == 0))
			score = 3;
		else if (format == 4 && platform == 3 && (encoding == 1 || encoding == 0))
			score = 2;
		else if (format == 4 && platform == 0)
			score = 1;
		if (score > bestScore)
		{
			bestScore = score;
			best = sub;
		}
	}
	if (best < 0)
	{
		error = QString("%1 has no Unicode character map").arg(filePath);
		return false;
	}
	if (U16(best) == 12)
	{
		const quint32 groups = U32(best + 12);
		for (quint32 g = 0; g < groups; ++g)
		{
			const int rec = best + 16 + int(g) * 12;
			const quint32 start = U32(rec), end = U32(rec + 4), glyph = U32(rec + 8);
			for (quint32 c = start; c <= end && c < 0x30000; ++c)
				m_cmap.insert(c, int(glyph + (c - start)));
		}
	}
	else
	{
		const int segX2 = U16(best + 6);
		const int ends = best + 14, starts = ends + segX2 + 2, deltas = starts + segX2, ranges = deltas + segX2;
		for (int s = 0; s < segX2 / 2; ++s)
		{
			const int end = U16(ends + s * 2), start = U16(starts + s * 2);
			const int delta = S16(deltas + s * 2), rangeOffset = U16(ranges + s * 2);
			for (int c = start; c <= end && c != 0xFFFF; ++c)
			{
				int glyph;
				if (rangeOffset == 0)
					glyph = (c + delta) & 0xFFFF;
				else
				{
					const int addr = ranges + s * 2 + rangeOffset + (c - start) * 2;
					glyph = U16(addr);
					if (glyph)
						glyph = (glyph + delta) & 0xFFFF;
				}
				if (glyph)
					m_cmap.insert(uint(c), glyph);
			}
		}
	}
	return true;
}

int Font::GlyphAdvanceUnits(uint code) const
{
	const int g = GlyphIndex(code);
	const int metric = std::min(g, std::max(0, m_numHMetrics - 1));
	return U16(m_hmtx + metric * 4);
}

double Font::Advance(uint code, double size) const
{
	return double(GlyphAdvanceUnits(code)) / unitsPerEm * size;
}

void Font::AppendGlyph(int glyph, double scale, double dx, double dy, VectorPath& out, int depth) const
{
	if (depth > 8)
		return;
	int start, end;
	if (m_locaFormat == 0)
	{
		start = U16(m_loca + glyph * 2) * 2;
		end = U16(m_loca + glyph * 2 + 2) * 2;
	}
	else
	{
		start = int(U32(m_loca + glyph * 4));
		end = int(U32(m_loca + glyph * 4 + 4));
	}
	if (end <= start)
		return; // empty glyph (space)
	const int g = m_glyf + start;
	const int contours = S16(g);
	if (contours < 0)
	{
		// Composite glyph: components placed by x/y offsets and an optional scale.
		int p = g + 10;
		for (;;)
		{
			const int flags = U16(p), component = U16(p + 2);
			p += 4;
			double ox, oy;
			if (flags & 0x0001)
			{
				ox = S16(p); oy = S16(p + 2); p += 4;
			}
			else
			{
				ox = qint8(m_data[p]); oy = qint8(m_data[p + 1]); p += 2;
			}
			double sc = 1.0;
			if (flags & 0x0008) { sc = S16(p) / 16384.0; p += 2; }
			else if (flags & 0x0040) { sc = S16(p) / 16384.0; p += 4; }
			else if (flags & 0x0080) { sc = S16(p) / 16384.0; p += 8; }
			if (!(flags & 0x0002))
				ox = oy = 0; // point matching is not supported
			AppendGlyph(component, scale * sc, dx + ox * scale, dy - oy * scale, out, depth + 1);
			if (!(flags & 0x0020))
				break;
		}
		return;
	}

	std::vector<int> endPts(contours);
	for (int i = 0; i < contours; ++i)
		endPts[i] = U16(g + 10 + i * 2);
	const int numPoints = contours ? endPts.back() + 1 : 0;
	int p = g + 10 + contours * 2;
	p += 2 + U16(p); // skip instructions
	std::vector<uchar> flags(numPoints);
	for (int i = 0; i < numPoints;)
	{
		const uchar f = uchar(m_data[p++]);
		flags[i++] = f;
		if (f & 0x08)
		{
			int repeat = uchar(m_data[p++]);
			while (repeat-- > 0 && i < numPoints)
				flags[i++] = f;
		}
	}
	std::vector<double> xs(numPoints), ys(numPoints);
	int v = 0;
	for (int i = 0; i < numPoints; ++i)
	{
		if (flags[i] & 0x02)
		{
			const int d = uchar(m_data[p++]);
			v += (flags[i] & 0x10) ? d : -d;
		}
		else if (!(flags[i] & 0x10))
		{
			v += S16(p);
			p += 2;
		}
		xs[i] = v;
	}
	v = 0;
	for (int i = 0; i < numPoints; ++i)
	{
		if (flags[i] & 0x04)
		{
			const int d = uchar(m_data[p++]);
			v += (flags[i] & 0x20) ? d : -d;
		}
		else if (!(flags[i] & 0x20))
		{
			v += S16(p);
			p += 2;
		}
		ys[i] = v;
	}

	auto X = [&](double x) { return dx + x * scale; };
	auto Y = [&](double y) { return dy - y * scale; };
	int first = 0;
	for (int c = 0; c < contours; ++c)
	{
		const int last = endPts[c];
		const int n = last - first + 1;
		if (n < 2)
		{
			first = last + 1;
			continue;
		}
		auto on = [&](int i) { return (flags[first + (i % n)] & 0x01) != 0; };
		auto px = [&](int i) { return xs[first + (i % n)]; };
		auto py = [&](int i) { return ys[first + (i % n)]; };
		// Start on an on-curve point, or on the midpoint of two off-curve points.
		int s = 0;
		while (s < n && !on(s))
			++s;
		double sx, sy;
		int begin;
		if (s == n)
		{
			sx = (px(0) + px(1)) / 2;
			sy = (py(0) + py(1)) / 2;
			begin = 1;
		}
		else
		{
			sx = px(s);
			sy = py(s);
			begin = s + 1;
		}
		out.MoveTo(X(sx), Y(sy));
		bool pendingCtrl = false;
		double cx = 0, cy = 0;
		for (int k = 0; k < n; ++k)
		{
			const int i = begin + k;
			const double x = px(i), y = py(i);
			if (on(i))
			{
				if (pendingCtrl)
					out.QuadTo(X(cx), Y(cy), X(x), Y(y));
				else
					out.LineTo(X(x), Y(y));
				pendingCtrl = false;
			}
			else
			{
				if (pendingCtrl)
				{
					const double mx = (cx + x) / 2, my = (cy + y) / 2;
					out.QuadTo(X(cx), Y(cy), X(mx), Y(my));
				}
				cx = x;
				cy = y;
				pendingCtrl = true;
			}
		}
		if (pendingCtrl)
			out.QuadTo(X(cx), Y(cy), X(sx), Y(sy));
		else
			out.LineTo(X(sx), Y(sy));
		first = last + 1;
	}
}

VectorPath Font::GlyphPath(uint code, double emSize) const
{
	VectorPath path;
	const int g = GlyphIndex(code);
	if (g > 0)
		AppendGlyph(g, emSize / unitsPerEm, 0, 0, path, 0);
	return path;
}

QList<uint> Font::EmbeddedChars() const
{
	QSet<uint> chars = usedChars;
	chars.insert(' ');
	if (embedAllPrintable)
	{
		for (uint c = 32; c < 127; ++c)
			chars.insert(c);
		for (uint c = 0xA0; c < 0x100; ++c)
			chars.insert(c);
		for (uint c : { 0x2013u, 0x2014u, 0x2018u, 0x2019u, 0x201Cu, 0x201Du, 0x2022u, 0x2026u, 0x20ACu })
			chars.insert(c);
	}
	QList<uint> list;
	for (uint c : chars)
		if (HasChar(c) || c == ' ')
			list.append(c);
	std::sort(list.begin(), list.end());
	return list;
}

// ------------------------------------------------------------------------------------------------- resolver

void FontResolver::AddFace(const QString& family, bool bold, bool italic, const QString& file)
{
	m_faces.append({ family.toLower(), bold, italic, file });
}

FontResolver::~FontResolver()
{
	qDeleteAll(m_loaded);
}

QString FontResolver::FindSystemFile(const QString& family, bool bold, bool italic)
{
	if (!m_registryRead)
	{
		m_registryRead = true;
		const QString fontsDir = QDir::fromNativeSeparators(qEnvironmentVariable("WINDIR", "C:/Windows")) + "/Fonts/";
		for (const char* root : { "HKEY_LOCAL_MACHINE", "HKEY_CURRENT_USER" })
		{
			QSettings reg(QString("%1\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts").arg(root), QSettings::NativeFormat);
			for (const QString& key : reg.childKeys())
			{
				QString file = reg.value(key).toString();
				if (QFileInfo(file).isRelative())
					file = fontsDir + file;
				QString name = key;
				name.remove(" (TrueType)").remove(" (OpenType)");
				m_registry.insert(name.toLower(), file);
			}
		}
	}
	const QString base = family.toLower();
	QStringList candidates;
	if (bold && italic)
		candidates << base + " bold italic";
	if (bold)
		candidates << base + " bold";
	if (italic)
		candidates << base + " italic";
	candidates << base << base + " regular";
	for (const QString& c : candidates)
	{
		const QString file = m_registry.value(c);
		if (!file.isEmpty() && QFileInfo::exists(file) && !file.endsWith(".fon", Qt::CaseInsensitive))
			return file;
	}
	// Collections register several families under one key ("Cambria & Cambria Math").
	for (auto it = m_registry.constBegin(); it != m_registry.constEnd(); ++it)
		if (it.key().split(" & ").contains(base) && QFileInfo::exists(it.value()))
			return it.value();
	return QString();
}

Font* FontResolver::Resolve(const QStringList& families, bool bold, bool italic, QString& warning)
{
	QStringList list = families;
	list << "serif";
	for (QString family : list)
	{
		family = family.trimmed();
		family.remove('"').remove('\'');
		const QString lower = family.toLower();
		QString file;
		bool gotBold = bold, gotItalic = italic;
		// @font-face first: exact style, then any style of the family.
		for (int pass = 0; pass < 2 && file.isEmpty(); ++pass)
			for (const Face& face : m_faces)
				if (face.family == lower && (pass == 1 || (face.bold == bold && face.italic == italic)))
				{
					file = face.file;
					gotBold = face.bold;
					gotItalic = face.italic;
					break;
				}
		if (file.isEmpty())
		{
			QString sys = family;
			if (lower == "serif")
				sys = "Georgia";
			else if (lower == "sans-serif" || lower == "system-ui")
				sys = "Segoe UI";
			else if (lower == "monospace")
				sys = "Consolas";
			file = FindSystemFile(sys, bold, italic);
			if (file.isEmpty() && (bold || italic))
			{
				file = FindSystemFile(sys, false, false);
				gotBold = gotItalic = false;
			}
		}
		if (file.isEmpty())
			continue;
		const QString key = QFileInfo(file).absoluteFilePath().toLower() + (gotBold ? "|b" : "") + (gotItalic ? "|i" : "");
		if (Font* f = m_byFile.value(key))
			return f;
		auto* font = new Font;
		QString error;
		if (!font->Load(file, error))
		{
			warning += error + "\n";
			delete font;
			continue;
		}
		font->bold = gotBold;
		font->italic = gotItalic;
		font->familyName = QString("HtmlFont%1").arg(m_loaded.size() + 1);
		if ((bold && !gotBold) || (italic && !gotItalic))
			warning += QString("Font '%1' has no %2 face; the regular face is used\n").arg(family, bold ? "bold" : "italic");
		m_byFile.insert(key, font);
		m_loaded.append(font);
		return font;
	}
	return nullptr;
}

} // namespace HtmlToSwf
