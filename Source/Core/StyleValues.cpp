#include "StyleValues.h"
#include "Document.h"

#include <QHash>
#include <cmath>

namespace HtmlToSwf
{

namespace
{
const double kPi = 3.14159265358979323846;

const QHash<QString, quint32>& NamedColors()
{
	static const QHash<QString, quint32> c = {
		{ "black", 0x000000 }, { "white", 0xffffff }, { "red", 0xff0000 }, { "green", 0x008000 }, { "blue", 0x0000ff },
		{ "yellow", 0xffff00 }, { "cyan", 0x00ffff }, { "aqua", 0x00ffff }, { "magenta", 0xff00ff }, { "fuchsia", 0xff00ff },
		{ "gray", 0x808080 }, { "grey", 0x808080 }, { "silver", 0xc0c0c0 }, { "maroon", 0x800000 }, { "olive", 0x808000 },
		{ "lime", 0x00ff00 }, { "navy", 0x000080 }, { "purple", 0x800080 }, { "teal", 0x008080 }, { "orange", 0xffa500 },
		{ "gold", 0xffd700 }, { "pink", 0xffc0cb }, { "hotpink", 0xff69b4 }, { "crimson", 0xdc143c }, { "tomato", 0xff6347 },
		{ "coral", 0xff7f50 }, { "salmon", 0xfa8072 }, { "orchid", 0xda70d6 }, { "violet", 0xee82ee }, { "indigo", 0x4b0082 },
		{ "skyblue", 0x87ceeb }, { "steelblue", 0x4682b4 }, { "royalblue", 0x4169e1 }, { "dodgerblue", 0x1e90ff },
		{ "deepskyblue", 0x00bfff }, { "turquoise", 0x40e0d0 }, { "seagreen", 0x2e8b57 }, { "limegreen", 0x32cd32 },
		{ "forestgreen", 0x228b22 }, { "chartreuse", 0x7fff00 }, { "khaki", 0xf0e68c }, { "beige", 0xf5f5dc },
		{ "ivory", 0xfffff0 }, { "wheat", 0xf5deb3 }, { "tan", 0xd2b48c }, { "chocolate", 0xd2691e }, { "brown", 0xa52a2a },
		{ "sienna", 0xa0522d }, { "darkgray", 0xa9a9a9 }, { "darkgrey", 0xa9a9a9 }, { "lightgray", 0xd3d3d3 },
		{ "lightgrey", 0xd3d3d3 }, { "dimgray", 0x696969 }, { "gainsboro", 0xdcdcdc }, { "whitesmoke", 0xf5f5f5 },
		{ "slategray", 0x708090 }, { "darkslategray", 0x2f4f4f }, { "midnightblue", 0x191970 }, { "darkred", 0x8b0000 },
		{ "darkgreen", 0x006400 }, { "darkblue", 0x00008b }, { "darkorange", 0xff8c00 }, { "lightblue", 0xadd8e6 },
		{ "lightgreen", 0x90ee90 }, { "lavender", 0xe6e6fa }, { "plum", 0xdda0dd }, { "mintcream", 0xf5fffa },
		{ "rebeccapurple", 0x663399 }, { "goldenrod", 0xdaa520 }, { "firebrick", 0xb22222 }, { "slateblue", 0x6a5acd } };
	return c;
}

double Channel(const QString& t, double scale)
{
	if (t.endsWith('%')) return t.left(t.size() - 1).toDouble() / 100.0 * scale;
	return t.toDouble();
}

double HueToRgb(double p, double q, double t)
{
	if (t < 0) t += 1;
	if (t > 1) t -= 1;
	if (t < 1.0 / 6) return p + (q - p) * 6 * t;
	if (t < 0.5) return q;
	if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
	return p;
}

// calc() evaluator over lengths.
class CalcParser
{
public:
	CalcParser(const QString& s, const LengthContext& c) : m_s(s), m_c(c) {}
	bool Eval(double& out)
	{
		m_ok = true;
		out = Sum();
		Skip();
		return m_ok && m_p >= m_s.size();
	}

private:
	void Skip() { while (m_p < m_s.size() && m_s[m_p].isSpace()) ++m_p; }
	double Sum()
	{
		double v = Product();
		for (;;)
		{
			Skip();
			if (m_p < m_s.size() && (m_s[m_p] == '+' || m_s[m_p] == '-'))
			{
				const QChar op = m_s[m_p++];
				const double r = Product();
				v = op == '+' ? v + r : v - r;
			}
			else
				return v;
		}
	}
	double Product()
	{
		double v = Atom();
		for (;;)
		{
			Skip();
			if (m_p < m_s.size() && (m_s[m_p] == '*' || m_s[m_p] == '/'))
			{
				const QChar op = m_s[m_p++];
				const double r = Atom();
				v = op == '*' ? v * r : (r != 0 ? v / r : 0);
			}
			else
				return v;
		}
	}
	double Atom()
	{
		Skip();
		if (m_p < m_s.size() && m_s[m_p] == '(')
		{
			++m_p;
			const double v = Sum();
			Skip();
			if (m_p < m_s.size() && m_s[m_p] == ')') ++m_p;
			return v;
		}
		if (m_s.mid(m_p, 5) == "calc(")
		{
			m_p += 4;
			return Atom();
		}
		int st = m_p;
		if (m_p < m_s.size() && (m_s[m_p] == '-' || m_s[m_p] == '+')) ++m_p;
		while (m_p < m_s.size() && (m_s[m_p].isDigit() || m_s[m_p] == '.')) ++m_p;
		const double num = m_s.mid(st, m_p - st).toDouble(&m_numOk);
		if (!m_numOk) { m_ok = false; return 0; }
		st = m_p;
		while (m_p < m_s.size() && (m_s[m_p].isLetter() || m_s[m_p] == '%')) ++m_p;
		const QString unit = m_s.mid(st, m_p - st).toLower();
		if (unit.isEmpty() || unit == "px") return num;
		if (unit == "%") return num / 100.0 * m_c.percentBase;
		if (unit == "em") return num * m_c.fontSize;
		if (unit == "rem") return num * m_c.rootFontSize;
		if (unit == "vw") return num / 100.0 * m_c.stageW;
		if (unit == "vh") return num / 100.0 * m_c.stageH;
		if (unit == "vmin") return num / 100.0 * std::min(m_c.stageW, m_c.stageH);
		if (unit == "vmax") return num / 100.0 * std::max(m_c.stageW, m_c.stageH);
		if (unit == "pt") return num * 4.0 / 3.0;
		if (unit == "deg") return num;
		m_ok = false;
		return 0;
	}
	QString m_s;
	const LengthContext& m_c;
	int m_p = 0;
	bool m_ok = true, m_numOk = true;
};

double AngleDeg(const QString& t, bool& ok)
{
	ok = true;
	if (t.endsWith("deg")) return t.left(t.size() - 3).toDouble();
	if (t.endsWith("grad")) return t.left(t.size() - 4).toDouble() * 0.9;
	if (t.endsWith("rad")) return t.left(t.size() - 3).toDouble() * 180 / kPi;
	if (t.endsWith("turn")) return t.left(t.size() - 4).toDouble() * 360;
	ok = false;
	return 0;
}
} // namespace

bool ParseColor(const QString& valueIn, Color& out, const Color& current)
{
	const QString v = valueIn.trimmed().toLower();
	if (v.isEmpty()) return false;
	if (v == "transparent") { out = Color{ 0, 0, 0, 0 }; return true; }
	if (v == "currentcolor") { out = current; return true; }
	if (v.startsWith('#'))
	{
		QString h = v.mid(1);
		if (h.size() == 3 || h.size() == 4)
		{
			QString e;
			for (QChar c : h) { e += c; e += c; }
			h = e;
		}
		bool ok = false;
		const quint32 rgb = h.left(6).toUInt(&ok, 16);
		if (!ok || (h.size() != 6 && h.size() != 8)) return false;
		out.r = (rgb >> 16) & 0xFF; out.g = (rgb >> 8) & 0xFF; out.b = rgb & 0xFF;
		out.a = h.size() == 8 ? h.mid(6, 2).toUInt(nullptr, 16) / 255.0 : 1.0;
		return true;
	}
	const int open = v.indexOf('(');
	if (open > 0 && v.endsWith(')'))
	{
		const QString fn = v.left(open);
		QString inner = v.mid(open + 1, v.size() - open - 2);
		inner.replace(',', ' ').replace('/', " / ");
		QStringList parts = inner.split(' ', QString::SkipEmptyParts);
		double alpha = 1.0;
		const int slash = parts.indexOf("/");
		if (slash >= 0)
		{
			alpha = Channel(parts.value(slash + 1, "1"), 1.0);
			parts = parts.mid(0, slash);
		}
		else if (parts.size() == 4)
		{
			alpha = Channel(parts[3], 1.0);
			parts.removeLast();
		}
		if (parts.size() != 3) return false;
		if (fn == "rgb" || fn == "rgba")
		{
			out.r = int(std::lround(std::max(0.0, std::min(255.0, Channel(parts[0], 255)))));
			out.g = int(std::lround(std::max(0.0, std::min(255.0, Channel(parts[1], 255)))));
			out.b = int(std::lround(std::max(0.0, std::min(255.0, Channel(parts[2], 255)))));
			out.a = std::max(0.0, std::min(1.0, alpha));
			return true;
		}
		if (fn == "hsl" || fn == "hsla")
		{
			bool ok;
			double hue = AngleDeg(parts[0], ok);
			if (!ok) hue = parts[0].toDouble();
			const double s = Channel(parts[1], 1.0), l = Channel(parts[2], 1.0);
			const double h = std::fmod(std::fmod(hue, 360) + 360, 360) / 360.0;
			double r, g, b;
			if (s == 0) r = g = b = l;
			else
			{
				const double q = l < 0.5 ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
				r = HueToRgb(p, q, h + 1.0 / 3); g = HueToRgb(p, q, h); b = HueToRgb(p, q, h - 1.0 / 3);
			}
			out = Color{ int(std::lround(r * 255)), int(std::lround(g * 255)), int(std::lround(b * 255)), std::max(0.0, std::min(1.0, alpha)) };
			return true;
		}
		return false;
	}
	if (NamedColors().contains(v))
	{
		const quint32 rgb = NamedColors().value(v);
		out = Color{ int((rgb >> 16) & 0xFF), int((rgb >> 8) & 0xFF), int(rgb & 0xFF), 1.0 };
		return true;
	}
	return false;
}

bool ParseLength(const QString& valueIn, const LengthContext& ctx, double& out)
{
	const QString v = valueIn.trimmed().toLower();
	if (v.isEmpty() || v == "auto" || v == "none" || v == "normal") return false;
	if (v == "thin") { out = 1; return true; }
	if (v == "medium") { out = 3; return true; }
	if (v == "thick") { out = 5; return true; }
	CalcParser p(v, ctx);
	return p.Eval(out);
}

double LengthOr(const QString& value, const LengthContext& ctx, double fallback)
{
	double v;
	return ParseLength(value, ctx, v) ? v : fallback;
}

QList<ParsedShadow> ParseShadows(const QString& value, const LengthContext& ctx, const Color& current)
{
	QList<ParsedShadow> list;
	if (value.trimmed().isEmpty() || value.trimmed() == "none") return list;
	for (const QString& layer : Document::SplitTopLevel(value, ','))
	{
		ParsedShadow s;
		s.color = Color{ current.r, current.g, current.b, current.a };
		QList<double> lengths;
		for (const QString& t : Document::SplitTopLevel(layer, ' '))
		{
			double l;
			if (t == "inset") s.inset = true;
			else if (ParseLength(t, ctx, l)) lengths << l;
			else ParseColor(t, s.color, current);
		}
		s.dx = lengths.value(0); s.dy = lengths.value(1); s.blur = lengths.value(2); s.spread = lengths.value(3);
		list << s;
	}
	return list;
}

bool ParseGradient(const QString& valueIn, double x, double y, double w, double h, const LengthContext& ctxIn, Paint& paint, QString& warning)
{
	QString value = valueIn.trimmed();
	const int open = value.indexOf('(');
	if (open < 0 || !value.endsWith(')')) return false;
	QString fn = value.left(open).toLower();
	if (fn.startsWith("repeating-"))
	{
		warning += "repeating gradients are drawn once (no repetition)\n";
		fn = fn.mid(10);
	}
	if (fn != "linear-gradient" && fn != "radial-gradient")
	{
		if (fn.contains("gradient")) warning += fn + " is not supported\n";
		return false;
	}
	QStringList args = Document::SplitTopLevel(value.mid(open + 1, value.size() - open - 2), ',');
	if (args.isEmpty()) return false;

	LengthContext ctx = ctxIn;
	double length = 0;
	if (fn == "linear-gradient")
	{
		double angle = 180;
		const QString first = args[0].trimmed().toLower();
		bool ok;
		const double a = AngleDeg(first, ok);
		if (ok) { angle = a; args.removeFirst(); }
		else if (first.startsWith("to "))
		{
			const bool top = first.contains("top"), bottom = first.contains("bottom"), left = first.contains("left"), right = first.contains("right");
			const double dx = right ? 1 : left ? -1 : 0, dy = bottom ? 1 : top ? -1 : 0;
			// Corners point to the corner of the box, as CSS specifies.
			angle = std::atan2(dx * (dy != 0 ? h : 1), -dy * (dx != 0 ? w : 1)) * 180 / kPi;
			args.removeFirst();
		}
		const double r = angle * kPi / 180;
		const double sx = std::sin(r), sy = -std::cos(r);
		length = std::fabs(w * sx) + std::fabs(h * sy);
		const double cx = x + w / 2, cy = y + h / 2;
		paint.kind = Paint::Linear;
		paint.x0 = cx - sx * length / 2; paint.y0 = cy - sy * length / 2;
		paint.x1 = cx + sx * length / 2; paint.y1 = cy + sy * length / 2;
	}
	else
	{
		QString first = args[0].trimmed().toLower();
		Color probe;
		const bool firstIsStop = ParseColor(Document::SplitTopLevel(first, ' ').value(0), probe);
		double cx = x + w / 2, cy = y + h / 2;
		bool circle = false;
		double rx = 0, ry = 0;
		QString sizeKey = "farthest-corner";
		if (!firstIsStop)
		{
			args.removeFirst();
			const int at = first.indexOf("at ");
			QString shape = at >= 0 ? first.left(at) : first;
			if (at >= 0)
			{
				const QStringList pos = first.mid(at + 3).split(' ', QString::SkipEmptyParts);
				auto coord = [&](const QString& t, bool horiz) {
					if (t == "left" || t == "top") return horiz ? x : y;
					if (t == "right" || t == "bottom") return horiz ? x + w : y + h;
					if (t == "center") return horiz ? x + w / 2 : y + h / 2;
					LengthContext c = ctx;
					c.percentBase = horiz ? w : h;
					return (horiz ? x : y) + LengthOr(t, c, horiz ? w / 2 : h / 2);
				};
				if (pos.size() >= 1) cx = coord(pos[0], pos[0] != "top" && pos[0] != "bottom");
				if (pos.size() >= 2) cy = coord(pos[1], false);
				if (pos.size() == 1 && (pos[0] == "top" || pos[0] == "bottom")) { cy = coord(pos[0], false); cx = x + w / 2; }
			}
			for (const QString& t : shape.split(' ', QString::SkipEmptyParts))
			{
				double l;
				if (t == "circle") circle = true;
				else if (t == "ellipse") circle = false;
				else if (t.startsWith("closest") || t.startsWith("farthest")) sizeKey = t;
				else if (ParseLength(t, ctx, l)) { if (rx == 0) rx = l; else ry = l; }
			}
		}
		if (rx == 0)
		{
			const double dl = cx - x, dr = x + w - cx, dt = cy - y, db = y + h - cy;
			const bool closest = sizeKey.startsWith("closest");
			const double hx = closest ? std::min(dl, dr) : std::max(dl, dr), hy = closest ? std::min(dt, db) : std::max(dt, db);
			if (circle)
				rx = ry = sizeKey.endsWith("side") ? (closest ? std::min(hx, hy) : std::max(hx, hy)) : std::hypot(hx, hy);
			else if (sizeKey.endsWith("side"))
			{
				rx = hx; ry = hy;
			}
			else
			{
				rx = hx * std::sqrt(2.0); ry = hy * std::sqrt(2.0);
			}
		}
		else if (ry == 0)
			ry = rx;
		paint.kind = Paint::Radial;
		paint.x0 = cx; paint.y0 = cy; paint.x1 = rx; paint.y1 = ry;
		length = rx;
	}

	// Colour stops, with positions distributed like CSS when omitted.
	struct S { Color c; double pos; bool has; };
	QList<S> stops;
	ctx.percentBase = length;
	for (const QString& arg : args)
	{
		const QStringList t = Document::SplitTopLevel(arg, ' ');
		S s{ Color{}, 0, false };
		if (t.isEmpty() || !ParseColor(t[0], s.c))
		{
			// A bare position is a colour hint; it is approximated by ignoring it.
			continue;
		}
		double l;
		if (t.size() > 1 && ParseLength(t[1], ctx, l)) { s.pos = length > 0 ? l / length : 0; s.has = true; }
		stops << s;
		if (t.size() > 2 && ParseLength(t[2], ctx, l)) { S s2 = s; s2.pos = length > 0 ? l / length : 0; stops << s2; }
	}
	if (stops.isEmpty()) return false;
	if (!stops.first().has) { stops.first().pos = 0; stops.first().has = true; }
	if (!stops.last().has) { stops.last().pos = 1; stops.last().has = true; }
	for (int i = 1; i < stops.size(); ++i)
	{
		if (stops[i].has) { stops[i].pos = std::max(stops[i].pos, stops[i - 1].pos); continue; }
		int j = i;
		while (!stops[j].has) ++j;
		for (int k = i; k < j; ++k)
			stops[k].pos = stops[i - 1].pos + (stops[j].pos - stops[i - 1].pos) * (k - i + 1) / double(j - i + 1);
		for (int k = i; k < j; ++k) stops[k].has = true;
	}
	paint.stops.clear();
	for (const S& s : stops)
		paint.stops.push_back({ std::max(0.0, std::min(1.0, s.pos)), s.c });
	if (paint.stops.size() > 15)
		warning += "gradients are limited to 15 colour stops in SWF\n";
	return true;
}

ParsedTransform ParseTransform(const QString& value, double w, double h, const LengthContext& ctxIn, QString& warning)
{
	ParsedTransform t;
	if (value.trimmed().isEmpty() || value.trimmed() == "none") return t;
	LengthContext cx = ctxIn, cy = ctxIn;
	cx.percentBase = w;
	cy.percentBase = h;
	QString v = value;
	int i = 0;
	while (i < v.size())
	{
		const int open = v.indexOf('(', i);
		if (open < 0) break;
		const int close = v.indexOf(')', open);
		const QString fn = v.mid(i, open - i).trimmed().toLower();
		QStringList a = v.mid(open + 1, close - open - 1).split(',', QString::SkipEmptyParts);
		if (a.size() == 1) a = a[0].split(' ', QString::SkipEmptyParts);
		for (QString& s : a) s = s.trimmed();
		bool ok;
		if (fn == "translate") { t.tx += LengthOr(a.value(0), cx, 0); t.ty += LengthOr(a.value(1, "0"), cy, 0); }
		else if (fn == "translatex") t.tx += LengthOr(a.value(0), cx, 0);
		else if (fn == "translatey") t.ty += LengthOr(a.value(0), cy, 0);
		else if (fn == "scale") { const double s = a.value(0).toDouble(); t.sx *= s; t.sy *= a.size() > 1 ? a[1].toDouble() : s; }
		else if (fn == "scalex") t.sx *= a.value(0).toDouble();
		else if (fn == "scaley") t.sy *= a.value(0).toDouble();
		else if (fn == "rotate" || fn == "rotatez") t.rotation += AngleDeg(a.value(0), ok);
		else warning += QString("transform %1() is not supported\n").arg(fn);
		i = close + 1;
	}
	return t;
}

QString ColorToHex(const Color& c)
{
	return QString("0x%1%2%3").arg(c.r, 2, 16, QChar('0')).arg(c.g, 2, 16, QChar('0')).arg(c.b, 2, 16, QChar('0'));
}

} // namespace HtmlToSwf
