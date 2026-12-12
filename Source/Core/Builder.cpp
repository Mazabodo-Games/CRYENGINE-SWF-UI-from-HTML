#include "Builder.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <functional>

namespace HtmlToSwf
{

namespace
{
const QSet<QString> kWidgetKinds = { "button", "toggle", "checkbox", "radio", "slider", "knob", "stepper", "cycler", "dropdown",
	                                   "tabs", "progress", "ring", "pips" };
const QSet<QString> kPartNames = { "track", "fill", "thumb", "value", "pointer", "dial", "pip", "dec", "inc", "prev", "next", "list", "option", "label" };

QString Sanitize(const QString& s)
{
	QString out;
	for (QChar c : s)
		out += (c.isLetterOrNumber() || c == '_') ? c : QChar('_');
	if (out.isEmpty() || out[0].isDigit())
		out.prepend('n');
	return out;
}

QString WidgetKind(const Element* e)
{
	if (e->IsText()) return QString();
	const QString w = e->Attr("data-widget").toLower();
	if (!w.isEmpty()) return w;
	if (e->tag == "button") return "button";
	if (e->tag == "input")
	{
		const QString t = e->Attr("type", "text").toLower();
		if (t == "range") return "slider";
		if (t == "checkbox") return "checkbox";
		if (t == "radio") return "radio";
		if (t == "button" || t == "submit") return "button";
	}
	if (e->tag == "progress" || e->tag == "meter") return "progress";
	return QString();
}

bool IsWhitespace(const QString& s)
{
	for (QChar c : s)
		if (!c.isSpace()) return false;
	return true;
}
} // namespace

struct Builder::WidgetCtx
{
	QString kind;
	Box* box = nullptr;      // widget box
	Node* group = nullptr;   // widget group
	QString path;            // clip path of the widget group
	WidgetInfo* info = nullptr;
	Box* track = nullptr;
	int pipCount = 0, optionCount = 0;
	QStringList optionTexts, optionValues;
	bool vertical = false;
	bool inVariant = false;
};

void Builder::Diag(Diagnostic::Level level, const Element* e, const QString& msg)
{
	const QString key = msg;
	if (level != Diagnostic::Error && m_warnedOnce.contains(key))
		return;
	m_warnedOnce.insert(key);
	m_diags.push_back({ level, e ? e->line : 0, msg });
}

QString Builder::UniqueName(const QString& base)
{
	QString n = Sanitize(base);
	if (!m_usedNames.contains(n))
	{
		m_usedNames.insert(n);
		return n;
	}
	for (int i = 2;; ++i)
		if (!m_usedNames.contains(n + QString::number(i)))
		{
			m_usedNames.insert(n + QString::number(i));
			return n + QString::number(i);
		}
}

QString Builder::S(const Element* e, const char* prop, const QString& def) const
{
	if (!e) return def;
	return e->style.value(QLatin1String(prop), def);
}

double Builder::FontSizePx(const Element* e) const
{
	const double parent = e && e->parent && !e->parent->IsText() && e->parent->tag != "#document" ? FontSizePx(e->parent) : 16.0;
	if (!e || e->IsText()) return parent;
	const QString v = S(e, "font-size", "16px").trimmed().toLower();
	static const QMap<QString, double> keywords = { { "xx-small", 9 }, { "x-small", 10 }, { "small", 13 }, { "medium", 16 },
		{ "large", 18 }, { "x-large", 24 }, { "xx-large", 32 } };
	if (keywords.contains(v)) return keywords.value(v);
	LengthContext c;
	c.fontSize = parent;
	c.percentBase = parent;
	c.stageW = m_scene->width;
	c.stageH = m_scene->height;
	return LengthOr(v, c, parent);
}

LengthContext Builder::Ctx(const Element* e, double percentBase) const
{
	LengthContext c;
	c.percentBase = percentBase;
	c.fontSize = FontSizePx(e);
	c.stageW = m_scene->width;
	c.stageH = m_scene->height;
	return c;
}

bool Builder::IsDisplayed(const Element* e) const
{
	if (e->IsText()) return true;
	if (m_forceDisplay.contains(e)) return true;
	return S(e, "display", "inline") != "none";
}

bool Builder::IsAbsolute(const Element* e) const
{
	if (e->IsText()) return false;
	const QString p = S(e, "position", "static");
	return p == "absolute" || p == "fixed";
}

bool Builder::IsInlineLevel(const Element* e) const
{
	if (e->IsText()) return true;
	const QString d = m_forceDisplay.contains(e) ? "block" : S(e, "display", "inline");
	return d == "inline" || d == "inline-block" || d == "inline-flex";
}

Font* Builder::FontFor(const Element* e, bool dynamicText)
{
	const QStringList families = Document::SplitTopLevel(S(e, "font-family", "serif"), ',');
	const QString weight = S(e, "font-weight", "normal");
	const bool bold = weight == "bold" || weight == "bolder" || weight.toInt() >= 600;
	const bool italic = S(e, "font-style", "normal").contains("italic") || S(e, "font-style").contains("oblique");
	QString warning;
	Font* f = m_fonts.Resolve(families, bold, italic, warning);
	if (!warning.isEmpty())
		for (const QString& w : warning.split('\n', QString::SkipEmptyParts))
			Diag(Diagnostic::Warning, e, w);
	if (!f)
		Diag(Diagnostic::Error, e, "No usable TrueType font found for '" + families.join(", ") + "'");
	if (f && dynamicText)
		f->embedAllPrintable = true;
	return f;
}

double Builder::LineHeightPx(const Element* e, Font* f) const
{
	const double size = FontSizePx(e);
	const QString lh = S(e, "line-height", "normal").trimmed();
	if (lh == "normal")
		return f ? std::max(size, f->LineHeightPx(size)) : size * 1.2;
	bool ok;
	const double mult = lh.toDouble(&ok);
	if (ok) return mult * size;
	LengthContext c = Ctx(e, size);
	return LengthOr(lh, c, size * 1.2);
}

QString Builder::TransformText(const Element* e, const QString& t) const
{
	const QString tt = S(e, "text-transform", "none");
	if (tt == "uppercase") return t.toUpper();
	if (tt == "lowercase") return t.toLower();
	if (tt == "capitalize")
	{
		QString r = t;
		bool start = true;
		for (QChar& c : r)
		{
			if (start && c.isLetter()) c = c.toUpper();
			start = c.isSpace();
		}
		return r;
	}
	return t;
}

// ================================================================================================= layout

Builder::Box* Builder::NewBox(Element* e)
{
	m_boxes.emplace_back();
	Box* b = &m_boxes.back();
	b->el = e;
	if (e) m_boxOf.insert(e, b);
	return b;
}

void Builder::ResolveEdges(Box* b, double cbW)
{
	const Element* e = b->el;
	const LengthContext c = Ctx(e, cbW);
	auto len = [&](const char* p) { return LengthOr(S(e, p, "0"), c, 0); };
	b->mt = len("margin-top"); b->mr = len("margin-right"); b->mb = len("margin-bottom"); b->ml = len("margin-left");
	b->pt = len("padding-top"); b->pr = len("padding-right"); b->pb = len("padding-bottom"); b->pl = len("padding-left");
	auto border = [&](const char* side) {
		const QString style = S(e, QString("border-%1-style").arg(side).toLatin1().constData(), "none");
		if (style == "none" || style == "hidden") return 0.0;
		return LengthOr(S(e, QString("border-%1-width").arg(side).toLatin1().constData(), "medium"), c, 3);
	};
	b->bt = border("top"); b->br = border("right"); b->bb = border("bottom"); b->bl = border("left");
}

void Builder::Offset(Box* b, double dx, double dy)
{
	if (dx == 0 && dy == 0) return;
	b->x += dx;
	b->y += dy;
	for (TextFrag& t : b->text) { t.x += dx; t.baseline += dy; }
	for (Box* c : b->children) Offset(c, dx, dy);
}

double Builder::MaxContentWidth(Element* e)
{
	if (e->IsText())
	{
		const Element* owner = e->parent;
		Font* f = FontFor(owner);
		if (!f) return 0;
		const double size = FontSizePx(owner);
		const LengthContext c = Ctx(owner, 0);
		const double ls = LengthOr(S(owner, "letter-spacing", "0"), c, 0);
		QString t = TransformText(owner, e->text);
		if (S(owner, "white-space", "normal") != "pre")
		{
			// Collapse white space like the inline layout does (a space between words still has a width).
			t.replace(QChar('\n'), QChar(' ')).replace(QChar('\t'), QChar(' ')).replace(QChar('\r'), QChar(' '));
			while (t.contains("  ")) t.replace("  ", " ");
		}
		double w = 0, best = 0;
		for (QChar ch : t)
		{
			if (ch == '\n') { best = std::max(best, w); w = 0; continue; }
			w += f->Advance(ch.unicode(), size) + ls;
		}
		return std::max(best, w);
	}
	if (!IsDisplayed(e)) return 0;
	const LengthContext c = Ctx(e, 0);
	double explicitW;
	if (ParseLength(S(e, "width"), c, explicitW) && !S(e, "width").contains('%'))
	{
		if (S(e, "box-sizing") == "border-box")
		{
			Box tmp;
			tmp.el = e;
			ResolveEdges(&tmp, 0);
			return std::max(0.0, explicitW - tmp.bl - tmp.br - tmp.pl - tmp.pr);
		}
		return explicitW;
	}
	if (e->tag == "img")
	{
		const QImage img(QDir(m_doc.baseDir).filePath(e->Attr("src")));
		return img.isNull() ? 0 : img.width();
	}
	auto outer = [&](Element* child) {
		Box tmp;
		tmp.el = child;
		ResolveEdges(&tmp, 0);
		return MaxContentWidth(child) + tmp.bl + tmp.br + tmp.pl + tmp.pr + tmp.ml + tmp.mr;
	};
	const QString display = S(e, "display", "block");
	if ((display == "flex" || display == "inline-flex") && !S(e, "flex-direction", "row").startsWith("column"))
	{
		double sum = 0;
		int n = 0;
		for (auto& c2 : e->children)
		{
			if (c2->IsText() ? IsWhitespace(c2->text) : (!IsDisplayed(c2.get()) || IsAbsolute(c2.get()))) continue;
			sum += c2->IsText() ? MaxContentWidth(c2.get()) : outer(c2.get());
			++n;
		}
		return sum + std::max(0, n - 1) * LengthOr(S(e, "column-gap", "0"), c, 0);
	}
	double best = 0, line = 0;
	for (auto& c2 : e->children)
	{
		Element* ch = c2.get();
		if (!ch->IsText() && (!IsDisplayed(ch) || IsAbsolute(ch))) continue;
		if (ch->tag == "br") { best = std::max(best, line); line = 0; continue; }
		if (IsInlineLevel(ch))
			line += ch->IsText() ? MaxContentWidth(ch) : outer(ch);
		else
		{
			best = std::max(best, line);
			line = 0;
			best = std::max(best, outer(ch));
		}
	}
	return std::max(best, line);
}

Builder::Box* Builder::LayoutBlock(Element* e, double x, double y, double availW, double cbH, bool shrinkToFit, Box* pa)
{
	Box* b = NewBox(e);
	ResolveEdges(b, availW);
	const QString position = S(e, "position", "static");
	b->positioned = position != "static";
	const LengthContext cw = Ctx(e, availW), ch = Ctx(e, cbH);
	const bool borderBox = S(e, "box-sizing", "content-box") == "border-box";
	const double hEdges = b->bl + b->br + b->pl + b->pr, vEdges = b->bt + b->bb + b->pt + b->pb;

	double width;
	bool explicitWidth = ParseLength(S(e, "width"), cw, width);
	if (explicitWidth)
		width = borderBox ? width : width + hEdges;
	else if (e->tag == "img")
	{
		const QImage img(QDir(m_doc.baseDir).filePath(e->Attr("src")));
		double hh;
		if (!img.isNull() && ParseLength(S(e, "height"), ch, hh) && img.height() > 0)
			width = hh * img.width() / img.height() + hEdges;
		else
			width = (img.isNull() ? 0 : img.width()) + hEdges;
		explicitWidth = true;
	}
	else if (shrinkToFit)
		width = std::min(availW - b->ml - b->mr, MaxContentWidth(e) + hEdges);
	else
		width = availW - b->ml - b->mr;
	double mn, mx;
	if (ParseLength(S(e, "max-width"), cw, mx)) width = std::min(width, borderBox ? mx : mx + hEdges);
	if (ParseLength(S(e, "min-width"), cw, mn)) width = std::max(width, borderBox ? mn : mn + hEdges);
	width = std::max(width, hEdges);
	if (explicitWidth && !shrinkToFit && S(e, "margin-left") == "auto" && S(e, "margin-right") == "auto")
		b->ml = b->mr = std::max(0.0, (availW - width) / 2);
	else if (explicitWidth && !shrinkToFit && S(e, "margin-left") == "auto")
		b->ml = std::max(0.0, availW - width - b->mr);

	b->x = x + b->ml;
	b->y = y + b->mt;
	b->w = width;
	double height;
	const bool explicitHeight = (cbH > 0 || !S(e, "height").contains('%')) && ParseLength(S(e, "height"), ch, height);
	if (explicitHeight)
		b->h = borderBox ? height : height + vEdges;
	else if (e->tag == "img")
	{
		const QImage img(QDir(m_doc.baseDir).filePath(e->Attr("src")));
		b->h = (img.isNull() || img.width() == 0 ? 0 : (b->w - hEdges) * img.height() / img.width()) + vEdges;
	}
	else
		b->h = vEdges; // provisional, so percentages inside resolve against 0 like CSS auto heights

	Box* childPa = b->positioned ? b : pa;
	const double contentH = (e->tag == "img") ? 0 : (S(e, "display").contains("flex") ? LayoutFlex(b, childPa) : LayoutFlow(b, childPa));
	if (!explicitHeight && e->tag != "img")
		b->h = contentH + vEdges;
	if (ParseLength(S(e, "max-height"), ch, mx)) b->h = std::min(b->h, borderBox ? mx : mx + vEdges);
	if (ParseLength(S(e, "min-height"), ch, mn)) b->h = std::max(b->h, borderBox ? mn : mn + vEdges);

	if (position == "relative" || position == "sticky")
	{
		double dx = 0, dy = 0, v;
		if (ParseLength(S(e, "left"), cw, v)) dx = v;
		else if (ParseLength(S(e, "right"), cw, v)) dx = -v;
		if (ParseLength(S(e, "top"), ch, v)) dy = v;
		else if (ParseLength(S(e, "bottom"), ch, v)) dy = -v;
		Offset(b, dx, dy);
	}
	if (b->positioned)
	{
		auto list = std::move(b->deferredAbsolute);
		b->deferredAbsolute.clear();
		for (auto& item : list)
			LayoutAbsolute(b, item.first, item.second);
	}
	return b;
}

void Builder::LayoutAbsolute(Box* cb, Element* e, QPointF staticPos)
{
	const double cbX = cb->x + cb->bl, cbY = cb->y + cb->bt;
	const double cbW = cb->w - cb->bl - cb->br, cbH = cb->h - cb->bt - cb->bb;
	const LengthContext cw = Ctx(e, cbW), ch = Ctx(e, cbH);
	double left, right, top, bottom, width, height;
	const bool hasL = ParseLength(S(e, "left"), cw, left), hasR = ParseLength(S(e, "right"), cw, right);
	const bool hasT = ParseLength(S(e, "top"), ch, top), hasB = ParseLength(S(e, "bottom"), ch, bottom);
	const bool hasW = ParseLength(S(e, "width"), cw, width);
	const bool hasH = ParseLength(S(e, "height"), ch, height);
	Box tmp;
	tmp.el = e;
	ResolveEdges(&tmp, cbW);
	double avail = cbW;
	bool shrink = !hasW;
	if (!hasW && hasL && hasR)
	{
		avail = cbW - left - right;
		shrink = false;
	}
	Box* b = LayoutBlock(e, 0, 0, avail, cbH, shrink, cb);
	if (!hasH && hasT && hasB)
	{
		const double want = cbH - top - bottom - b->mt - b->mb;
		if (want > b->h) b->h = want;
	}
	double x = hasL ? cbX + left : hasR ? cbX + cbW - right - b->w - b->mr - b->ml : staticPos.x();
	double y = hasT ? cbY + top : hasB ? cbY + cbH - bottom - b->h - b->mb - b->mt : staticPos.y();
	// LayoutBlock placed the border box at (ml, mt).
	Offset(b, x, y);
	Box* parentBox = m_boxOf.value(e->parent, cb);
	parentBox->children.push_back(b);
}

double Builder::LayoutFlow(Box* b, Box* pa)
{
	Element* e = b->el;
	double cursor = b->ContentY();
	double prevMb = 0;
	bool anyBlock = false;
	std::vector<Element*> inlineRun;
	auto flushInline = [&]() {
		bool content = false;
		for (Element* i : inlineRun)
			if (!i->IsText() || !IsWhitespace(i->text) || S(i->parent, "white-space") == "pre") { content = true; break; }
		if (content)
		{
			cursor += prevMb;
			prevMb = 0;
			cursor += LayoutInline(b, inlineRun, cursor, pa);
		}
		inlineRun.clear();
	};
	for (auto& cptr : e->children)
	{
		Element* c = cptr.get();
		if (!c->IsText() && !IsDisplayed(c)) continue;
		if (IsAbsolute(c))
		{
			Box* target = pa ? pa : b;
			const QPointF staticPos(b->ContentX(), cursor + prevMb);
			if (target == b)
				b->deferredAbsolute.push_back({ c, staticPos });
			else
				target->deferredAbsolute.push_back({ c, staticPos });
			continue;
		}
		if (IsInlineLevel(c))
		{
			inlineRun.push_back(c);
			continue;
		}
		flushInline();
		const double mt = LengthOr(S(c, "margin-top", "0"), Ctx(c, b->ContentW()), 0);
		const double collapsed = anyBlock ? std::max(prevMb, mt) - mt : prevMb;
		Box* cb = LayoutBlock(c, b->ContentX(), cursor + collapsed, b->ContentW(), b->ContentH(), false, pa);
		b->children.push_back(cb);
		cursor = cb->y + cb->h;
		prevMb = cb->mb;
		anyBlock = true;
	}
	flushInline();
	return cursor + prevMb - b->ContentY();
}

double Builder::LayoutInline(Box* b, const std::vector<Element*>& items, double top, Box* pa)
{
	struct Piece
	{
		enum Kind { Word, Space, Atomic, Break } kind;
		QString text;
		const Element* owner = nullptr;
		Font* font = nullptr;
		double width = 0, size = 16, ls = 0, above = 0, below = 0;
		Box* box = nullptr;
	};
	std::vector<Piece> pieces;
	const double availW = b->ContentW();

	std::function<void(Element*)> gather = [&](Element* el) {
		if (el->IsText())
		{
			const Element* owner = el->parent;
			Font* f = FontFor(owner);
			if (!f) return;
			const double size = FontSizePx(owner);
			const double ls = LengthOr(S(owner, "letter-spacing", "0"), Ctx(owner, 0), 0);
			const double lh = LineHeightPx(owner, f);
			const double half = (lh - (f->AscentPx(size) + f->DescentPx(size))) / 2;
			const QString ws = S(owner, "white-space", "normal");
			QString t = TransformText(owner, el->text);
			if (ws != "pre" && ws != "pre-wrap")
			{
				t.replace('\n', ' ').replace('\t', ' ').replace('\r', ' ');
				while (t.contains("  ")) t.replace("  ", " ");
			}
			QString word;
			auto flushWord = [&]() {
				if (word.isEmpty()) return;
				Piece p{ Piece::Word, word, owner, f };
				p.size = size; p.ls = ls;
				for (QChar ch : word)
				{
					uint code = ch.unicode();
					if (code == 0xA0 && !f->HasChar(code)) code = ' ';
					if (!f->HasChar(code) && code != ' ')
						Diag(Diagnostic::Warning, owner, QString("Character '%1' (U+%2) is not in font %3; draw it as a shape or pick another font")
							.arg(ch).arg(code, 4, 16, QChar('0')).arg(QFileInfo(f->path).fileName()));
					else
						f->usedChars.insert(code);
					p.width += f->Advance(code, size) + ls;
				}
				p.above = half + f->AscentPx(size);
				p.below = f->DescentPx(size) + half;
				pieces.push_back(p);
				word.clear();
			};
			for (QChar ch : t)
			{
				if (ch == ' ' || (ch == '\n' && (ws == "pre" || ws == "pre-wrap")))
				{
					flushWord();
					if (ch == '\n') { pieces.push_back({ Piece::Break }); continue; }
					Piece sp{ Piece::Space, " ", owner, f };
					sp.size = size; sp.ls = ls;
					sp.width = f->Advance(' ', size) + ls;
					sp.above = half + f->AscentPx(size);
					sp.below = f->DescentPx(size) + half;
					f->usedChars.insert(' ');
					pieces.push_back(sp);
				}
				else
					word += ch;
			}
			flushWord();
			return;
		}
		if (!IsDisplayed(el)) return;
		if (el->tag == "br") { pieces.push_back({ Piece::Break }); return; }
		if (IsAbsolute(el))
		{
			(pa ? pa : b)->deferredAbsolute.push_back({ el, QPointF(b->ContentX(), top) });
			return;
		}
		const QString d = S(el, "display", "inline");
		// Inline elements with box decoration become atomic so that their background and border can be drawn.
		const bool decorated = S(el, "background-color", "transparent") != "transparent" || S(el, "background-image", "none") != "none" ||
		                       S(el, "border-left-style", "none") != "none" || !WidgetKind(el).isEmpty() || !el->Attr("data-part").isEmpty() ||
		                       !el->Attr("data-bind").isEmpty() || !el->Id().isEmpty();
		if (d == "inline" && !decorated)
		{
			for (auto& c : el->children)
				gather(c.get());
			return;
		}
		Box* ab = LayoutBlock(el, 0, 0, availW, b->ContentH(), true, pa);
		Piece p{ Piece::Atomic };
		p.box = ab;
		p.owner = el;
		p.width = ab->w + ab->ml + ab->mr;
		p.above = ab->h + ab->mt + ab->mb;
		p.below = 0;
		pieces.push_back(p);
	};
	for (Element* el : items)
		gather(el);

	// Line breaking.
	const bool nowrap = S(b->el, "white-space", "normal") == "nowrap" || S(b->el, "white-space") == "pre";
	const QString align = S(b->el, "text-align", "left");
	double y = top;
	size_t i = 0;
	const Font* strutFont = FontFor(b->el);
	const double strutSize = FontSizePx(b->el);
	const double strutLh = LineHeightPx(b->el, const_cast<Font*>(strutFont));
	const double strutHalf = strutFont ? (strutLh - strutFont->AscentPx(strutSize) - strutFont->DescentPx(strutSize)) / 2 : 0;
	const double strutAbove = strutFont ? strutHalf + strutFont->AscentPx(strutSize) : strutLh * 0.8;
	const double strutBelow = strutFont ? strutFont->DescentPx(strutSize) + strutHalf : strutLh * 0.2;
	while (i < pieces.size())
	{
		// Skip leading spaces.
		while (i < pieces.size() && pieces[i].kind == Piece::Space) ++i;
		if (i >= pieces.size()) break;
		size_t j = i;
		double w = 0;
		size_t lastBreak = i;
		bool forced = false;
		while (j < pieces.size())
		{
			if (pieces[j].kind == Piece::Break) { forced = true; break; }
			if (!nowrap && w + pieces[j].width > availW + 0.01 && j > i && pieces[j].kind != Piece::Space)
			{
				if (lastBreak > i) j = lastBreak;
				break;
			}
			w += pieces[j].width;
			if (pieces[j].kind == Piece::Space) lastBreak = j;
			++j;
		}
		size_t end = j;
		// Trim trailing spaces from the line width.
		size_t visibleEnd = end;
		while (visibleEnd > i && pieces[visibleEnd - 1].kind == Piece::Space) --visibleEnd;
		double lineW = 0, above = strutAbove, below = strutBelow;
		bool hasText = false;
		for (size_t k = i; k < visibleEnd; ++k)
		{
			lineW += pieces[k].width;
			above = std::max(above, pieces[k].above);
			below = std::max(below, pieces[k].below);
			hasText |= pieces[k].kind != Piece::Atomic;
		}
		if (!hasText)
		{
			// Lines with only atomic boxes do not need the strut descent.
			above = 0; below = 0;
			for (size_t k = i; k < visibleEnd; ++k) above = std::max(above, pieces[k].above);
		}
		double x = b->ContentX();
		if (align == "center") x += (availW - lineW) / 2;
		else if (align == "right" || align == "end") x += availW - lineW;
		const double baseline = y + above;
		for (size_t k = i; k < visibleEnd; ++k)
		{
			Piece& p = pieces[k];
			if (p.kind == Piece::Atomic)
			{
				Offset(p.box, x + 0, baseline - p.above);
				b->children.push_back(p.box);
			}
			else if (!b->text.empty() && b->text.back().owner == p.owner && b->text.back().font == p.font &&
			         std::fabs(b->text.back().baseline - baseline) < 0.01 && p.kind != Piece::Atomic)
				b->text.back().text += p.text;
			else
			{
				TextFrag t;
				t.font = p.font;
				t.size = p.size;
				t.letterSpacing = p.ls;
				t.x = x;
				t.baseline = baseline;
				t.owner = p.owner;
				t.text = p.text;
				Color col;
				ParseColor(S(p.owner, "color", "black"), col);
				t.color = col;
				b->text.push_back(t);
			}
			x += p.width;
		}
		y += above + below;
		i = forced ? end + 1 : end;
	}
	return y - top;
}

double Builder::LayoutFlex(Box* b, Box* pa)
{
	Element* e = b->el;
	const QString dir = S(e, "flex-direction", "row");
	const bool row = !dir.startsWith("column");
	const bool reverse = dir.endsWith("reverse");
	const LengthContext c = Ctx(e, b->ContentW());
	const double gap = LengthOr(S(e, row ? "column-gap" : "row-gap", "0"), c, 0);
	const QString justify = S(e, "justify-content", "flex-start");
	const QString alignItems = S(e, "align-items", "stretch");
	if (S(e, "flex-wrap", "nowrap") != "nowrap")
		Diag(Diagnostic::Warning, e, "flex-wrap is not supported; items stay on one line");

	double explicitH;
	const bool hasHeight = ParseLength(S(e, "height"), Ctx(e, 0), explicitH) && !S(e, "height").contains('%');
	const double containerMain = row ? b->ContentW() : (hasHeight ? b->ContentH() : -1);

	struct Item { Element* el; Box* box = nullptr; double basis = 0, grow = 0, shrink = 1, mainMargin = 0; bool text = false; double edges = 0; };
	std::vector<Item> items;
	for (auto& cp : e->children)
	{
		Element* ch = cp.get();
		if (ch->IsText())
		{
			if (!IsWhitespace(ch->text))
				items.push_back({ ch, nullptr, 0, 0, 0, 0, true });
			continue;
		}
		if (!IsDisplayed(ch)) continue;
		if (IsAbsolute(ch))
		{
			(pa ? pa : b)->deferredAbsolute.push_back({ ch, QPointF(b->ContentX(), b->ContentY()) });
			continue;
		}
		Item it{ ch };
		it.grow = S(ch, "flex-grow", "0").toDouble();
		it.shrink = S(ch, "flex-shrink", "1").toDouble();
		items.push_back(it);
	}
	if (reverse) std::reverse(items.begin(), items.end());

	// Basis.
	for (Item& it : items)
	{
		if (it.text)
		{
			it.basis = row ? MaxContentWidth(it.el) : LineHeightPx(e, FontFor(e));
			continue;
		}
		Box tmp;
		tmp.el = it.el;
		ResolveEdges(&tmp, b->ContentW());
		it.mainMargin = row ? tmp.ml + tmp.mr : tmp.mt + tmp.mb;
		const bool borderBox = S(it.el, "box-sizing") == "border-box";
		const double edges = row ? tmp.bl + tmp.br + tmp.pl + tmp.pr : tmp.bt + tmp.bb + tmp.pt + tmp.pb;
		it.edges = edges;
		double v;
		const QString basis = S(it.el, "flex-basis", "auto");
		const LengthContext ic = Ctx(it.el, row ? b->ContentW() : std::max(0.0, containerMain));
		if (basis != "auto" && basis != "content" && ParseLength(basis, ic, v) && !(basis.contains('%') && containerMain < 0))
			it.basis = borderBox ? v : v + edges;
		else if (ParseLength(S(it.el, row ? "width" : "height"), ic, v) && !(S(it.el, row ? "width" : "height").contains('%') && containerMain < 0))
			it.basis = borderBox ? v : v + edges;
		else if (row)
			it.basis = MaxContentWidth(it.el) + edges;
		else
		{
			Box* probe = LayoutBlock(it.el, 0, 0, b->ContentW(), 0, alignItems != "stretch", pa);
			it.basis = probe->h;
		}
	}
	double used = 0;
	for (const Item& it : items) used += it.basis + it.mainMargin;
	used += gap * std::max<int>(0, int(items.size()) - 1);
	if (containerMain >= 0)
	{
		const double free = containerMain - used;
		double totalGrow = 0, totalShrink = 0;
		for (const Item& it : items) { totalGrow += it.grow; totalShrink += it.shrink * it.basis; }
		if (free > 0 && totalGrow > 0)
			for (Item& it : items) it.basis += free * it.grow / totalGrow;
		else if (free < 0 && totalShrink > 0)
			for (Item& it : items) it.basis = std::max(0.0, it.basis + free * it.shrink * it.basis / totalShrink);
		used = 0;
		for (const Item& it : items) used += it.basis + it.mainMargin;
		used += gap * std::max<int>(0, int(items.size()) - 1);
	}

	// Layout each item at its final main size.
	double crossMax = 0;
	for (Item& it : items)
	{
		if (it.text) continue;
		Box* ib;
		if (row)
		{
			// Lay out with the final border width by giving exactly that width as the available width.
			Element* el = it.el;
			// The width is written in the element's own box-sizing so its height keeps its meaning.
			const QString savedW = el->style.value("width");
			const bool borderBox = S(el, "box-sizing") == "border-box";
			el->style["width"] = QString("%1px").arg(std::max(0.0, it.basis - (borderBox ? 0 : it.edges)));
			ib = LayoutBlock(el, 0, 0, it.basis + it.mainMargin, hasHeight ? b->ContentH() : 0, false, pa);
			if (savedW.isEmpty()) el->style.remove("width"); else el->style["width"] = savedW;
			crossMax = std::max(crossMax, ib->h + ib->mt + ib->mb);
		}
		else
		{
			const bool stretch = (S(it.el, "align-self", "auto") == "auto" ? alignItems : S(it.el, "align-self")) == "stretch";
			ib = LayoutBlock(it.el, 0, 0, b->ContentW(), it.basis, !stretch, pa);
			if (ib->h < it.basis) ib->h = it.basis;
			crossMax = std::max(crossMax, ib->w + ib->ml + ib->mr);
		}
		it.box = ib;
	}
	for (const Item& it : items)
		if (it.text)
			crossMax = std::max(crossMax, row ? LineHeightPx(e, FontFor(e)) : MaxContentWidth(it.el));
	const double crossSize = row ? (hasHeight ? b->ContentH() : crossMax) : b->ContentW();

	// Main axis distribution.
	const double mainSpace = row ? b->ContentW() : (containerMain >= 0 ? containerMain : used);
	const double free = std::max(0.0, mainSpace - used);
	double pos = 0, between = gap;
	const int n = int(items.size());
	if (justify == "center") pos = free / 2;
	else if (justify == "flex-end" || justify == "end" || justify == "right") pos = free;
	else if (justify == "space-between" && n > 1) between = gap + free / (n - 1);
	else if (justify == "space-around" && n > 0) { between = gap + free / n; pos = free / n / 2; }
	else if (justify == "space-evenly" && n > 0) { between = gap + free / (n + 1); pos = free / (n + 1); }

	for (Item& it : items)
	{
		const QString selfAlign = it.text ? alignItems : (S(it.el, "align-self", "auto") == "auto" ? alignItems : S(it.el, "align-self"));
		if (it.text)
		{
			// Anonymous text item: a single line.
			std::vector<Element*> one{ it.el };
			const size_t before = b->text.size();
			const double lineH = LayoutInline(b, one, 0, pa);
			double tx = row ? b->ContentX() + pos : b->ContentX();
			double ty = row ? b->ContentY() : b->ContentY() + pos;
			if (row)
			{
				if (selfAlign == "center") ty += (crossSize - lineH) / 2;
				else if (selfAlign == "flex-end" || selfAlign == "end") ty += crossSize - lineH;
			}
			for (size_t k = before; k < b->text.size(); ++k)
			{
				b->text[k].x += tx - b->ContentX();
				b->text[k].baseline += ty;
			}
			pos += it.basis + between;
			continue;
		}
		Box* ib = it.box;
		const double itemCross = row ? ib->h + ib->mt + ib->mb : ib->w + ib->ml + ib->mr;
		double crossOff = 0;
		if (selfAlign == "center") crossOff = (crossSize - itemCross) / 2;
		else if (selfAlign == "flex-end" || selfAlign == "end") crossOff = crossSize - itemCross;
		else if (selfAlign == "stretch")
		{
			double tmp;
			if (row && !ParseLength(S(it.el, "height"), Ctx(it.el, 0), tmp)) ib->h = std::max(ib->h, crossSize - ib->mt - ib->mb);
			if (!row && !ParseLength(S(it.el, "width"), Ctx(it.el, 0), tmp)) ib->w = std::max(ib->w, crossSize - ib->ml - ib->mr);
		}
		// LayoutBlock placed the border box at (ml, mt) from the origin.
		if (row)
			Offset(ib, b->ContentX() + pos, b->ContentY() + crossOff);
		else
			Offset(ib, b->ContentX() + crossOff, b->ContentY() + pos);
		b->children.push_back(ib);
		pos += it.basis + it.mainMargin + between;
	}
	return row ? crossSize : std::max(used, containerMain);
}

// ================================================================================================= painting

namespace
{
void CornerRadii(const QMap<QString, QString>& s, double w, double h, const LengthContext& ctx, double r[4])
{
	const char* names[4] = { "border-top-left-radius", "border-top-right-radius", "border-bottom-right-radius", "border-bottom-left-radius" };
	for (int i = 0; i < 4; ++i)
	{
		LengthContext c = ctx;
		c.percentBase = std::min(w, h);
		r[i] = LengthOr(s.value(names[i], "0").section(' ', 0, 0), c, 0);
	}
}
} // namespace

void Builder::PaintDecoration(Box* b, Node* parent, double ox, double oy)
{
	const Element* e = b->el;
	const auto& s = e->style;
	const LengthContext ctx = Ctx(e, b->w);
	Color current;
	ParseColor(S(e, "color", "black"), current);
	double r[4];
	CornerRadii(s, b->w, b->h, ctx, r);
	const double x = b->x - ox, y = b->y - oy;

	// Outer shadows, drawn under the box.
	const QList<ParsedShadow> shadows = ParseShadows(S(e, "box-shadow", "none"), ctx, current);
	for (int i = shadows.size() - 1; i >= 0; --i)
	{
		const ParsedShadow& sh = shadows[i];
		if (sh.inset)
		{
			Diag(Diagnostic::Warning, e, "inset box-shadow is not supported");
			continue;
		}
		double sr[4];
		for (int k = 0; k < 4; ++k) sr[k] = r[k] > 0 ? r[k] + sh.spread : 0;
		auto shape = std::make_unique<Node>();
		shape->type = Node::Shape;
		shape->path = VectorPath::RoundedRect(x + sh.dx - sh.spread, y + sh.dy - sh.spread, b->w + 2 * sh.spread, b->h + 2 * sh.spread, sr);
		shape->fill.kind = Paint::Solid;
		shape->fill.color = sh.color;
		if (sh.blur > 0)
		{
			auto g = std::make_unique<Node>();
			g->type = Node::Group;
			Filter f;
			f.kind = Filter::Blur;
			f.blurX = f.blurY = sh.blur;
			g->filters.push_back(f);
			g->Add(std::move(shape));
			parent->Add(std::move(g));
		}
		else
			parent->Add(std::move(shape));
	}

	const VectorPath outline = VectorPath::RoundedRect(x, y, b->w, b->h, r);
	Color bg;
	if (ParseColor(S(e, "background-color", "transparent"), bg, current) && bg.a > 0)
	{
		auto shape = std::make_unique<Node>();
		shape->type = Node::Shape;
		shape->path = outline;
		shape->fill.kind = Paint::Solid;
		shape->fill.color = bg;
		parent->Add(std::move(shape));
	}
	const QString images = S(e, "background-image", "none");
	if (images != "none" && !images.isEmpty())
	{
		const QStringList layers = Document::SplitTopLevel(images, ',');
		for (int i = layers.size() - 1; i >= 0; --i)
		{
			const QString layer = layers[i].trimmed();
			auto shape = std::make_unique<Node>();
			shape->type = Node::Shape;
			shape->path = outline;
			if (layer.startsWith("url("))
			{
				QString file = layer.mid(4, layer.size() - 5).trimmed();
				file.remove('"').remove('\'');
				QImage img(QDir(m_doc.baseDir).filePath(file));
				if (img.isNull())
				{
					Diag(Diagnostic::Error, e, "Cannot load image " + file);
					continue;
				}
				double bw = img.width(), bh = img.height();
				const QString size = S(e, "background-size", "auto");
				if (size == "cover" || size == "contain")
				{
					const double k = size == "cover" ? std::max(b->w / bw, b->h / bh) : std::min(b->w / bw, b->h / bh);
					bw *= k; bh *= k;
				}
				else if (size != "auto")
				{
					const QStringList sz = size.split(' ', QString::SkipEmptyParts);
					LengthContext cx = ctx; cx.percentBase = b->w;
					LengthContext cy = ctx; cy.percentBase = b->h;
					double v;
					if (ParseLength(sz.value(0), cx, v)) { bh = sz.size() > 1 ? bh : bh * v / bw; bw = v; }
					if (sz.size() > 1 && ParseLength(sz[1], cy, v)) bh = v;
				}
				const QStringList pos = S(e, "background-position", "0% 0%").split(' ', QString::SkipEmptyParts);
				auto place = [&](const QString& t, double box, double img) {
					if (t == "center") return (box - img) / 2;
					if (t == "right" || t == "bottom") return box - img;
					if (t == "left" || t == "top") return 0.0;
					if (t.endsWith('%')) return (box - img) * t.left(t.size() - 1).toDouble() / 100;
					return LengthOr(t, ctx, 0);
				};
				m_scene->bitmaps.push_back(img);
				shape->fill.kind = Paint::Bitmap;
				shape->fill.bitmapIndex = int(m_scene->bitmaps.size()) - 1;
				shape->fill.bx = x + place(pos.value(0, "0%"), b->w, bw);
				shape->fill.by = y + place(pos.value(1, pos.value(0) == "center" ? "center" : "0%"), b->h, bh);
				shape->fill.bw = bw;
				shape->fill.bh = bh;
				if (S(e, "background-repeat", "repeat") != "no-repeat" && (bw < b->w - 0.5 || bh < b->h - 0.5))
					Diag(Diagnostic::Warning, e, "background-repeat is not supported; the image is drawn once");
				// Clip the shape to the image when it is smaller than the box.
				if (bw < b->w || bh < b->h)
					shape->path = VectorPath::Rect(std::max(x, shape->fill.bx), std::max(y, shape->fill.by),
					                               std::min(x + b->w, shape->fill.bx + bw) - std::max(x, shape->fill.bx),
					                               std::min(y + b->h, shape->fill.by + bh) - std::max(y, shape->fill.by));
			}
			else
			{
				QString warn;
				if (!ParseGradient(layer, x, y, b->w, b->h, ctx, shape->fill, warn))
				{
					if (!warn.isEmpty()) Diag(Diagnostic::Warning, e, warn.trimmed());
					continue;
				}
				if (!warn.isEmpty()) Diag(Diagnostic::Warning, e, warn.trimmed());
			}
			parent->Add(std::move(shape));
		}
	}

	// Borders: a ring when all sides share one colour, otherwise one trapezoid per side.
	if (b->bt + b->br + b->bb + b->bl > 0)
	{
		Color cols[4];
		const char* sides[4] = { "top", "right", "bottom", "left" };
		const double widths[4] = { b->bt, b->br, b->bb, b->bl };
		bool uniform = true;
		for (int k = 0; k < 4; ++k)
		{
			cols[k] = current;
			ParseColor(S(e, QString("border-%1-color").arg(sides[k]).toLatin1().constData(), "currentcolor"), cols[k], current);
			const QString st = S(e, QString("border-%1-style").arg(sides[k]).toLatin1().constData(), "none");
			if (st == "dashed" || st == "dotted" || st == "double")
				Diag(Diagnostic::Warning, e, QString("border-style %1 is drawn as solid").arg(st));
			if (widths[k] > 0 && k > 0 && widths[0] > 0 && !(cols[k] == cols[0])) uniform = false;
		}
		const bool circle = std::fabs(b->w - b->h) < 0.5 && b->bt == b->br && b->br == b->bb && b->bb == b->bl &&
		                    r[0] >= b->w / 2 - 0.5 && r[1] >= b->w / 2 - 0.5 && r[2] >= b->w / 2 - 0.5 && r[3] >= b->w / 2 - 0.5;
		if (!uniform && circle)
		{
			// Round element with per-side colours (spinners): one quarter ring per side.
			for (int k = 0; k < 4; ++k)
			{
				if (cols[k].a <= 0) continue;
				auto shape = std::make_unique<Node>();
				shape->type = Node::Shape;
				shape->path = VectorPath::ArcBand(x + b->w / 2, y + b->h / 2, b->w / 2 - b->bt, b->w / 2, -45 + 90 * k, 90);
				shape->fill.kind = Paint::Solid;
				shape->fill.color = cols[k];
				parent->Add(std::move(shape));
			}
		}
		else if (uniform)
		{
			Color col = cols[0];
			for (int k = 0; k < 4; ++k) if (widths[k] > 0) { col = cols[k]; break; }
			double ir[4] = { std::max(0.0, r[0] - std::max(b->bl, b->bt)), std::max(0.0, r[1] - std::max(b->br, b->bt)),
				              std::max(0.0, r[2] - std::max(b->br, b->bb)), std::max(0.0, r[3] - std::max(b->bl, b->bb)) };
			auto shape = std::make_unique<Node>();
			shape->type = Node::Shape;
			shape->path = outline;
			shape->path.Append(VectorPath::RoundedRect(x + b->bl, y + b->bt, b->w - b->bl - b->br, b->h - b->bt - b->bb, ir).Reversed());
			shape->fill.kind = Paint::Solid;
			shape->fill.color = col;
			parent->Add(std::move(shape));
		}
		else
		{
			const double X0 = x, Y0 = y, X1 = x + b->w, Y1 = y + b->h;
			const double ix0 = X0 + b->bl, iy0 = Y0 + b->bt, ix1 = X1 - b->br, iy1 = Y1 - b->bb;
			const QPointF quads[4][4] = { { { X0, Y0 }, { X1, Y0 }, { ix1, iy0 }, { ix0, iy0 } },
				                            { { X1, Y0 }, { X1, Y1 }, { ix1, iy1 }, { ix1, iy0 } },
				                            { { X1, Y1 }, { X0, Y1 }, { ix0, iy1 }, { ix1, iy1 } },
				                            { { X0, Y1 }, { X0, Y0 }, { ix0, iy0 }, { ix0, iy1 } } };
			for (int k = 0; k < 4; ++k)
			{
				if (widths[k] <= 0) continue;
				auto shape = std::make_unique<Node>();
				shape->type = Node::Shape;
				shape->path.MoveTo(quads[k][0].x(), quads[k][0].y());
				for (int q = 1; q < 4; ++q) shape->path.LineTo(quads[k][q].x(), quads[k][q].y());
				shape->path.LineTo(quads[k][0].x(), quads[k][0].y());
				shape->fill.kind = Paint::Solid;
				shape->fill.color = cols[k];
				parent->Add(std::move(shape));
			}
		}
	}
	if (e->tag == "img")
	{
		QImage img(QDir(m_doc.baseDir).filePath(e->Attr("src")));
		if (img.isNull())
			Diag(Diagnostic::Error, e, "Cannot load image " + e->Attr("src"));
		else
		{
			m_scene->bitmaps.push_back(img);
			auto shape = std::make_unique<Node>();
			shape->type = Node::Shape;
			const double cx = b->ContentX() - ox, cy = b->ContentY() - oy;
			shape->path = VectorPath::RoundedRect(cx, cy, b->ContentW(), b->ContentH(), r);
			shape->fill.kind = Paint::Bitmap;
			shape->fill.bitmapIndex = int(m_scene->bitmaps.size()) - 1;
			shape->fill.bx = cx; shape->fill.by = cy;
			shape->fill.bw = b->ContentW(); shape->fill.bh = b->ContentH();
			parent->Add(std::move(shape));
		}
	}
}

void Builder::PaintText(Box* b, Node* parent, double ox, double oy)
{
	if (b->text.empty()) return;
	// One text node per run of fragments that share a text-shadow.
	Node* textNode = nullptr;
	QString currentShadow;
	for (const TextFrag& t : b->text)
	{
		if (!t.font) continue;
		const QString shadow = S(t.owner, "text-shadow", "none");
		if (!textNode || shadow != currentShadow)
		{
			auto node = std::make_unique<Node>();
			node->type = Node::Text;
			currentShadow = shadow;
			Color current;
			ParseColor(S(t.owner, "color", "black"), current);
			const QList<ParsedShadow> sh = ParseShadows(shadow, Ctx(t.owner, 0), current);
			if (!sh.isEmpty())
			{
				auto g = std::make_unique<Node>();
				g->type = Node::Group;
				Filter f;
				f.kind = Filter::DropShadow;
				f.color = sh[0].color;
				f.blurX = f.blurY = sh[0].blur;
				f.distance = std::hypot(sh[0].dx, sh[0].dy);
				f.angleDeg = std::atan2(sh[0].dy, sh[0].dx) * 180 / 3.14159265358979;
				g->filters.push_back(f);
				textNode = g->Add(std::move(node));
				parent->Add(std::move(g));
			}
			else
				textNode = parent->Add(std::move(node));
		}
		GlyphRun run;
		run.font = t.font;
		run.size = t.size;
		run.color = t.color;
		run.x = t.x - ox;
		run.baseline = t.baseline - oy;
		for (QChar ch : t.text)
		{
			uint code = ch.unicode();
			if (code == 0xA0 && !t.font->HasChar(code)) code = ' ';
			if (!t.font->HasChar(code) && code != ' ')
				continue;
			run.glyphs.push_back(int(code));
			run.advances.push_back(t.font->Advance(code, t.size) + t.letterSpacing);
		}
		if (!run.glyphs.empty())
			textNode->runs.push_back(run);
	}
}

Node* Builder::MakeEditText(Box* b, Node* parent, double ox, double oy, const QString& name)
{
	const Element* e = b->el;
	// The text style may come from an inner element (e.g. <span data-part="value"><b>40</b></span>).
	const Element* styleEl = e;
	Font* f = FontFor(styleEl, true);
	auto node = std::make_unique<Node>();
	node->type = Node::EditText;
	node->name = name;
	node->font = f;
	node->fontSize = FontSizePx(styleEl);
	ParseColor(S(styleEl, "color", "black"), node->textColor);
	const QString align = S(styleEl, "text-align", "left");
	node->align = align == "right" || align == "end" ? 1 : align == "center" ? 2 : 0;
	node->text = TransformText(styleEl, e->TextContent().simplified());
	node->letterSpacing = LengthOr(S(styleEl, "letter-spacing", "0"), Ctx(styleEl, 0), 0);
	// Flash text fields have a 2 px gutter on every side.
	const double lineH = f ? LineHeightPx(styleEl, f) : node->fontSize * 1.2;
	double top = b->ContentY();
	if (!b->text.empty() && f)
		top = b->text.front().baseline - f->AscentPx(node->fontSize) - (lineH - f->AscentPx(node->fontSize) - f->DescentPx(node->fontSize)) / 2;
	double left = b->ContentX(), width = b->ContentW();
	if (!b->text.empty() && node->align == 0)
		left = std::min(left, b->text.front().x);
	// The box is sized for the HTML's initial text; runtime text is often longer ("48" -> "160"),
	// so the field grows away from its alignment edge instead of clipping.
	const double grow = node->fontSize * (node->align == 0 ? 10 : 3);
	if (node->align == 2) { left -= grow; width += 2 * grow; }
	else if (node->align == 1) { left -= grow; width += grow; }
	else width += grow;
	node->x = left - ox - 2;
	node->y = top - oy - 2 + (f ? (lineH - (f->AscentPx(node->fontSize) + f->DescentPx(node->fontSize))) / 2 : 0);
	node->boxW = std::max(width, 4.0) + 4;
	node->boxH = std::max(b->ContentH(), lineH) + 4;
	node->multiline = S(styleEl, "white-space", "normal") != "nowrap" && b->text.size() > 1;
	if (f)
		for (QChar ch : node->text) f->usedChars.insert(ch.unicode());
	if (node->letterSpacing != 0)
	{
		WidgetInfo fmt;
		fmt.kind = "textformat";
		fmt.clipPath = QString(); // completed by the caller through the path
		fmt.options["spacing"] = QString::number(node->letterSpacing);
		fmt.id = name;
		m_scene->widgets.push_back(fmt);
	}
	return parent->Add(std::move(node));
}

void Builder::PaintChildren(Box* b, Node* parent, double ox, double oy, const QString& path, WidgetCtx* w)
{
	// Painting order: in-flow then positioned, each sorted by z-index (stable).
	std::vector<Box*> order = b->children;
	auto z = [&](Box* c) {
		bool ok;
		const int v = S(c->el, "z-index", "auto").toInt(&ok);
		const bool pos = S(c->el, "position", "static") != "static";
		return ok ? v * 2 + (pos ? 1 : 0) : (pos ? 1 : 0);
	};
	std::stable_sort(order.begin(), order.end(), [&](Box* a, Box* c) { return z(a) < z(c); });
	for (Box* c : order)
		PaintBox(c, parent, ox, oy, path, w);
}

void Builder::PaintVariants(Box* b, Node* group, double ox, double oy, const QString& path, WidgetCtx* w,
                            const QList<QPair<QString, QSet<QString>>>& variants, Element* stateElement)
{
	bool first = true;
	for (const auto& v : variants)
	{
		QMap<const Element*, QSet<QString>> states;
		states.insert(stateElement, v.second);
		m_doc.ComputeStyles(b->el, states);
		auto sub = std::make_unique<Node>();
		sub->type = Node::Group;
		sub->name = v.first;
		sub->visible = first;
		Node* target = group->Add(std::move(sub));
		const bool savedVariant = w ? w->inVariant : false;
		if (w) w->inVariant = !first;
		PaintDecoration(b, target, ox, oy);
		PaintText(b, target, ox, oy);
		PaintChildren(b, target, ox, oy, path + "." + v.first, w);
		if (w) w->inVariant = savedVariant;
		first = false;
	}
	m_doc.ComputeStyles(b->el, {});
}

void Builder::PaintBox(Box* b, Node* parent, double ox, double oy, const QString& path, WidgetCtx* w)
{
	Element* e = b->el;
	if (S(e, "visibility", "visible") == "hidden")
		return;
	if (!WidgetKind(e).isEmpty() && (!w || w->box != b))
	{
		PaintWidget(b, parent, ox, oy, path);
		return;
	}
	const QString part = e->Attr("data-part");

	// Widget parts with runtime behaviour.
	if (w && (!part.isEmpty() || e->HasAttr("data-tab")) && w->box != b)
	{
		auto subGroup = [&](const QString& name, double gx, double gy, Node* into, const QString& intoPath) {
			auto g = std::make_unique<Node>();
			g->type = Node::Group;
			g->name = name;
			g->x = gx - (into == w->group ? w->box->x : ox);
			g->y = gy - (into == w->group ? w->box->y : oy);
			Q_UNUSED(intoPath);
			return into->Add(std::move(g));
		};
		const bool hoverRules = m_doc.UsesPseudo(e, "hover") || m_doc.UsesPseudo(e, "active");
		if (part == "value" && !w->inVariant)
		{
			PaintDecoration(b, parent, ox, oy);
			MakeEditText(b, parent, ox, oy, "val");
			if (!m_scene->widgets.empty() && m_scene->widgets.back().kind == "textformat" && m_scene->widgets.back().clipPath.isEmpty())
				m_scene->widgets.back().clipPath = path + ".val";
			return;
		}
		if (part == "fill" && (w->kind == "slider" || w->kind == "progress"))
		{
			// The fill is drawn at the full track length with its origin at the track start; the runtime scales it.
			Box* t = w->track ? w->track : w->box;
			const double saved[4] = { b->x, b->y, b->w, b->h };
			if (w->vertical)
			{
				const double bottom = t->ContentY() + t->ContentH();
				b->y = t->ContentY();
				b->h = t->ContentH();
				Node* g = subGroup("fill", b->x, bottom, w->group, w->path);
				PaintDecoration(b, g, b->x, bottom);
				PaintChildren(b, g, b->x, bottom, w->path + ".fill", w);
			}
			else
			{
				b->w = std::max(b->w, t->ContentX() + t->ContentW() - b->x);
				Node* g = subGroup("fill", b->x, b->y, w->group, w->path);
				PaintDecoration(b, g, b->x, b->y);
				PaintChildren(b, g, b->x, b->y, w->path + ".fill", w);
			}
			b->x = saved[0]; b->y = saved[1]; b->w = saved[2]; b->h = saved[3];
			return;
		}
		if ((part == "thumb" && w->kind == "slider") || (part == "pointer" && w->kind == "knob"))
		{
			double cx = b->x + b->w / 2, cy = b->y + b->h / 2;
			if (part == "pointer")
			{
				Box* dial = w->box;
				std::function<Box*(Box*)> findDial = [&](Box* x) -> Box* {
					if (x->el->Attr("data-part") == "dial") return x;
					for (Box* c : x->children) if (Box* r = findDial(c)) return r;
					return nullptr;
				};
				if (Box* d = findDial(w->box)) dial = d;
				cx = dial->x + dial->w / 2;
				cy = dial->y + dial->h / 2;
				w->info->options["cx"] = QString::number(cx - w->box->x);
				w->info->options["cy"] = QString::number(cy - w->box->y);
			}
			Node* g = subGroup(part, cx, cy, w->group, w->path);
			PaintDecoration(b, g, cx, cy);
			PaintText(b, g, cx, cy);
			PaintChildren(b, g, cx, cy, w->path + "." + part, w);
			return;
		}
		if (part == "pip" && w->kind == "pips")
		{
			Node* g = subGroup(QString("pip%1").arg(w->pipCount++), b->x, b->y, w->group, w->path);
			PaintDecoration(b, g, b->x, b->y);
			PaintText(b, g, b->x, b->y);
			PaintChildren(b, g, b->x, b->y, w->path, w);
			return;
		}
		if (part == "list" && w->kind == "dropdown")
		{
			Node* g = subGroup("list", b->x, b->y, w->group, w->path);
			g->visible = false;
			PaintDecoration(b, g, b->x, b->y);
			PaintText(b, g, b->x, b->y);
			PaintChildren(b, g, b->x, b->y, w->path + ".list", w);
			return;
		}
		if ((part == "option" && w->kind == "dropdown") || ((part == "dec" || part == "inc") && w->kind == "stepper") ||
		    ((part == "prev" || part == "next") && w->kind == "cycler"))
		{
			QString name = part;
			if (part == "option")
			{
				name = QString("o%1").arg(w->optionCount++);
				const QString text = e->TextContent().simplified();
				w->optionTexts << TransformText(e, text);
				w->optionValues << e->Attr("data-value", text);
			}
			auto g = std::make_unique<Node>();
			g->type = Node::Group;
			g->name = name;
			g->x = b->x - ox;
			g->y = b->y - oy;
			Node* target = parent->Add(std::move(g));
			if (hoverRules)
				PaintVariants(b, target, b->x, b->y, path + "." + name, w,
				              { { "st0", {} }, { "st1", { "hover" } }, { "st2", { "hover", "active" } } }, e);
			else
			{
				PaintDecoration(b, target, b->x, b->y);
				PaintText(b, target, b->x, b->y);
				PaintChildren(b, target, b->x, b->y, path + "." + name, w);
			}
			return;
		}
		if (e->HasAttr("data-tab") && w->kind == "tabs")
		{
			const int index = w->optionCount++;
			const QString name = QString("t%1").arg(index);
			w->optionValues << e->Attr("data-tab");
			if (e->HasAttr("checked") || e->HasAttr("data-checked"))
				w->info->options["value"] = QString::number(index);
			auto g = std::make_unique<Node>();
			g->type = Node::Group;
			g->name = name;
			g->x = b->x - ox;
			g->y = b->y - oy;
			Node* target = parent->Add(std::move(g));
			PaintVariants(b, target, b->x, b->y, path + "." + name, w,
			              { { "u0", {} }, { "u1", { "hover" } }, { "c0", { "checked" } }, { "c1", { "checked", "hover" } } }, e);
			const bool selected = e->HasAttr("checked") || e->HasAttr("data-checked");
			for (auto& v : target->children)
				v->visible = v->name == (selected ? "c0" : "u0");
			return;
		}
	}

	// Data-bound text.
	if (!e->Attr("data-bind").isEmpty() && !w)
	{
		const QString name = UniqueName(e->Attr("data-bind"));
		PaintDecoration(b, parent, ox, oy);
		MakeEditText(b, parent, ox, oy, name);
		const QString full = path.isEmpty() ? name : path + "." + name;
		if (!m_scene->widgets.empty() && m_scene->widgets.back().kind == "textformat" && m_scene->widgets.back().clipPath.isEmpty())
			m_scene->widgets.back().clipPath = full;
		WidgetInfo info;
		info.id = e->Attr("data-bind");
		info.kind = "text";
		info.clipPath = full;
		m_scene->widgets.push_back(info);
		return;
	}

	// Own group for ids, opacity, transforms, filters, blend modes, animations and start-hidden elements.
	const double opacity = S(e, "opacity", "1").toDouble();
	const QString transform = S(e, "transform", "none");
	const QString filter = S(e, "filter", "none");
	const QString blend = S(e, "mix-blend-mode", "normal");
	const QString animate = e->Attr("data-animate");
	const bool hasId = !e->Id().isEmpty() && !w;
	const bool needGroup = hasId || opacity < 0.999 || transform != "none" || filter != "none" || blend != "normal" ||
	                       m_startHidden.contains(e) || !animate.isEmpty() || e->HasAttr("data-swf-clip");
	if (!needGroup)
	{
		PaintDecoration(b, parent, ox, oy);
		PaintText(b, parent, ox, oy);
		PaintChildren(b, parent, ox, oy, path, w);
		return;
	}
	auto g = std::make_unique<Node>();
	g->type = Node::Group;
	g->name = hasId ? UniqueName(e->Id()) : UniqueName(QString("g%1").arg(++m_autoName));
	g->alpha = std::max(0.0, std::min(1.0, opacity));
	g->visible = !m_startHidden.contains(e);
	if (blend != "normal") g->blendMode = blend;

	// Transform origin (default: centre of the border box).
	double originX = b->w / 2, originY = b->h / 2;
	const QStringList to = S(e, "transform-origin", "50% 50%").split(' ', QString::SkipEmptyParts);
	auto originCoord = [&](const QString& t, double size) {
		if (t == "left" || t == "top") return 0.0;
		if (t == "right" || t == "bottom") return size;
		if (t == "center") return size / 2;
		LengthContext c = Ctx(e, size);
		return LengthOr(t, c, size / 2);
	};
	if (!to.isEmpty()) originX = originCoord(to[0], b->w);
	if (to.size() > 1) originY = originCoord(to[1], b->h);
	QString warn;
	const ParsedTransform t = ParseTransform(transform, b->w, b->h, Ctx(e, b->w), warn);
	if (!warn.isEmpty()) Diag(Diagnostic::Warning, e, warn.trimmed());
	g->x = b->x + originX + t.tx - ox;
	g->y = b->y + originY + t.ty - oy;
	g->scaleX = t.sx;
	g->scaleY = t.sy;
	g->rotationDeg = t.rotation;
	if (filter != "none")
	{
		for (const QString& f : Document::SplitTopLevel(filter, ' '))
		{
			const QString fn = f.section('(', 0, 0).toLower();
			const QString arg = f.mid(f.indexOf('(') + 1).chopped(1);
			if (fn == "blur")
			{
				Filter fl;
				fl.kind = Filter::Blur;
				fl.blurX = fl.blurY = LengthOr(arg, Ctx(e, 0), 0) * 2;
				g->filters.push_back(fl);
			}
			else if (fn == "drop-shadow")
			{
				Color current;
				ParseColor(S(e, "color", "black"), current);
				const QList<ParsedShadow> sh = ParseShadows(arg, Ctx(e, 0), current);
				if (!sh.isEmpty())
				{
					Filter fl;
					fl.kind = Filter::DropShadow;
					fl.color = sh[0].color;
					fl.blurX = fl.blurY = sh[0].blur;
					fl.distance = std::hypot(sh[0].dx, sh[0].dy);
					fl.angleDeg = std::atan2(sh[0].dy, sh[0].dx) * 180 / 3.14159265358979;
					g->filters.push_back(fl);
				}
			}
			else
				Diag(Diagnostic::Warning, e, QString("filter %1() is not supported").arg(fn));
		}
	}
	const QString fullPath = path.isEmpty() ? g->name : path + "." + g->name;
	Node* target = parent->Add(std::move(g));
	const double nox = b->x + originX, noy = b->y + originY;
	if (hasId)
	{
		m_pagePaths.insert(e->Id(), fullPath);
		WidgetInfo info;
		info.id = e->Id();
		info.kind = "element";
		info.clipPath = fullPath;
		if (!animate.isEmpty()) info.options["animate"] = animate;
		m_scene->widgets.push_back(info);
	}
	else if (!animate.isEmpty())
	{
		WidgetInfo info;
		info.id = target->name;
		info.kind = "element";
		info.clipPath = fullPath;
		info.options["animate"] = animate;
		m_scene->widgets.push_back(info);
	}
	PaintDecoration(b, target, nox, noy);
	PaintText(b, target, nox, noy);
	PaintChildren(b, target, nox, noy, fullPath, w);
}

void Builder::PaintWidget(Box* b, Node* parent, double ox, double oy, const QString& path)
{
	Element* e = b->el;
	const QString kind = WidgetKind(e);
	if (!kWidgetKinds.contains(kind))
	{
		Diag(Diagnostic::Error, e, QString("Unknown data-widget \"%1\"; supported: %2").arg(kind, QStringList(kWidgetKinds.values()).join(", ")));
		return;
	}
	const QString id = e->Id().isEmpty() ? QString("%1%2").arg(kind).arg(++m_autoName) : e->Id();
	auto gnode = std::make_unique<Node>();
	gnode->type = Node::Group;
	gnode->name = UniqueName(id);
	gnode->x = b->x - ox;
	gnode->y = b->y - oy;
	gnode->alpha = std::max(0.0, std::min(1.0, S(e, "opacity", "1").toDouble()));
	gnode->visible = !m_startHidden.contains(e);
	const QString fullPath = path.isEmpty() ? gnode->name : path + "." + gnode->name;
	Node* group = parent->Add(std::move(gnode));
	m_pagePaths.insert(id, fullPath);

	m_scene->widgets.push_back(WidgetInfo());
	const size_t infoIndex = m_scene->widgets.size() - 1;
	WidgetInfo* info = &m_scene->widgets[infoIndex];
	info->id = id;
	info->kind = kind;
	info->clipPath = fullPath;
	info->eventName = e->Attr("data-event");
	info->options["w"] = QString::number(b->w);
	info->options["h"] = QString::number(b->h);
	for (auto it = e->attrs.constBegin(); it != e->attrs.constEnd(); ++it)
		if (it.key().startsWith("data-") && it.key() != "data-widget" && it.key() != "data-event")
			info->options[it.key().mid(5)] = it.value();
	if (e->tag == "input" || e->tag == "progress" || e->tag == "meter")
	{
		for (const char* a : { "min", "max", "value", "step", "name" })
			if (e->HasAttr(a)) info->options[a] = e->Attr(a);
		if (e->HasAttr("checked")) info->options["value"] = "1";
	}
	if ((kind == "toggle" || kind == "checkbox" || kind == "radio") && !info->options.contains("value"))
		info->options["value"] = (e->HasAttr("checked") || e->HasAttr("data-checked")) ? "1" : "0";
	if (kind == "radio" && !info->options.contains("group"))
		info->options["group"] = e->Attr("name", "radio");

	WidgetCtx ctx;
	ctx.kind = kind;
	ctx.box = b;
	ctx.group = group;
	ctx.path = fullPath;
	ctx.info = info;
	ctx.vertical = info->options.value("orient") == "vertical";
	std::function<Box*(Box*, const QString&)> findPart = [&](Box* x, const QString& name) -> Box* {
		if (x != b && x->el->Attr("data-part") == name) return x;
		for (Box* c : x->children) if (Box* r = findPart(c, name)) return r;
		return nullptr;
	};
	ctx.track = findPart(b, "track");
	const double ox2 = b->x, oy2 = b->y;
	bool subtreeHover = false;
	std::function<void(Element*)> scanHover = [&](Element* x) {
		if (x->IsText()) return;
		if (m_doc.UsesPseudo(x, "hover") || m_doc.UsesPseudo(x, "active")) subtreeHover = true;
		for (auto& c : x->children) scanHover(c.get());
	};
	scanHover(e);

	const bool native = e->Attr("data-widget").isEmpty() && (e->tag == "input" || e->tag == "progress" || e->tag == "meter");
	if (kind == "button")
	{
		if (subtreeHover)
			PaintVariants(b, group, ox2, oy2, fullPath, &ctx, { { "st0", {} }, { "st1", { "hover" } }, { "st2", { "hover", "active" } } }, e);
		else
		{
			PaintDecoration(b, group, ox2, oy2);
			PaintText(b, group, ox2, oy2);
			PaintChildren(b, group, ox2, oy2, fullPath, &ctx);
		}
	}
	else if (kind == "toggle" || kind == "checkbox" || kind == "radio")
	{
		PaintVariants(b, group, ox2, oy2, fullPath, &ctx,
		              { { "u0", {} }, { "u1", { "hover" } }, { "c0", { "checked" } }, { "c1", { "checked", "hover" } } }, e);
		// Show the initial state in the preview and in the SWF before the runtime starts.
		const bool checkedAtStart = m_scene->widgets[infoIndex].options.value("value") == "1";
		for (auto& v : group->children)
			v->visible = v->name == (checkedAtStart ? "c0" : "u0");
		if (native)
		{
			// Native checkbox/radio: add a mark to the checked variants.
			Color accent{ 0, 117, 255, 1 };
			ParseColor(S(e, "accent-color", "#0075ff"), accent);
			for (auto& v : group->children)
			{
				if (!v->name.startsWith('c')) continue;
				auto mark = std::make_unique<Node>();
				mark->type = Node::Shape;
				mark->fill.kind = Paint::Solid;
				mark->fill.color = accent;
				const double w = b->w, h = b->h;
				if (kind == "radio")
					mark->path = VectorPath::Ellipse(w / 2, h / 2, w * 0.28, h * 0.28);
				else
				{
					mark->path.MoveTo(w * 0.2, h * 0.5); mark->path.LineTo(w * 0.42, h * 0.72); mark->path.LineTo(w * 0.82, h * 0.26);
					mark->path.LineTo(w * 0.72, h * 0.18); mark->path.LineTo(w * 0.42, h * 0.54); mark->path.LineTo(w * 0.3, h * 0.42);
					mark->path.LineTo(w * 0.2, h * 0.5);
				}
				v->Add(std::move(mark));
			}
		}
	}
	else if (kind == "tabs")
	{
		PaintDecoration(b, group, ox2, oy2);
		PaintText(b, group, ox2, oy2);
		PaintChildren(b, group, ox2, oy2, fullPath, &ctx);
		info = &m_scene->widgets[infoIndex];
		info->options["pages"] = ctx.optionValues.join('|');
		info->options["count"] = QString::number(ctx.optionCount);
	}
	else if (kind == "ring")
	{
		PaintDecoration(b, group, ox2, oy2);
		const double size = std::min(b->w, b->h);
		LengthContext c = Ctx(e, size);
		const double thickness = LengthOr(info->options.value("thickness", "8"), c, 8);
		const double start = info->options.value("start", "0").toDouble(), sweep = info->options.value("sweep", "360").toDouble();
		const double rOuter = size / 2 - LengthOr(info->options.value("inset", "0"), c, 0);
		Color track{ 255, 255, 255, 0.15 }, color;
		ParseColor(info->options.value("track-color", "rgba(255,255,255,0.15)"), track);
		ParseColor(info->options.value("color", S(e, "color", "white")), color, Color{ 255, 255, 255, 1 });
		if (track.a > 0)
		{
			auto shape = std::make_unique<Node>();
			shape->type = Node::Shape;
			shape->path = VectorPath::ArcBand(b->w / 2, b->h / 2, rOuter - thickness, rOuter, start, sweep);
			shape->fill.kind = Paint::Solid;
			shape->fill.color = track;
			group->Add(std::move(shape));
		}
		auto arc = std::make_unique<Node>();
		arc->type = Node::Group;
		arc->name = "arc";
		group->Add(std::move(arc));
		info = &m_scene->widgets[infoIndex];
		info->options["cx"] = QString::number(b->w / 2);
		info->options["cy"] = QString::number(b->h / 2);
		info->options["r"] = QString::number(rOuter);
		info->options["thickness"] = QString::number(thickness);
		info->options["rgb"] = ColorToHex(color);
		info->options["alpha"] = QString::number(color.a * 100);
		PaintText(b, group, ox2, oy2);
		PaintChildren(b, group, ox2, oy2, fullPath, &ctx);
	}
	else if (native && (kind == "slider" || kind == "progress"))
	{
		// Native range/progress: track, fill and (for range) a round thumb.
		Color accent{ 0, 117, 255, 1 }, trackCol{ 200, 200, 200, 1 };
		ParseColor(S(e, "accent-color", "#0075ff"), accent);
		ParseColor(S(e, "background-color", "transparent"), trackCol);
		if (trackCol.a == 0) trackCol = Color{ 200, 200, 200, 1 };
		const double th = kind == "slider" ? 4 : b->h, ty = (b->h - th) / 2;
		const double rr[4] = { th / 2, th / 2, th / 2, th / 2 };
		auto tr = std::make_unique<Node>();
		tr->type = Node::Shape;
		tr->path = VectorPath::RoundedRect(0, ty, b->w, th, rr);
		tr->fill.kind = Paint::Solid;
		tr->fill.color = trackCol;
		group->Add(std::move(tr));
		auto fg = std::make_unique<Node>();
		fg->type = Node::Group;
		fg->name = "fill";
		auto fs = std::make_unique<Node>();
		fs->type = Node::Shape;
		fs->path = VectorPath::RoundedRect(0, ty, b->w, th, rr);
		fs->fill.kind = Paint::Solid;
		fs->fill.color = accent;
		fg->Add(std::move(fs));
		group->Add(std::move(fg));
		if (kind == "slider")
		{
			auto thumb = std::make_unique<Node>();
			thumb->type = Node::Group;
			thumb->name = "thumb";
			thumb->y = b->h / 2;
			auto ts = std::make_unique<Node>();
			ts->type = Node::Shape;
			ts->path = VectorPath::Ellipse(0, 0, 8, 8);
			ts->fill.kind = Paint::Solid;
			ts->fill.color = accent;
			thumb->Add(std::move(ts));
			group->Add(std::move(thumb));
		}
		info = &m_scene->widgets[infoIndex];
		info->options["t0"] = "0";
		info->options["tlen"] = QString::number(b->w);
	}
	else
	{
		PaintDecoration(b, group, ox2, oy2);
		PaintText(b, group, ox2, oy2);
		PaintChildren(b, group, ox2, oy2, fullPath, &ctx);
		info = &m_scene->widgets[infoIndex];
		if (kind == "slider" || kind == "progress")
		{
			Box* t = ctx.track ? ctx.track : b;
			if (ctx.vertical)
			{
				info->options["t0"] = QString::number(t->ContentY() + t->ContentH() - b->y);
				info->options["tlen"] = QString::number(t->ContentH());
			}
			else
			{
				info->options["t0"] = QString::number(t->ContentX() - b->x);
				info->options["tlen"] = QString::number(t->ContentW());
			}
		}
		if (kind == "pips") info->options["count"] = QString::number(ctx.pipCount);
		if (kind == "dropdown")
		{
			info->options["options"] = ctx.optionTexts.join('|');
			info->options["values"] = ctx.optionValues.join('|');
			info->options["count"] = QString::number(ctx.optionCount);
		}
		if (kind == "knob")
		{
			if (!info->options.contains("cx"))
			{
				info->options["cx"] = QString::number(b->w / 2);
				info->options["cy"] = QString::number(b->h / 2);
			}
		}
	}
}

// ================================================================================================= build

bool Builder::Build(Scene& scene)
{
	m_scene = &scene;
	Element* body = m_doc.Body();
	if (!body)
	{
		Diag(Diagnostic::Error, nullptr, "The HTML has no <body>");
		return false;
	}
	Element* html = body->parent && body->parent->tag == "html" ? body->parent : body;
	QString stage = body->Attr("data-swf-stage", html->Attr("data-swf-stage"));
	if (stage.isEmpty())
	{
		Diag(Diagnostic::Info, body, "No data-swf-stage on <body>; using 1920x1080");
		stage = "1920x1080";
	}
	const QStringList wh = stage.toLower().split('x');
	scene.width = wh.value(0).toDouble() > 0 ? wh[0].toDouble() : 1920;
	scene.height = wh.value(1).toDouble() > 0 ? wh[1].toDouble() : 1080;
	scene.fps = body->Attr("data-swf-fps", "30").toDouble();
	if (scene.fps <= 0) scene.fps = 30;
	if (body->HasAttr("data-swf-name")) scene.name = Sanitize(body->Attr("data-swf-name"));
	for (const QString& ev : body->Attr("data-swf-events").split(QRegularExpression("[,\\s]+"), QString::SkipEmptyParts))
		scene.extraEvents << ev;

	for (const FontFace& f : m_doc.fontFaces)
		m_fonts.AddFace(f.family, f.bold, f.italic, f.src);

	m_doc.ComputeStyles(m_doc.Root(), {});

	// Tab pages are laid out even when hidden in the browser, so they can be shown at runtime.
	std::function<void(Element*)> scan = [&](Element* el) {
		if (el->IsText()) return;
		if (el->HasAttr("data-tab"))
		{
			if (Element* page = m_doc.FindById(el->Attr("data-tab")))
			{
				m_forceDisplay.insert(page);
				const bool selected = el->HasAttr("checked") || el->HasAttr("data-checked");
				if (!selected) m_startHidden.insert(page);
				else m_startHidden.remove(page);
			}
			else
				Diag(Diagnostic::Error, el, "data-tab points to a missing id: " + el->Attr("data-tab"));
		}
		if (el->HasAttr("data-swf-hidden")) m_startHidden.insert(el);
		for (auto& c : el->children) scan(c.get());
	};
	scan(m_doc.Root());

	// Initial containing block: the stage.
	Box* icb = NewBox(nullptr);
	icb->w = scene.width;
	icb->h = scene.height;
	icb->positioned = true;
	Box* root = LayoutBlock(html, 0, 0, scene.width, scene.height, false, icb);
	{
		auto list = std::move(icb->deferredAbsolute);
		for (auto& item : list)
			LayoutAbsolute(icb, item.first, item.second);
		// Absolute boxes whose DOM parent had no box were attached to the stage box.
		for (Box* c : icb->children)
			if (std::find(root->children.begin(), root->children.end(), c) == root->children.end())
				root->children.push_back(c);
	}

	// Canvas background: html, else body (CSS propagation).
	Color canvas{ 0, 0, 0, 0 };
	if (!ParseColor(S(html, "background-color", "transparent"), canvas) || canvas.a == 0)
		ParseColor(S(body, "background-color", "transparent"), canvas);
	if (canvas.a > 0)
	{
		auto shape = std::make_unique<Node>();
		shape->type = Node::Shape;
		shape->path = VectorPath::Rect(0, 0, scene.width, scene.height);
		shape->fill.kind = Paint::Solid;
		shape->fill.color = canvas;
		scene.root.Add(std::move(shape));
		html->style["background-color"] = "transparent";
		body->style["background-color"] = "transparent";
		scene.background = Color{ canvas.r, canvas.g, canvas.b, 1 };
	}
	PaintBox(root, &scene.root, 0, 0, QString(), nullptr);

	// Resolve tab pages to clip paths.
	for (WidgetInfo& w : scene.widgets)
		if (w.kind == "tabs")
		{
			QStringList paths;
			for (const QString& id : w.options.value("pages").split('|'))
				paths << m_pagePaths.value(id);
			w.options["pagePaths"] = paths.join('|');
		}

	for (int i = 0; i < m_doc.scripts.size(); ++i)
		scene.userScripts << m_doc.scripts[i];
	bool ok = true;
	for (const Diagnostic& d : m_diags)
		if (d.level == Diagnostic::Error) ok = false;
	return ok;
}

} // namespace HtmlToSwf
