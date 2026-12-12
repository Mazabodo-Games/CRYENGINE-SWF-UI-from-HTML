#include "Converter.h"

#include "Builder.h"
#include "Font.h"
#include "ScriptCompiler.h"
#include "SwfWriter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <functional>

// The runtime lives in a resource of this static library: it must be registered explicitly,
// because the linker drops the unreferenced resource initialiser.
static void InitRuntimeResource() { Q_INIT_RESOURCE(HtmlToSwf); }

namespace HtmlToSwf
{

namespace
{
QString JsString(const QString& s)
{
	QString out = "\"";
	for (QChar c : s)
	{
		if (c == '"' || c == '\\') out += '\\';
		if (c == '\n') { out += "\\n"; continue; }
		out += c;
	}
	return out + "\"";
}

QString XmlEscape(QString s)
{
	return s.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;");
}

QString SanitizeName(const QString& s)
{
	QString out;
	for (QChar c : s)
		out += (c.isLetterOrNumber() || c == '_') ? c : QChar('_');
	if (out.isEmpty() || out[0].isDigit()) out.prepend("Ui");
	return out;
}

// --------------------------------------------------------------------------------------------- preview

QPainterPath ToQt(const VectorPath& p)
{
	QPainterPath q;
	q.setFillRule(Qt::OddEvenFill);
	for (const PathSegment& s : p.segments)
	{
		if (s.type == PathSegment::Move) q.moveTo(s.x, s.y);
		else if (s.type == PathSegment::Line) q.lineTo(s.x, s.y);
		else q.quadTo(s.cx, s.cy, s.x, s.y);
	}
	return q;
}

QColor ToQt(const Color& c) { return QColor(c.r, c.g, c.b, int(std::lround(c.a * 255))); }

QBrush BrushFor(const Paint& p, const Scene& scene)
{
	if (p.kind == Paint::Solid) return QBrush(ToQt(p.color));
	if (p.kind == Paint::Linear)
	{
		QLinearGradient g(p.x0, p.y0, p.x1, p.y1);
		for (const GradientStop& s : p.stops) g.setColorAt(s.position, ToQt(s.color));
		return QBrush(g);
	}
	if (p.kind == Paint::Radial)
	{
		QRadialGradient g(0, 0, 1);
		for (const GradientStop& s : p.stops) g.setColorAt(s.position, ToQt(s.color));
		QBrush b(g);
		QTransform t;
		t.translate(p.x0, p.y0);
		t.scale(std::max(0.001, p.x1), std::max(0.001, p.y1));
		b.setTransform(t);
		return b;
	}
	if (p.kind == Paint::Bitmap && p.bitmapIndex >= 0 && p.bitmapIndex < int(scene.bitmaps.size()))
	{
		const QImage& img = scene.bitmaps[p.bitmapIndex];
		QBrush b(img);
		QTransform t;
		t.translate(p.bx, p.by);
		t.scale(p.bw / std::max(1, img.width()), p.bh / std::max(1, img.height()));
		b.setTransform(t);
		return b;
	}
	return QBrush();
}

void DrawGlyphs(QPainter& g, const Font* f, double size, double x, double baseline, const QString& text, const std::vector<double>* advances,
                const std::vector<int>* codes, const QColor& color)
{
	if (!f) return;
	const double k = size / 1024.0;
	double pen = x;
	const int n = codes ? int(codes->size()) : text.size();
	for (int i = 0; i < n; ++i)
	{
		const uint code = codes ? uint((*codes)[i]) : text[i].unicode();
		QPainterPath glyph = ToQt(f->GlyphPath(code, 1024));
		glyph.setFillRule(Qt::WindingFill);
		QTransform t;
		t.translate(pen, baseline);
		t.scale(k, k);
		g.fillPath(t.map(glyph), color);
		pen += advances ? (*advances)[i] : f->Advance(code, size);
	}
}

void DrawNode(QPainter& g, const Node& n, const Scene& scene)
{
	if (!n.visible) return;
	g.save();
	g.translate(n.x, n.y);
	if (n.rotationDeg != 0) g.rotate(n.rotationDeg);
	if (n.scaleX != 1 || n.scaleY != 1) g.scale(n.scaleX, n.scaleY);
	g.setOpacity(g.opacity() * n.alpha);
	if (n.type == Node::Shape)
	{
		QPainterPath p = ToQt(n.path);
		g.fillPath(p, BrushFor(n.fill, scene));
	}
	else if (n.type == Node::Text)
	{
		for (const GlyphRun& r : n.runs)
			DrawGlyphs(g, r.font, r.size, r.x, r.baseline, QString(), &r.advances, &r.glyphs, ToQt(r.color));
	}
	else if (n.type == Node::EditText && n.font)
	{
		const Font* f = n.font;
		const double gutter = 2;
		double w = 0;
		for (QChar c : n.text) w += f->Advance(c.unicode(), n.fontSize) + n.letterSpacing;
		double x = gutter;
		if (n.align == 2) x = (n.boxW - w) / 2;
		else if (n.align == 1) x = n.boxW - gutter - w;
		std::vector<double> adv;
		for (QChar c : n.text) adv.push_back(f->Advance(c.unicode(), n.fontSize) + n.letterSpacing);
		DrawGlyphs(g, f, n.fontSize, x, gutter + f->AscentPx(n.fontSize), n.text, &adv, nullptr, ToQt(n.textColor));
	}
	double blur = 0;
	for (const Filter& f : n.filters)
		if (f.kind == Filter::Blur) blur = std::max(blur, std::max(f.blurX, f.blurY));
	if (blur > 1 && g.device())
	{
		// Approximate the SWF blur filter: draw the children into a layer, shrink and enlarge it smoothly.
		const QSize size(g.device()->width(), g.device()->height());
		QImage layer(size, QImage::Format_ARGB32_Premultiplied);
		layer.fill(Qt::transparent);
		{
			QPainter lg(&layer);
			lg.setRenderHint(QPainter::Antialiasing);
			lg.setTransform(g.transform());
			for (const auto& c : n.children)
				DrawNode(lg, *c, scene);
		}
		const double k = std::max(1.0, blur / 2);
		QImage small = layer.scaled(std::max(1, int(size.width() / k)), std::max(1, int(size.height() / k)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		layer = small.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		g.save();
		g.resetTransform();
		g.drawImage(0, 0, layer);
		g.restore();
	}
	else
		for (const auto& c : n.children)
			DrawNode(g, *c, scene);
	g.restore();
}

QImage RenderPreview(const Scene& scene)
{
	QImage img(int(std::ceil(scene.width)), int(std::ceil(scene.height)), QImage::Format_ARGB32_Premultiplied);
	// Checkerboard under transparent areas, like an editor canvas.
	img.fill(Qt::transparent);
	QPainter g(&img);
	for (int y = 0; y < img.height(); y += 16)
		for (int x = 0; x < img.width(); x += 16)
			g.fillRect(x, y, 16, 16, ((x / 16 + y / 16) % 2) ? QColor(58, 58, 58) : QColor(46, 46, 46));
	g.setRenderHint(QPainter::Antialiasing);
	DrawNode(g, scene.root, scene);
	return img;
}

void CollectHidden(const Node& n, const QString& path, QStringList& out)
{
	for (const auto& c : n.children)
	{
		if (c->name.isEmpty())
		{
			// Anonymous nodes are not addressable; their children cannot be named either.
			continue;
		}
		const QString p = path.isEmpty() ? c->name : path + "." + c->name;
		if (!c->visible) out << p;
		CollectHidden(*c, p, out);
	}
}
} // namespace

QString Converter::RuntimeSource()
{
	InitRuntimeResource();
	QFile f(":/Runtime/UiKit.js");
	if (f.open(QIODevice::ReadOnly))
		return QString::fromUtf8(f.readAll());
	return QString();
}

QJsonObject ConvertResult::ToJson() const
{
	QJsonObject o;
	o["ok"] = ok;
	o["name"] = name;
	o["width"] = width;
	o["height"] = height;
	o["swfBytes"] = swf.size();
	QJsonArray diags;
	for (const Diagnostic& d : diagnostics)
	{
		QJsonObject j;
		j["level"] = d.level == Diagnostic::Error ? "error" : d.level == Diagnostic::Warning ? "warning" : "info";
		j["line"] = d.line;
		j["message"] = d.message;
		diags.append(j);
	}
	o["diagnostics"] = diags;
	QJsonArray ws;
	for (const WidgetInfo& w : widgets)
	{
		QJsonObject j;
		j["id"] = w.id;
		j["kind"] = w.kind;
		j["clip"] = w.clipPath;
		if (!w.eventName.isEmpty()) j["event"] = w.eventName;
		QJsonObject opts;
		for (auto it = w.options.constBegin(); it != w.options.constEnd(); ++it) opts[it.key()] = it.value();
		j["options"] = opts;
		ws.append(j);
	}
	o["widgets"] = ws;
	QJsonArray fs;
	for (const EngineFunction& f : functions)
	{
		QJsonObject j;
		j["name"] = f.name;
		j["params"] = QJsonArray::fromStringList(f.params);
		fs.append(j);
	}
	o["functions"] = fs;
	QJsonArray es;
	for (const EngineEvent& e : events)
	{
		QJsonObject j;
		j["name"] = e.name;
		j["params"] = QJsonArray::fromStringList(e.params);
		es.append(j);
	}
	o["events"] = es;
	o["fonts"] = QJsonArray::fromStringList(fonts);
	if (!initScript.isEmpty()) o["initScript"] = initScript;
	return o;
}

ConvertResult Converter::ConvertFile(const QString& htmlPath, const ConvertOptions& options)
{
	QFile f(htmlPath);
	if (!f.open(QIODevice::ReadOnly))
	{
		ConvertResult r;
		r.diagnostics.push_back({ Diagnostic::Error, 0, "Cannot read " + htmlPath });
		return r;
	}
	const QFileInfo info(htmlPath);
	return ConvertString(QString::fromUtf8(f.readAll()), info.absolutePath(), info.completeBaseName(), options);
}

ConvertResult Converter::ConvertString(const QString& html, const QString& baseDir, const QString& fallbackName, const ConvertOptions& options)
{
	ConvertResult r;
	Document doc;
	if (!doc.Parse(html, baseDir))
	{
		r.diagnostics = doc.diagnostics;
		r.diagnostics.push_back({ Diagnostic::Error, 0, "The HTML has no <body>" });
		return r;
	}
	r.diagnostics = doc.diagnostics;

	FontResolver fonts;
	Scene scene;
	Builder builder(doc, fonts, r.diagnostics);
	builder.Build(scene);
	if (!options.name.isEmpty()) scene.name = SanitizeName(options.name);
	else if (scene.name == "HtmlUi") scene.name = SanitizeName(fallbackName);
	r.name = scene.name;
	r.width = scene.width;
	r.height = scene.height;

	// Script: runtime, generated registration, user scripts, start.
	ScriptCompiler compiler;
	QByteArray actions;
	ScriptError err;
	const QString runtime = RuntimeSource();
	if (runtime.isEmpty())
		r.diagnostics.push_back({ Diagnostic::Error, 0, "Widget runtime missing from the executable" });
	else if (!compiler.Compile(runtime, "UiKit.js", actions, err))
		r.diagnostics.push_back({ Diagnostic::Error, err.line, "UiKit.js: " + err.message });

	QString init = QString("_root.UiKit_Name = %1;\n").arg(JsString(scene.name));
	QStringList hidden;
	CollectHidden(scene.root, QString(), hidden);
	for (const QString& h : hidden) init += QString("UiKit_Hide(%1);\n").arg(JsString(h));
	QSet<QString> widgetEvents;
	for (const WidgetInfo& w : scene.widgets)
	{
		if (w.kind == "textformat")
		{
			if (!w.clipPath.isEmpty())
				init += QString("UiKit_Spacing(%1, %2);\n").arg(JsString(w.clipPath), w.options.value("spacing"));
			continue;
		}
		r.widgets.push_back(w);
		QStringList fields;
		fields << QString("\"id\": %1").arg(JsString(w.id)) << QString("\"kind\": %1").arg(JsString(w.kind))
		       << QString("\"path\": %1").arg(JsString(w.clipPath));
		if (!w.eventName.isEmpty())
		{
			fields << QString("\"event\": %1").arg(JsString(w.eventName));
			widgetEvents.insert(w.eventName);
		}
		for (auto it = w.options.constBegin(); it != w.options.constEnd(); ++it)
			if (it.key() != "id" && it.key() != "kind" && it.key() != "path" && it.key() != "event")
				fields << QString("%1: %2").arg(JsString(it.key()), JsString(it.value()));
		init += "UiKit_Register({ " + fields.join(", ") + " });\n";
	}
	r.initScript = init;
	if (!compiler.Compile(init, "generated init", actions, err))
		r.diagnostics.push_back({ Diagnostic::Error, err.line, "generated init: " + err.message });
	QList<EngineFunction> userFunctions;
	for (int i = 0; i < scene.userScripts.size(); ++i)
	{
		const QString& src = scene.userScripts[i];
		const int line = i < doc.scriptLines.size() ? doc.scriptLines[i] : 0;
		// "export function Name(a, b)" exposes Name to the engine; the keyword is removed before compiling.
		QRegularExpression ex("\\bexport\\s+function\\s+([A-Za-z_$][\\w$]*)\\s*\\(([^)]*)\\)");
		auto it = ex.globalMatch(src);
		while (it.hasNext())
		{
			const auto m = it.next();
			EngineFunction fn;
			fn.name = m.captured(1);
			for (const QString& p : m.captured(2).split(',', QString::SkipEmptyParts)) fn.params << p.trimmed();
			fn.desc = "Exported from the HTML script";
			userFunctions << fn;
		}
		QString clean = src;
		clean.replace(QRegularExpression("\\bexport\\s+function\\b"), "function");
		if (!compiler.Compile(clean, QString("script %1").arg(i + 1), actions, err))
			r.diagnostics.push_back({ Diagnostic::Error, line + err.line - 1, "<script type=\"text/x-swf\">: " + err.message });
	}
	compiler.Compile("UiKit_Start();\n", "start", actions, err);

	// Engine functions and events.
	r.functions = {
		{ "SetValue", { "Id", "Value" }, "Sets a widget value (number, index, option value or tab id) without raising its event" },
		{ "SetText", { "Id", "Text" }, "Sets a data-bind text or the value text of a widget" },
		{ "SetVisible", { "Id", "Visible" }, "Shows or hides a widget or an element with an id" },
		{ "SetEnabled", { "Id", "Enabled" }, "Enables or disables a widget (disabled widgets are dimmed)" },
		{ "SetOptions", { "Id", "Options" }, "Replaces the options of a cycler (\"A|B|C\")" },
		{ "SetPaused", { "Id", "Paused" }, "Pauses or resumes a looping progress bar or ring" },
		{ "Call", { "Name", "Arg1", "Arg2", "Arg3" }, "Calls a function defined in the HTML script" } };
	for (const EngineFunction& f : userFunctions)
	{
		bool dup = false;
		for (const EngineFunction& e : r.functions) dup |= e.name == f.name;
		if (dup) r.diagnostics.push_back({ Diagnostic::Error, 0, "Exported function " + f.name + " clashes with a built-in function" });
		else r.functions.push_back(f);
	}
	r.events.push_back({ "OnWidget", { "Id", "Value" }, "Raised by every interactive widget" });
	r.events.push_back({ "OnUiReady", { "Name" }, "Raised once when the SWF has started" });
	QStringList sortedEvents = widgetEvents.values();
	sortedEvents.sort();
	for (const QString& e : sortedEvents)
		if (e != "OnWidget" && e != "OnUiReady")
			r.events.push_back({ e, { "Id", "Value" }, "data-event" });
	for (const QString& e : scene.extraEvents)
	{
		bool dup = false;
		for (const EngineEvent& x : r.events) dup |= x.name == e;
		if (!dup) r.events.push_back({ e, { "Arg1", "Arg2", "Arg3" }, "Raised by the HTML script (data-swf-events)" });
	}

	SwfWriter writer;
	QStringList writerHidden;
	r.swf = writer.Write(scene, fonts.Fonts(), actions, writerHidden);
	for (Font* font : fonts.Fonts())
		r.fonts << QFileInfo(font->path).fileName();

	// UIElement XML.
	QString x;
	x += QString("<UIElements name=\"%1\">\n\n").arg(r.name);
	x += QString("\t<!-- Generated by HtmlToSwf from HTML. Stage %1x%2. Regenerate instead of editing by hand. -->\n").arg(scene.width).arg(scene.height);
	x += QString("\t<UIElement name=\"%1\" mouseevents=\"%2\" cursor=\"%3\">\n\n").arg(r.name).arg(options.mouseEvents ? 1 : 0).arg(options.cursor ? 1 : 0);
	x += QString("\t\t<GFx file=\"FlashAssets/%1/%1.swf\" layer=\"%2\">\n\t\t\t<Constraints>\n\t\t\t\t<Align mode=\"%3\"%4/>\n\t\t\t</Constraints>\n\t\t</GFx>\n\n")
	       .arg(r.name).arg(options.layer).arg(options.align)
	       // "dynamic" keeps the stage aspect, scales it to the screen and anchors it top left.
	       .arg(options.align == "dynamic" ? " halign=\"left\" valign=\"top\" scale=\"1\"" : "");
	x += "\t\t<functions>\n";
	for (const EngineFunction& f : r.functions)
	{
		x += QString("\t\t\t<function name=\"%1\" funcname=\"%1\" desc=\"%2\">\n").arg(f.name, XmlEscape(f.desc));
		for (const QString& p : f.params) x += QString("\t\t\t\t<param name=\"%1\" desc=\"\" type=\"any\"/>\n").arg(p);
		x += "\t\t\t</function>\n";
	}
	x += "\t\t</functions>\n\n\t\t<events>\n";
	for (const EngineEvent& e : r.events)
	{
		x += QString("\t\t\t<event name=\"%1\" fscommand=\"%1\" desc=\"%2\">\n").arg(e.name, XmlEscape(e.desc));
		for (const QString& p : e.params) x += QString("\t\t\t\t<param name=\"%1\" desc=\"\" type=\"any\"/>\n").arg(p);
		x += "\t\t\t</event>\n";
	}
	x += "\t\t</events>\n\n\t</UIElement>\n\n</UIElements>\n";
	r.xml = x;

	if (options.makeLua)
	{
		QString l;
		l += QString("-- UIAction generated by HtmlToSwf for %1. Start it with UIAction.StartAction(\"%1\", {}) or from Flow Graph.\n").arg(r.name);
		l += QString("%1 = { enabled = true }\n\n").arg(r.name);
		l += QString("function %1:OnStart(args)\n").arg(r.name);
		for (const EngineEvent& e : r.events)
			l += QString("\tUIAction.RegisterElementListener(self, \"%1\", -1, \"%2\", \"%2\")\n").arg(r.name, e.name);
		l += QString("\tUIAction.ShowElement(\"%1\", 0)\nend\n\n").arg(r.name);
		for (const EngineEvent& e : r.events)
		{
			l += QString("function %1:%2(elementName, instanceId, eventName, args)\n").arg(r.name, e.name);
			l += "\tlocal parts = {}\n\tfor k, v in pairs(args) do parts[#parts + 1] = tostring(k) .. \"=\" .. tostring(v) end\n";
			l += QString("\tSystem.LogAlways(\"[%1] \" .. tostring(eventName) .. \" \" .. table.concat(parts, \", \"))\nend\n\n").arg(r.name);
		}
		r.lua = l;
	}
	if (options.makePreview)
		r.preview = RenderPreview(scene);

	r.ok = true;
	for (const Diagnostic& d : r.diagnostics)
		if (d.level == Diagnostic::Error) r.ok = false;
	if (r.swf.isEmpty()) r.ok = false;
	return r;
}

QString Converter::ScaffoldHtml(const QString& name, int width, int height)
{
	return QString(R"(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>%1</title>
<style>
  /* Rules: Docs/HTML_REFERENCE.md. Units: px, %, em, rem, vw, vh. Layout: block, flex, position:absolute. */
  :root { --accent: #4cc2ff; --panel: rgba(12, 18, 28, 0.82); }
  body { margin: 0; width: %2px; height: %3px; font-family: "Segoe UI", sans-serif; color: #e8eef5; }
  .panel { position: absolute; left: 48px; bottom: 48px; padding: 16px 20px; border-radius: 12px; background: var(--panel);
           border: 1px solid rgba(255,255,255,0.12); display: flex; gap: 12px; align-items: center; }
  .btn { padding: 10px 18px; border-radius: 8px; background: #233044; font-weight: bold; }
  .btn:hover { background: #2f4460; }
  .btn:active { background: var(--accent); color: #0b1320; }
</style>
</head>
<body data-swf-stage="%2x%3" data-swf-name="%1">
  <div class="panel">
    <span data-bind="Title">Hello CRYENGINE</span>
    <button id="Ok" class="btn" data-event="OnOk">OK</button>
  </div>
  <script type="text/x-swf">
    // Called from the engine: UIAction.CallFunction("%1", 0, "SetTitle", "text")
    export function SetTitle(text) { SetText("Title", text); }
  </script>
</body>
</html>
)").arg(SanitizeName(name)).arg(width).arg(height);
}

bool Converter::WriteOutputs(const ConvertResult& r, const QString& folder, QStringList& written, QString& error)
{
	QDir().mkpath(folder);
	auto write = [&](const QString& file, const QByteArray& data) {
		QFile f(QDir(folder).filePath(file));
		if (!f.open(QIODevice::WriteOnly)) { error = "Cannot write " + f.fileName(); return false; }
		f.write(data);
		written << QDir::toNativeSeparators(f.fileName());
		return true;
	};
	if (!write(r.name + ".swf", r.swf)) return false;
	if (!write(r.name + ".xml", r.xml.toUtf8())) return false;
	if (!r.lua.isEmpty() && !write(r.name + ".lua", r.lua.toUtf8())) return false;
	if (!r.preview.isNull())
	{
		const QString p = QDir(folder).filePath(r.name + ".png");
		if (!r.preview.save(p)) { error = "Cannot write " + p; return false; }
		written << QDir::toNativeSeparators(p);
	}
	return true;
}

QString Converter::ProjectAssetsDir(const QString& project, QString& error)
{
	QString file = project;
	if (QFileInfo(project).isDir())
	{
		const QStringList found = QDir(project).entryList({ "*.cryproject" }, QDir::Files);
		if (found.isEmpty()) { error = "No .cryproject in " + project; return QString(); }
		file = QDir(project).filePath(found.first());
	}
	QFile f(file);
	if (!f.open(QIODevice::ReadOnly)) { error = "Cannot read " + file; return QString(); }
	const QJsonDocument json = QJsonDocument::fromJson(f.readAll());
	const QJsonArray assets = json.object().value("content").toObject().value("assets").toArray();
	const QString dir = assets.isEmpty() ? QString("Assets") : assets.first().toString();
	return QDir(QFileInfo(file).absolutePath()).filePath(dir);
}

bool Converter::Deploy(const ConvertResult& r, const QString& project, bool withLua, QStringList& written, QString& error)
{
	const QString assets = ProjectAssetsDir(project, error);
	if (assets.isEmpty()) return false;
	if (!QFileInfo(assets).isDir()) { error = "Asset folder does not exist: " + assets; return false; }
	const QString ui = QDir(assets).filePath("Libs/UI");
	auto write = [&](const QString& rel, const QByteArray& data) {
		const QString path = QDir(ui).filePath(rel);
		QDir().mkpath(QFileInfo(path).absolutePath());
		QFile f(path);
		if (!f.open(QIODevice::WriteOnly)) { error = "Cannot write " + path; return false; }
		f.write(data);
		written << QDir::toNativeSeparators(path);
		return true;
	};
	if (!write(QString("FlashAssets/%1/%1.swf").arg(r.name), r.swf)) return false;
	if (!write(QString("UIElements/%1.xml").arg(r.name), r.xml.toUtf8())) return false;
	if (withLua && !r.lua.isEmpty())
	{
		// Never overwrite a UIAction the user has edited.
		const QString rel = QString("UIActions/%1.lua").arg(r.name);
		if (!QFileInfo::exists(QDir(ui).filePath(rel)) && !write(rel, r.lua.toUtf8())) return false;
	}
	return true;
}

} // namespace HtmlToSwf
