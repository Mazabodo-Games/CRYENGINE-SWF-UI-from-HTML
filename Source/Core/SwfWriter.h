// SWF 8 writer: turns a Scene into DefineShape3/DefineFont3/DefineText2/DefineEditText/DefineBitsLossless2/
// DefineSprite/PlaceObject2-3 tags plus DoAction bytecode.
#pragma once

#include "Scene.h"
#include <QByteArray>
#include <QHash>
#include <QList>

namespace HtmlToSwf
{

class SwfWriter
{
public:
	// actions: compiled ActionScript 2 bytecode for frame 1 (without the trailing end byte is fine either way).
	// hiddenClips receives the _root paths of named nodes that start invisible (the init script hides them).
	QByteArray Write(const Scene& scene, const QList<Font*>& fonts, const QByteArray& actions, QStringList& hiddenClips);

	static QByteArray Tag(int code, const QByteArray& body);

private:
	QByteArray DefineNode(const Node& node, const Scene& scene, int& outId);
	QByteArray EmitChildren(const Node& parent, const Scene& scene, const QString& parentPath, QStringList& hiddenClips);
	QByteArray Place(const Node& node, int depth, int id);
	QByteArray FontTag(const Font& font, int id);
	QByteArray ShapeTag(int id, const VectorPath& path, const Paint& fill, const Scene& scene);
	QByteArray TextTag(int id, const Node& node);
	QByteArray EditTextTag(int id, const Node& node);
	QByteArray BitmapTag(int id, const QImage& image);

	QByteArray m_defs; // definition tags in dependency order
	int m_nextId = 1;
	QHash<const Font*, int> m_fontIds;
	QHash<const Font*, QHash<uint, int>> m_glyphIndex;
	QHash<int, int> m_bitmapIds;
};

} // namespace HtmlToSwf
