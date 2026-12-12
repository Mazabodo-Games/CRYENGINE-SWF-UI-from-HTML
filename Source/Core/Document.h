// HTML parser (tolerant subset), CSS parser and cascade (selectors, specificity, inheritance, custom properties,
// :hover/:active/:checked states).
#pragma once

#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <memory>
#include <vector>

namespace HtmlToSwf
{

struct Element
{
	QString tag;  // lower case; "#text" for text nodes
	QString text; // text nodes only
	QMap<QString, QString> attrs;
	QStringList classes;
	Element* parent = nullptr;
	std::vector<std::unique_ptr<Element>> children;
	int line = 0;

	QMap<QString, QString> style; // computed style for the current state pass

	bool IsText() const { return tag == "#text"; }
	QString Attr(const QString& name, const QString& def = QString()) const { return attrs.value(name, def); }
	bool HasAttr(const QString& name) const { return attrs.contains(name); }
	QString Id() const { return attrs.value("id"); }
	QString TextContent() const;
	int IndexInParent() const;
	int ElementCount() const; // number of element (non-text) siblings including itself
};

struct Diagnostic
{
	enum Level { Info, Warning, Error } level = Warning;
	int line = 0;
	QString message;
};

struct SimpleSelector
{
	QString tag; // empty = any
	QString id;
	QStringList classes;
	QList<QPair<QString, QString>> attrs; // name, value ("" = presence)
	QStringList pseudo;                   // hover, active, checked, first-child, last-child, nth-child(n), disabled
	QChar combinator = ' ';               // relation to the previous compound: ' ' descendant, '>' child
};

struct Selector
{
	QList<SimpleSelector> parts;
	int specificity = 0;
	bool unsupported = false; // pseudo-elements and unknown pseudo-classes
};

struct Declaration
{
	QString property;
	QString value;
	bool important = false;
};

struct Rule
{
	QList<Selector> selectors;
	QList<Declaration> declarations;
	int order = 0;
	int line = 0;
};

struct FontFace
{
	QString family, src;
	bool bold = false, italic = false;
};

class Document
{
public:
	bool Parse(const QString& html, const QString& baseDir);

	Element* Root() const { return m_root.get(); }
	Element* Body() const;
	Element* FindById(const QString& id) const;
	QString baseDir;
	QList<FontFace> fontFaces;
	QStringList scripts;    // text/x-swf script sources
	QList<int> scriptLines;
	std::vector<Diagnostic> diagnostics;

	// Computes element->style for the subtree. Elements in 'states' match the given pseudo-classes
	// (key: element, value: set of "hover", "active", "checked").
	void ComputeStyles(Element* subtree, const QMap<const Element*, QSet<QString>>& states);
	// True when some rule uses the pseudo-class on this element or an ancestor-qualified rule depends on it.
	bool UsesPseudo(const Element* e, const QString& pseudo) const;

	static QStringList SplitTopLevel(const QString& value, QChar sep);

private:
	void ParseCss(const QString& css, int lineOffset);
	bool Matches(const Selector& sel, const Element* e, const QMap<const Element*, QSet<QString>>& states, bool ignoreStates) const;
	bool MatchSimple(const SimpleSelector& s, const Element* e, const QMap<const Element*, QSet<QString>>& states, bool ignoreStates) const;
	void ComputeOne(Element* e, const QMap<const Element*, QSet<QString>>& states);
	static void ExpandShorthand(const QString& prop, const QString& value, QMap<QString, QString>& out);
	QString ResolveVars(const QString& value, const QMap<QString, QString>& style, int depth = 0) const;

	std::unique_ptr<Element> m_root;
	QList<Rule> m_rules;
};

} // namespace HtmlToSwf
