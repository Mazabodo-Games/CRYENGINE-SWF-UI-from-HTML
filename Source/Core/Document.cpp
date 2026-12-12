#include "Document.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <functional>

namespace HtmlToSwf
{

namespace
{
const QSet<QString> kVoid = { "area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr" };
const QSet<QString> kInherited = { "color", "font-family", "font-size", "font-style", "font-weight", "letter-spacing", "line-height",
	                                 "text-align", "text-transform", "visibility", "white-space", "text-shadow", "cursor", "word-spacing" };

QString DecodeEntities(const QString& s)
{
	if (!s.contains('&'))
		return s;
	static const QMap<QString, QString> named = { { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" },
		{ "nbsp", QString(QChar(0xA0)) }, { "copy", QString(QChar(0xA9)) }, { "reg", QString(QChar(0xAE)) }, { "hellip", QString(QChar(0x2026)) },
		{ "middot", QString(QChar(0xB7)) }, { "bull", QString(QChar(0x2022)) }, { "mdash", QString(QChar(0x2014)) }, { "ndash", QString(QChar(0x2013)) },
		{ "times", QString(QChar(0xD7)) }, { "larr", QString(QChar(0x2190)) }, { "rarr", QString(QChar(0x2192)) }, { "uarr", QString(QChar(0x2191)) },
		{ "darr", QString(QChar(0x2193)) }, { "laquo", QString(QChar(0xAB)) }, { "raquo", QString(QChar(0xBB)) }, { "deg", QString(QChar(0xB0)) },
		{ "lsaquo", QString(QChar(0x2039)) }, { "rsaquo", QString(QChar(0x203A)) }, { "minus", QString(QChar(0x2212)) }, { "plusmn", QString(QChar(0xB1)) },
		{ "divide", QString(QChar(0xF7)) }, { "lsquo", QString(QChar(0x2018)) }, { "rsquo", QString(QChar(0x2019)) }, { "ldquo", QString(QChar(0x201C)) },
		{ "rdquo", QString(QChar(0x201D)) }, { "trade", QString(QChar(0x2122)) }, { "euro", QString(QChar(0x20AC)) }, { "pound", QString(QChar(0xA3)) },
		{ "yen", QString(QChar(0xA5)) }, { "cent", QString(QChar(0xA2)) }, { "sect", QString(QChar(0xA7)) }, { "para", QString(QChar(0xB6)) },
		{ "check", QString(QChar(0x2713)) }, { "cross", QString(QChar(0x2717)) }, { "hearts", QString(QChar(0x2665)) }, { "star", QString(QChar(0x2606)) },
		{ "starf", QString(QChar(0x2605)) }, { "infin", QString(QChar(0x221E)) }, { "frac12", QString(QChar(0xBD)) }, { "frac14", QString(QChar(0xBC)) },
		{ "frac34", QString(QChar(0xBE)) }, { "sup2", QString(QChar(0xB2)) }, { "sup3", QString(QChar(0xB3)) }, { "micro", QString(QChar(0xB5)) },
		{ "ensp", QString(QChar(0x2002)) }, { "emsp", QString(QChar(0x2003)) }, { "thinsp", QString(QChar(0x2009)) }, { "harr", QString(QChar(0x2194)) } };
	QString out;
	for (int i = 0; i < s.size(); ++i)
	{
		if (s[i] == '&')
		{
			const int semi = s.indexOf(';', i);
			if (semi > i && semi - i < 12)
			{
				const QString ent = s.mid(i + 1, semi - i - 1);
				if (ent.startsWith('#'))
				{
					const bool hex = ent.startsWith("#x") || ent.startsWith("#X");
					const uint code = hex ? ent.mid(2).toUInt(nullptr, 16) : ent.mid(1).toUInt();
					out += QString::fromUcs4(&code, 1);
					i = semi;
					continue;
				}
				if (named.contains(ent))
				{
					out += named.value(ent);
					i = semi;
					continue;
				}
			}
		}
		out += s[i];
	}
	return out;
}

QString DefaultDisplay(const QString& tag)
{
	static const QSet<QString> block = { "html", "body", "div", "p", "h1", "h2", "h3", "h4", "h5", "h6", "ul", "ol", "li", "section", "header",
		                                   "footer", "nav", "main", "aside", "article", "form", "fieldset", "figure", "hr", "dl", "dd", "dt", "table", "tr" };
	static const QSet<QString> none = { "head", "title", "meta", "link", "style", "script", "template", "base", "option", "datalist" };
	static const QSet<QString> inlineBlock = { "button", "input", "select", "img", "progress", "meter", "textarea", "td", "th" };
	if (block.contains(tag)) return "block";
	if (none.contains(tag)) return "none";
	if (inlineBlock.contains(tag)) return "inline-block";
	return "inline";
}

void UserAgentStyle(const QString& tag, QMap<QString, QString>& s)
{
	s["display"] = DefaultDisplay(tag);
	static const QMap<QString, QString> headings = { { "h1", "2em" }, { "h2", "1.5em" }, { "h3", "1.17em" }, { "h4", "1em" }, { "h5", "0.83em" }, { "h6", "0.67em" } };
	if (headings.contains(tag))
	{
		s["font-size"] = headings.value(tag);
		s["font-weight"] = "bold";
		s["margin-top"] = s["margin-bottom"] = "0.67em";
	}
	if (tag == "p")
		s["margin-top"] = s["margin-bottom"] = "1em";
	if (tag == "body")
		s["margin-top"] = s["margin-right"] = s["margin-bottom"] = s["margin-left"] = "8px";
	if (tag == "b" || tag == "strong")
		s["font-weight"] = "bold";
	if (tag == "i" || tag == "em")
		s["font-style"] = "italic";
	if (tag == "button" || tag == "select")
	{
		s["padding-top"] = s["padding-bottom"] = "1px";
		s["padding-left"] = s["padding-right"] = "6px";
		s["background-color"] = "#efefef";
		for (const char* side : { "top", "right", "bottom", "left" })
		{
			s[QString("border-%1-width").arg(side)] = "1px";
			s[QString("border-%1-style").arg(side)] = "solid";
			s[QString("border-%1-color").arg(side)] = "#767676";
		}
		s["font-size"] = "13.33px";
		s["color"] = "black";
		s["text-align"] = "center";
	}
}
} // namespace

// ------------------------------------------------------------------------------------------------- Element

QString Element::TextContent() const
{
	if (IsText())
		return text;
	QString out;
	for (const auto& c : children)
		out += c->TextContent();
	return out;
}

int Element::IndexInParent() const
{
	if (!parent) return 0;
	int i = 0;
	for (const auto& c : parent->children)
	{
		if (c.get() == this) return i;
		if (!c->IsText()) ++i;
	}
	return i;
}

int Element::ElementCount() const
{
	if (!parent) return 1;
	int n = 0;
	for (const auto& c : parent->children)
		if (!c->IsText()) ++n;
	return n;
}

// ------------------------------------------------------------------------------------------------- HTML

bool Document::Parse(const QString& html, const QString& base)
{
	baseDir = base;
	m_root = std::make_unique<Element>();
	m_root->tag = "#document";
	Element* cur = m_root.get();
	int i = 0, line = 1;
	const int n = html.size();
	auto advanceLines = [&](int from, int to) { for (int k = from; k < to && k < n; ++k) if (html[k] == '\n') ++line; };

	while (i < n)
	{
		if (html[i] == '<')
		{
			if (html.mid(i, 4) == "<!--")
			{
				const int end = html.indexOf("-->", i + 4);
				const int stop = end < 0 ? n : end + 3;
				advanceLines(i, stop);
				i = stop;
				continue;
			}
			if (i + 1 < n && (html[i + 1] == '!' || html[i + 1] == '?'))
			{
				const int end = html.indexOf('>', i);
				const int stop = end < 0 ? n : end + 1;
				advanceLines(i, stop);
				i = stop;
				continue;
			}
			if (i + 1 < n && html[i + 1] == '/')
			{
				const int end = html.indexOf('>', i);
				const QString name = html.mid(i + 2, (end < 0 ? n : end) - i - 2).trimmed().toLower();
				advanceLines(i, end < 0 ? n : end + 1);
				i = end < 0 ? n : end + 1;
				for (Element* e = cur; e && e != m_root.get(); e = e->parent)
					if (e->tag == name)
					{
						cur = e->parent;
						break;
					}
				continue;
			}
			// Opening tag.
			int j = i + 1;
			while (j < n && !html[j].isSpace() && html[j] != '>' && html[j] != '/') ++j;
			const QString tag = html.mid(i + 1, j - i - 1).toLower();
			if (tag.isEmpty())
			{
				// A lone '<' is text.
				auto t = std::make_unique<Element>();
				t->tag = "#text";
				t->text = "<";
				t->parent = cur;
				cur->children.push_back(std::move(t));
				++i;
				continue;
			}
			auto e = std::make_unique<Element>();
			e->tag = tag;
			e->line = line;
			bool selfClosing = false;
			while (j < n && html[j] != '>')
			{
				if (html[j] == '\n') ++line;
				if (html[j].isSpace()) { ++j; continue; }
				if (html[j] == '/') { selfClosing = true; ++j; continue; }
				int k = j;
				while (k < n && !html[k].isSpace() && html[k] != '=' && html[k] != '>' && html[k] != '/') ++k;
				const QString name = html.mid(j, k - j).toLower();
				QString value;
				j = k;
				while (j < n && html[j].isSpace()) ++j;
				if (j < n && html[j] == '=')
				{
					++j;
					while (j < n && html[j].isSpace()) ++j;
					if (j < n && (html[j] == '"' || html[j] == '\''))
					{
						const QChar q = html[j];
						const int end = html.indexOf(q, j + 1);
						value = html.mid(j + 1, (end < 0 ? n : end) - j - 1);
						advanceLines(j, end < 0 ? n : end);
						j = end < 0 ? n : end + 1;
					}
					else
					{
						k = j;
						while (k < n && !html[k].isSpace() && html[k] != '>') ++k;
						value = html.mid(j, k - j);
						j = k;
					}
				}
				if (!name.isEmpty())
					e->attrs.insert(name, DecodeEntities(value));
			}
			i = j + 1;
			e->classes = e->attrs.value("class").split(' ', QString::SkipEmptyParts);

			// Implicitly closed elements.
			if ((tag == "p" || tag == "li" || tag == "option") && cur->tag == tag)
				cur = cur->parent;

			if (tag == "style" || tag == "script")
			{
				const QString close = "</" + tag;
				int end = html.indexOf(close, i, Qt::CaseInsensitive);
				if (end < 0) end = n;
				const QString content = html.mid(i, end - i);
				const int contentLine = line;
				advanceLines(i, end);
				const int gt = html.indexOf('>', end);
				i = gt < 0 ? n : gt + 1;
				if (tag == "style")
					ParseCss(content, contentLine);
				else
				{
					const QString type = e->attrs.value("type").toLower();
					if (type == "text/x-swf" || type == "text/x-swf-script")
					{
						QString src = content;
						if (e->attrs.contains("src"))
						{
							QFile f(QDir(baseDir).filePath(e->attrs.value("src")));
							if (f.open(QIODevice::ReadOnly)) src = QString::fromUtf8(f.readAll());
							else diagnostics.push_back({ Diagnostic::Error, contentLine, "Cannot read script " + e->attrs.value("src") });
						}
						scripts << src;
						scriptLines << contentLine;
					}
					else
						diagnostics.push_back({ Diagnostic::Warning, contentLine,
							"<script> without type=\"text/x-swf\" is ignored (browser JavaScript does not run in Flash)" });
				}
				continue;
			}
			if (tag == "link" && e->attrs.value("rel").toLower() == "stylesheet")
			{
				QFile f(QDir(baseDir).filePath(e->attrs.value("href")));
				if (f.open(QIODevice::ReadOnly))
					ParseCss(QString::fromUtf8(f.readAll()), 1);
				else
					diagnostics.push_back({ Diagnostic::Error, e->line, "Cannot read stylesheet " + e->attrs.value("href") });
			}
			e->parent = cur;
			Element* raw = e.get();
			cur->children.push_back(std::move(e));
			if (!selfClosing && !kVoid.contains(tag))
				cur = raw;
		}
		else
		{
			int j = html.indexOf('<', i);
			if (j < 0) j = n;
			const QString text = html.mid(i, j - i);
			advanceLines(i, j);
			if (!text.isEmpty())
			{
				auto t = std::make_unique<Element>();
				t->tag = "#text";
				t->text = DecodeEntities(text);
				t->parent = cur;
				t->line = line;
				cur->children.push_back(std::move(t));
			}
			i = j;
		}
	}
	return Body() != nullptr;
}

Element* Document::Body() const
{
	std::function<Element*(Element*)> find = [&](Element* e) -> Element* {
		if (e->tag == "body") return e;
		for (auto& c : e->children)
			if (Element* r = find(c.get())) return r;
		return nullptr;
	};
	return m_root ? find(m_root.get()) : nullptr;
}

Element* Document::FindById(const QString& id) const
{
	std::function<Element*(Element*)> find = [&](Element* e) -> Element* {
		if (!e->IsText() && e->Id() == id) return e;
		for (auto& c : e->children)
			if (Element* r = find(c.get())) return r;
		return nullptr;
	};
	return m_root ? find(m_root.get()) : nullptr;
}

// ------------------------------------------------------------------------------------------------- CSS

QStringList Document::SplitTopLevel(const QString& value, QChar sep)
{
	QStringList parts;
	int depth = 0;
	QChar quote;
	QString cur;
	for (QChar c : value)
	{
		if (!quote.isNull())
		{
			cur += c;
			if (c == quote) quote = QChar();
			continue;
		}
		if (c == '"' || c == '\'') { quote = c; cur += c; continue; }
		if (c == '(') ++depth;
		if (c == ')') --depth;
		if (depth == 0 && (sep == ' ' ? c.isSpace() : c == sep))
		{
			if (!cur.trimmed().isEmpty() || sep != ' ')
				parts << cur.trimmed();
			cur.clear();
			continue;
		}
		cur += c;
	}
	if (!cur.trimmed().isEmpty())
		parts << cur.trimmed();
	return parts;
}

void Document::ParseCss(const QString& cssIn, int lineOffset)
{
	// Strip comments, keeping line breaks for line numbers.
	QString css;
	for (int i = 0; i < cssIn.size(); ++i)
	{
		if (cssIn[i] == '/' && i + 1 < cssIn.size() && cssIn[i + 1] == '*')
		{
			const int end = cssIn.indexOf("*/", i + 2);
			const int stop = end < 0 ? cssIn.size() : end + 2;
			for (int k = i; k < stop; ++k)
				if (cssIn[k] == '\n') css += '\n';
			i = stop - 1;
			continue;
		}
		css += cssIn[i];
	}

	int i = 0;
	const int n = css.size();
	auto lineAt = [&](int pos) { return lineOffset + css.left(pos).count('\n'); };
	auto blockEnd = [&](int open) {
		int depth = 0;
		for (int k = open; k < n; ++k)
		{
			if (css[k] == '{') ++depth;
			else if (css[k] == '}' && --depth == 0) return k;
		}
		return n;
	};
	while (i < n)
	{
		const int open = css.indexOf('{', i);
		if (open < 0) break;
		const QString prelude = css.mid(i, open - i).trimmed();
		const int close = blockEnd(open);
		const QString body = css.mid(open + 1, close - open - 1);
		const int line = lineAt(open);
		i = close + 1;

		if (prelude.startsWith('@'))
		{
			const QString at = prelude.section(' ', 0, 0).toLower();
			if (at == "@font-face")
			{
				FontFace face;
				for (const QString& d : SplitTopLevel(body, ';'))
				{
					const int colon = d.indexOf(':');
					if (colon < 0) continue;
					const QString p = d.left(colon).trimmed().toLower(), v = d.mid(colon + 1).trimmed();
					if (p == "font-family") face.family = QString(v).remove('"').remove('\'').trimmed();
					else if (p == "font-weight") face.bold = v == "bold" || v.toInt() >= 600;
					else if (p == "font-style") face.italic = v.contains("italic") || v.contains("oblique");
					else if (p == "src")
					{
						QRegularExpressionMatch m = QRegularExpression("url\\(\\s*['\"]?([^'\")]+)['\"]?\\s*\\)").match(v);
						if (m.hasMatch()) face.src = QDir(baseDir).filePath(m.captured(1));
					}
				}
				if (!face.family.isEmpty() && !face.src.isEmpty())
					fontFaces << face;
				else
					diagnostics.push_back({ Diagnostic::Warning, line, "@font-face needs font-family and src: url(file.ttf)" });
			}
			else if (at == "@media" || at == "@supports")
			{
				diagnostics.push_back({ Diagnostic::Warning, line, at + " is ignored: the SWF has one fixed stage size (data-swf-stage)" });
			}
			else if (at == "@keyframes" || at == "@-webkit-keyframes")
				diagnostics.push_back({ Diagnostic::Warning, line, "@keyframes is ignored; animate with data-animate or a text/x-swf script" });
			continue;
		}

		Rule rule;
		rule.order = m_rules.size();
		rule.line = line;
		for (const QString& selText : prelude.split(',', QString::SkipEmptyParts))
		{
			Selector sel;
			QString s = selText.trimmed();
			s.replace(">", " > ");
			const QStringList tokens = s.split(' ', QString::SkipEmptyParts);
			QChar comb = ' ';
			for (const QString& tok : tokens)
			{
				if (tok == ">") { comb = '>'; continue; }
				if (tok == "+" || tok == "~") { sel.unsupported = true; continue; }
				SimpleSelector ss;
				ss.combinator = comb;
				comb = ' ';
				int k = 0;
				auto readName = [&]() {
					int st = k;
					while (k < tok.size() && (tok[k].isLetterOrNumber() || tok[k] == '-' || tok[k] == '_')) ++k;
					return tok.mid(st, k - st);
				};
				while (k < tok.size())
				{
					const QChar c = tok[k];
					if (c == '*') { ++k; }
					else if (c == '#') { ++k; ss.id = readName(); sel.specificity += 100; }
					else if (c == '.') { ++k; ss.classes << readName(); sel.specificity += 10; }
					else if (c == '[')
					{
						const int end = tok.indexOf(']', k);
						const QString inner = tok.mid(k + 1, end - k - 1);
						const int eq = inner.indexOf('=');
						if (eq < 0) ss.attrs.append({ inner.trimmed().toLower(), QString() });
						else ss.attrs.append({ inner.left(eq).trimmed().toLower(), QString(inner.mid(eq + 1)).remove('"').remove('\'').trimmed() });
						sel.specificity += 10;
						k = end < 0 ? tok.size() : end + 1;
					}
					else if (c == ':')
					{
						++k;
						if (k < tok.size() && tok[k] == ':') { sel.unsupported = true; ++k; readName(); continue; }
						QString p = readName().toLower();
						if (k < tok.size() && tok[k] == '(')
						{
							const int end = tok.indexOf(')', k);
							p += tok.mid(k, end - k + 1);
							k = end + 1;
						}
						static const QSet<QString> known = { "hover", "active", "checked", "first-child", "last-child", "disabled", "focus", "root" };
						if (!known.contains(p) && !p.startsWith("nth-child"))
							sel.unsupported = true;
						if (p == "focus") p = "hover"; // no keyboard focus model: treat focus like hover
						ss.pseudo << p;
						sel.specificity += 10;
					}
					else if (c.isLetter()) { ss.tag = readName().toLower(); sel.specificity += 1; }
					else ++k;
				}
				sel.parts << ss;
			}
			if (sel.unsupported)
				diagnostics.push_back({ Diagnostic::Warning, line, QString("Selector '%1' is not supported (pseudo-elements, + and ~ combinators)").arg(selText.trimmed()) });
			else
				rule.selectors << sel;
		}
		for (const QString& d : SplitTopLevel(body, ';'))
		{
			const int colon = d.indexOf(':');
			if (colon < 0) continue;
			Declaration decl;
			decl.property = d.left(colon).trimmed().toLower();
			decl.value = d.mid(colon + 1).trimmed();
			if (decl.value.endsWith("!important"))
			{
				decl.important = true;
				decl.value = decl.value.left(decl.value.size() - 10).trimmed();
			}
			rule.declarations << decl;
		}
		if (!rule.selectors.isEmpty())
			m_rules << rule;
	}
}

bool Document::MatchSimple(const SimpleSelector& s, const Element* e, const QMap<const Element*, QSet<QString>>& states, bool ignoreStates) const
{
	if (e->IsText() || e->tag == "#document") return false;
	if (!s.tag.isEmpty() && s.tag != e->tag) return false;
	if (!s.id.isEmpty() && s.id != e->Id()) return false;
	for (const QString& c : s.classes)
		if (!e->classes.contains(c)) return false;
	for (const auto& a : s.attrs)
	{
		if (!e->attrs.contains(a.first)) return false;
		if (!a.second.isEmpty() && e->attrs.value(a.first) != a.second) return false;
	}
	for (const QString& p : s.pseudo)
	{
		if (p == "hover" || p == "active" || p == "checked")
		{
			if (ignoreStates) continue;
			bool on = states.value(e).contains(p);
			// HTML default state: checked attribute / selected tab, only when no state was given for this element.
			if (p == "checked" && !states.contains(e))
				on = e->attrs.contains("checked") || e->attrs.contains("data-checked");
			if (!on) return false;
		}
		else if (p == "disabled") { if (!e->attrs.contains("disabled")) return false; }
		else if (p == "first-child") { if (e->IndexInParent() != 0) return false; }
		else if (p == "last-child") { if (e->IndexInParent() != e->ElementCount() - 1) return false; }
		else if (p == "root") { if (e->tag != "html") return false; }
		else if (p.startsWith("nth-child"))
		{
			const QString arg = p.mid(10, p.size() - 11).trimmed();
			const int idx = e->IndexInParent() + 1;
			if (arg == "odd") { if (idx % 2 != 1) return false; }
			else if (arg == "even") { if (idx % 2 != 0) return false; }
			else if (arg.contains('n'))
			{
				const int a = arg.section('n', 0, 0).isEmpty() ? 1 : arg.section('n', 0, 0) == "-" ? -1 : arg.section('n', 0, 0).toInt();
				const int b = arg.section('n', 1).remove('+').trimmed().toInt();
				bool ok = false;
				for (int k = 0; k <= idx && !ok; ++k) ok = a * k + b == idx;
				if (!ok) return false;
			}
			else if (arg.toInt() != idx) return false;
		}
	}
	return true;
}

bool Document::Matches(const Selector& sel, const Element* e, const QMap<const Element*, QSet<QString>>& states, bool ignoreStates) const
{
	std::function<bool(int, const Element*)> match = [&](int idx, const Element* el) -> bool {
		if (!MatchSimple(sel.parts[idx], el, states, ignoreStates)) return false;
		if (idx == 0) return true;
		if (sel.parts[idx].combinator == '>')
			return el->parent && match(idx - 1, el->parent);
		for (const Element* p = el->parent; p; p = p->parent)
			if (match(idx - 1, p)) return true;
		return false;
	};
	return match(sel.parts.size() - 1, e);
}

bool Document::UsesPseudo(const Element* e, const QString& pseudo) const
{
	const QMap<const Element*, QSet<QString>> none;
	for (const Rule& r : m_rules)
		for (const Selector& s : r.selectors)
			for (const SimpleSelector& part : s.parts)
				if (part.pseudo.contains(pseudo) && MatchSimple(part, e, none, true))
					return true;
	return false;
}

void Document::ExpandShorthand(const QString& prop, const QString& value, QMap<QString, QString>& out)
{
	static const char* sides[] = { "top", "right", "bottom", "left" };
	auto four = [&](const QString& prefix, const QString& suffix) {
		QStringList v = SplitTopLevel(value, ' ');
		if (v.isEmpty()) return;
		while (v.size() < 4)
		{
			if (v.size() == 1) v << v[0];
			else if (v.size() == 2) v << v[0];
			else v << v[1];
		}
		for (int k = 0; k < 4; ++k)
			out[prefix + sides[k] + suffix] = v[k];
	};
	if (prop == "margin" || prop == "padding") { four(prop + "-", ""); return; }
	if (prop == "inset") { four("", ""); return; }
	if (prop == "border-width") { four("border-", "-width"); return; }
	if (prop == "border-color") { four("border-", "-color"); return; }
	if (prop == "border-style") { four("border-", "-style"); return; }
	if (prop == "border" || prop == "border-top" || prop == "border-right" || prop == "border-bottom" || prop == "border-left")
	{
		QString width = "medium", style = "none", color = "currentcolor";
		for (const QString& t : SplitTopLevel(value, ' '))
		{
			static const QSet<QString> styles = { "none", "solid", "dashed", "dotted", "double", "groove", "ridge", "inset", "outset", "hidden" };
			if (styles.contains(t.toLower())) style = t.toLower();
			else if (t[0].isDigit() || t[0] == '.' || t == "thin" || t == "medium" || t == "thick") width = t;
			else color = t;
		}
		if (value.trimmed() == "0" || value.trimmed() == "none") { width = "0"; style = "none"; }
		for (int k = 0; k < 4; ++k)
		{
			const QString side = sides[k];
			if (prop != "border" && prop != "border-" + side) continue;
			out["border-" + side + "-width"] = width;
			out["border-" + side + "-style"] = style;
			out["border-" + side + "-color"] = color;
		}
		return;
	}
	if (prop == "border-radius")
	{
		QStringList v = SplitTopLevel(value.section('/', 0, 0), ' ');
		if (v.isEmpty()) return;
		while (v.size() < 4)
		{
			if (v.size() == 1) v << v[0];
			else if (v.size() == 2) v << v[0];
			else v << v[1];
		}
		out["border-top-left-radius"] = v[0];
		out["border-top-right-radius"] = v[1];
		out["border-bottom-right-radius"] = v[2];
		out["border-bottom-left-radius"] = v[3];
		return;
	}
	if (prop == "background")
	{
		// Layers: the last layer may carry the colour.
		const QStringList layers = SplitTopLevel(value, ',');
		QStringList images;
		QString color;
		for (const QString& layer : layers)
		{
			QString img;
			for (const QString& t : SplitTopLevel(layer, ' '))
			{
				if (t.contains("gradient(") || t.startsWith("url(")) img = t;
				else if (t.startsWith('#') || t.startsWith("rgb") || t.startsWith("hsl") || t.startsWith("var(") ||
				         (t[0].isLetter() && !QSet<QString>{ "no-repeat", "repeat", "center", "cover", "contain", "top", "left", "right", "bottom", "fixed", "scroll" }.contains(t)))
					color = t;
			}
			if (!img.isEmpty()) images << img;
		}
		out["background-image"] = images.isEmpty() ? "none" : images.join(", ");
		out["background-color"] = color.isEmpty() ? "transparent" : color;
		return;
	}
	if (prop == "gap") { QStringList v = SplitTopLevel(value, ' '); out["row-gap"] = v.value(0); out["column-gap"] = v.value(1, v.value(0)); return; }
	if (prop == "flex")
	{
		const QStringList v = SplitTopLevel(value, ' ');
		if (value == "none") { out["flex-grow"] = "0"; out["flex-shrink"] = "0"; out["flex-basis"] = "auto"; return; }
		if (value == "auto") { out["flex-grow"] = "1"; out["flex-shrink"] = "1"; out["flex-basis"] = "auto"; return; }
		out["flex-grow"] = v.value(0, "0");
		out["flex-shrink"] = v.value(1, "1");
		out["flex-basis"] = v.value(2, v.size() == 1 ? "0%" : "auto");
		return;
	}
	if (prop == "flex-flow")
	{
		for (const QString& t : SplitTopLevel(value, ' '))
			out[t.contains("wrap") ? "flex-wrap" : "flex-direction"] = t;
		return;
	}
	if (prop == "font")
	{
		// [style] [weight] size[/line-height] family
		const QStringList v = SplitTopLevel(value, ' ');
		for (int k = 0; k < v.size(); ++k)
		{
			const QString t = v[k];
			if (t == "italic" || t == "oblique") out["font-style"] = "italic";
			else if (t == "bold" || t == "bolder" || (t.size() == 3 && t.toInt() >= 100)) out["font-weight"] = t;
			else if (t[0].isDigit() || t[0] == '.')
			{
				out["font-size"] = t.section('/', 0, 0);
				if (t.contains('/')) out["line-height"] = t.section('/', 1);
				out["font-family"] = v.mid(k + 1).join(' ');
				break;
			}
		}
		return;
	}
	out[prop] = value;
}

QString Document::ResolveVars(const QString& value, const QMap<QString, QString>& style, int depth) const
{
	if (!value.contains("var(") || depth > 8)
		return value;
	QString out;
	int i = 0;
	while (i < value.size())
	{
		const int v = value.indexOf("var(", i);
		if (v < 0) { out += value.mid(i); break; }
		out += value.mid(i, v - i);
		int depthP = 0, k = v + 3;
		for (; k < value.size(); ++k)
		{
			if (value[k] == '(') ++depthP;
			else if (value[k] == ')' && --depthP == 0) break;
		}
		const QString inner = value.mid(v + 4, k - v - 4);
		const int comma = inner.indexOf(',');
		const QString name = (comma < 0 ? inner : inner.left(comma)).trimmed();
		const QString fallback = comma < 0 ? QString() : inner.mid(comma + 1).trimmed();
		const QString resolved = style.contains(name) ? style.value(name) : fallback;
		out += ResolveVars(resolved, style, depth + 1);
		i = k + 1;
	}
	return out;
}

void Document::ComputeOne(Element* e, const QMap<const Element*, QSet<QString>>& states)
{
	QMap<QString, QString> s;
	const QMap<QString, QString> parent = e->parent ? e->parent->style : QMap<QString, QString>();
	for (auto it = parent.constBegin(); it != parent.constEnd(); ++it)
		if (kInherited.contains(it.key()) || it.key().startsWith("--"))
			s.insert(it.key(), it.value());
	if (!s.contains("font-size")) s["font-size"] = "16px";
	if (!s.contains("color")) s["color"] = "black";
	if (!s.contains("font-family")) s["font-family"] = "serif";
	UserAgentStyle(e->tag, s);

	struct Match { int important, spec, order; const Declaration* d; };
	std::vector<Match> matched;
	for (const Rule& r : m_rules)
	{
		int best = -1;
		for (const Selector& sel : r.selectors)
			if (Matches(sel, e, states, false))
				best = std::max(best, sel.specificity);
		if (best < 0) continue;
		for (const Declaration& d : r.declarations)
			matched.push_back({ d.important ? 1 : 0, best, r.order, &d });
	}
	std::vector<Declaration> inlineDecls;
	for (const QString& d : SplitTopLevel(e->attrs.value("style"), ';'))
	{
		const int colon = d.indexOf(':');
		if (colon < 0) continue;
		Declaration decl;
		decl.property = d.left(colon).trimmed().toLower();
		decl.value = d.mid(colon + 1).trimmed();
		decl.important = decl.value.endsWith("!important");
		if (decl.important) decl.value = decl.value.left(decl.value.size() - 10).trimmed();
		inlineDecls.push_back(decl);
	}
	for (const Declaration& d : inlineDecls)
		matched.push_back({ d.important ? 1 : 0, 1000000, 0, &d });
	std::stable_sort(matched.begin(), matched.end(), [](const Match& a, const Match& b) {
		if (a.important != b.important) return a.important < b.important;
		if (a.spec != b.spec) return a.spec < b.spec;
		return a.order < b.order;
	});
	for (const Match& m : matched)
	{
		if (m.d->value == "inherit")
		{
			QMap<QString, QString> tmp;
			ExpandShorthand(m.d->property, "x", tmp);
			for (const QString& k : tmp.keys())
				if (parent.contains(k)) s[k] = parent.value(k);
			continue;
		}
		if (m.d->property.startsWith("--"))
			s[m.d->property] = m.d->value;
		else
			ExpandShorthand(m.d->property, m.d->value, s);
	}
	// Custom properties first (they may reference each other), then everything else.
	for (auto it = s.begin(); it != s.end(); ++it)
		if (it.key().startsWith("--"))
			it.value() = ResolveVars(it.value(), s);
	QMap<QString, QString> resolved;
	for (auto it = s.constBegin(); it != s.constEnd(); ++it)
	{
		const QString v = ResolveVars(it.value(), s);
		if (v.contains("var("))
			continue;
		// Shorthands written through var() expand after resolution.
		if (it.value().contains("var(") && (it.key() == "background" || it.key() == "border" || it.key() == "margin" || it.key() == "padding"))
			ExpandShorthand(it.key(), v, resolved);
		else
			resolved.insert(it.key(), v);
	}
	e->style = resolved;
}

void Document::ComputeStyles(Element* subtree, const QMap<const Element*, QSet<QString>>& states)
{
	if (subtree->IsText())
		return;
	if (subtree->tag != "#document")
		ComputeOne(subtree, states);
	for (auto& c : subtree->children)
		ComputeStyles(c.get(), states);
}

} // namespace HtmlToSwf
