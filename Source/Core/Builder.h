// Turns a styled Document into a Scene: CSS layout (block, inline text, flex, absolute), painting
// (backgrounds, gradients, borders, radii, shadows, images, text) and widget structure (parts, state variants).
#pragma once

#include "Document.h"
#include "Font.h"
#include "Scene.h"
#include "StyleValues.h"

#include <deque>

namespace HtmlToSwf
{

class Builder
{
public:
	Builder(Document& doc, FontResolver& fonts, std::vector<Diagnostic>& diags) : m_doc(doc), m_fonts(fonts), m_diags(diags) {}
	bool Build(Scene& scene);

	struct TextFrag
	{
		Font* font = nullptr;
		double size = 16, x = 0, baseline = 0, letterSpacing = 0;
		Color color;
		QString text;
		const Element* owner = nullptr; // element whose style the text uses
	};

	struct Box
	{
		Element* el = nullptr;
		double x = 0, y = 0, w = 0, h = 0; // border box, stage coordinates
		double mt = 0, mr = 0, mb = 0, ml = 0, bt = 0, br = 0, bb = 0, bl = 0, pt = 0, pr = 0, pb = 0, pl = 0;
		std::vector<Box*> children;
		std::vector<TextFrag> text;
		bool positioned = false;
		std::vector<std::pair<Element*, QPointF>> deferredAbsolute;
		double ContentX() const { return x + bl + pl; }
		double ContentY() const { return y + bt + pt; }
		double ContentW() const { return std::max(0.0, w - bl - br - pl - pr); }
		double ContentH() const { return std::max(0.0, h - bt - bb - pt - pb); }
	};

private:
	struct WidgetCtx;

	// Layout
	Box* NewBox(Element* e);
	LengthContext Ctx(const Element* e, double percentBase) const;
	QString S(const Element* e, const char* prop, const QString& def = QString()) const;
	bool IsDisplayed(const Element* e) const;
	bool IsAbsolute(const Element* e) const;
	bool IsInlineLevel(const Element* e) const;
	void ResolveEdges(Box* b, double cbW);
	Box* LayoutBlock(Element* e, double x, double y, double availW, double cbH, bool shrinkToFit, Box* positionedAncestor);
	void LayoutChildren(Box* b, Box* positionedAncestor);
	double LayoutFlow(Box* b, Box* positionedAncestor);
	double LayoutFlex(Box* b, Box* positionedAncestor);
	double LayoutInline(Box* b, const std::vector<Element*>& items, double y, Box* positionedAncestor);
	void LayoutAbsolute(Box* containing, Element* e, QPointF staticPos);
	double MaxContentWidth(Element* e);
	void Offset(Box* b, double dx, double dy);
	Font* FontFor(const Element* e, bool dynamicText = false);
	double FontSizePx(const Element* e) const;
	double LineHeightPx(const Element* e, Font* f) const;
	QString TransformText(const Element* e, const QString& t) const;

	// Painting
	void PaintBox(Box* b, Node* parent, double ox, double oy, const QString& path, WidgetCtx* w);
	void PaintDecoration(Box* b, Node* parent, double ox, double oy);
	void PaintText(Box* b, Node* parent, double ox, double oy);
	void PaintChildren(Box* b, Node* parent, double ox, double oy, const QString& path, WidgetCtx* w);
	void PaintWidget(Box* b, Node* parent, double ox, double oy, const QString& path);
	void PaintVariants(Box* b, Node* group, double ox, double oy, const QString& path, WidgetCtx* w,
	                   const QList<QPair<QString, QSet<QString>>>& variants, Element* stateElement);
	Node* MakeEditText(Box* b, Node* parent, double ox, double oy, const QString& name);
	QString UniqueName(const QString& base);
	void Diag(Diagnostic::Level level, const Element* e, const QString& msg);

	Document& m_doc;
	FontResolver& m_fonts;
	std::vector<Diagnostic>& m_diags;
	Scene* m_scene = nullptr;
	std::deque<Box> m_boxes;
	QHash<const Element*, Box*> m_boxOf;
	QSet<const Element*> m_forceDisplay; // tab pages laid out even when display:none
	QSet<const Element*> m_startHidden;
	QHash<QString, QString> m_pagePaths; // element id -> clip path
	QSet<QString> m_usedNames;
	QSet<QString> m_warnedOnce;
	int m_autoName = 0;
};

} // namespace HtmlToSwf
