// TrueType outline reader (glyf/loca/cmap/hmtx/hhea/head, composite glyphs, .ttc collections).
// Only quadratic TrueType outlines are supported: they map one to one onto SWF curve records.
#pragma once

#include "Scene.h"
#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>

namespace HtmlToSwf
{

class Font
{
public:
	bool Load(const QString& path, QString& error);

	QString path;
	QString familyName;  // embedded name in the SWF
	bool italic = false, bold = false;
	int unitsPerEm = 2048;
	int ascent = 0, descent = 0, lineGap = 0; // font units, descent positive

	// Characters requested by the scene. Every glyph in this set ends up in DefineFont3.
	QSet<uint> usedChars;
	bool embedAllPrintable = false; // dynamic text: embed Latin printable range

	bool HasChar(uint code) const { return m_cmap.contains(code); }
	double Advance(uint code, double size) const;  // pixels
	double AscentPx(double size) const { return double(ascent) / unitsPerEm * size; }
	double DescentPx(double size) const { return double(descent) / unitsPerEm * size; }
	double LineHeightPx(double size) const { return double(ascent + descent + lineGap) / unitsPerEm * size; }

	// Glyph outline in font units scaled to a 1024 EM (y down), as DefineFont3 expects (x20 for twips later).
	VectorPath GlyphPath(uint code, double emSize) const;
	int GlyphAdvanceUnits(uint code) const;

	// Ordered character list used by the writer; glyph index = position in this list.
	QList<uint> EmbeddedChars() const;

private:
	quint16 U16(int o) const;
	qint16 S16(int o) const { return qint16(U16(o)); }
	quint32 U32(int o) const;
	int Table(const char* tag) const;
	int GlyphIndex(uint code) const { return m_cmap.value(code, 0); }
	void AppendGlyph(int glyph, double scale, double dx, double dy, VectorPath& out, int depth) const;

	QByteArray m_data;
	int m_base = 0; // start of the font inside a collection
	QHash<uint, int> m_cmap;
	int m_numHMetrics = 0, m_locaFormat = 0;
	int m_glyf = -1, m_loca = -1, m_hmtx = -1;
};

// Finds font files for CSS families: @font-face rules first, then the Windows font registry.
class FontResolver
{
public:
	void AddFace(const QString& family, bool bold, bool italic, const QString& file);
	Font* Resolve(const QStringList& families, bool bold, bool italic, QString& warning);
	const QList<Font*>& Fonts() const { return m_loaded; }
	~FontResolver();

private:
	QString FindSystemFile(const QString& family, bool bold, bool italic);
	struct Face { QString family; bool bold, italic; QString file; };
	QList<Face> m_faces;
	QHash<QString, Font*> m_byFile;
	QList<Font*> m_loaded;
	QHash<QString, QString> m_registry; // lower-case registry name -> file
	bool m_registryRead = false;
};

} // namespace HtmlToSwf
