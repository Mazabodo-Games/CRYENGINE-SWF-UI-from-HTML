// HtmlToSwf command line: conversion, deploy and inspection for scripts, .bat files and AI agents.
// Exit codes: 0 success, 1 conversion or rule errors, 2 wrong usage.

#include "../Core/Converter.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <cstdio>

using namespace HtmlToSwf;

namespace
{
QTextStream& Out()
{
	static QTextStream s(stdout);
	s.setCodec("UTF-8");
	return s;
}

const char* kUsage = R"(HtmlToSwf - converts an HTML page into a CRYENGINE Scaleform SWF (FlashUI element)

Usage:
  HtmlToSwf convert  <file.html> [--out <folder>] [--name <Name>] [--project <.cryproject|folder>] [--no-lua] [--no-preview]
  HtmlToSwf deploy   <file.html> --project <.cryproject|folder> [--name <Name>] [--no-lua]
  HtmlToSwf validate <file.html>
  HtmlToSwf inspect  <file.html>
  HtmlToSwf preview  <file.html> [--out <file.png>]
  HtmlToSwf scaffold <new.html> [--stage 1920x1080]
  HtmlToSwf run      <job.json>
  HtmlToSwf help

Common options:
  --json              print one JSON object (for scripts and AI agents)
  --layer <n>         GFx layer in the UIElement XML (default 5)
  --align <mode>      fullscreen | dynamic | fixed (default fullscreen)
  --no-cursor         do not show the engine cursor with the element
Environment:
  HTMLTOSWF_PROJECT   default project for convert and deploy
Exit codes: 0 ok, 1 errors in the HTML or while writing, 2 wrong usage.
)";

struct Args
{
	QString command, input, out, name, project, stage = "1920x1080";
	bool json = false, lua = true, preview = true, cursor = true;
	int layer = 5;
	QString align = "fullscreen";
	QString error;
};

Args Parse(const QStringList& a)
{
	Args r;
	if (a.size() < 2) return r;
	r.command = a[1].toLower();
	for (int i = 2; i < a.size(); ++i)
	{
		const QString s = a[i];
		auto next = [&]() { return i + 1 < a.size() ? a[++i] : (r.error = "Missing value after " + s, QString()); };
		if (s == "--json") r.json = true;
		else if (s == "--out" || s == "-o") r.out = next();
		else if (s == "--name") r.name = next();
		else if (s == "--project") r.project = next();
		else if (s == "--stage") r.stage = next();
		else if (s == "--layer") r.layer = next().toInt();
		else if (s == "--align") r.align = next();
		else if (s == "--no-lua") r.lua = false;
		else if (s == "--no-preview") r.preview = false;
		else if (s == "--no-cursor") r.cursor = false;
		else if (s.startsWith("--")) r.error = "Unknown option " + s;
		else if (r.input.isEmpty()) r.input = s;
		else r.error = "Unexpected argument " + s;
	}
	if (r.project.isEmpty()) r.project = qEnvironmentVariable("HTMLTOSWF_PROJECT");
	return r;
}

void PrintDiagnostics(const ConvertResult& r, const QString& file)
{
	for (const Diagnostic& d : r.diagnostics)
	{
		const char* level = d.level == Diagnostic::Error ? "error" : d.level == Diagnostic::Warning ? "warning" : "info";
		Out() << QDir::toNativeSeparators(file) << "(" << d.line << "): " << level << ": " << d.message << "\n";
	}
}

ConvertOptions OptionsFrom(const Args& a)
{
	ConvertOptions o;
	o.name = a.name;
	o.layer = a.layer;
	o.align = a.align;
	o.cursor = a.cursor;
	o.makeLua = a.lua;
	o.makePreview = a.preview;
	return o;
}

// Runs convert/deploy for one input and fills a JSON report. Returns the exit code.
int ConvertOne(const QString& command, const QString& input, const Args& a, QJsonObject& report)
{
	Converter conv;
	ConvertOptions opt = OptionsFrom(a);
	if (command == "validate" || command == "inspect") { opt.makePreview = false; opt.makeLua = false; }
	if (command == "deploy") opt.makePreview = false;
	ConvertResult r = conv.ConvertFile(input, opt);
	report = r.ToJson();
	report["input"] = QDir::toNativeSeparators(QFileInfo(input).absoluteFilePath());
	if (!a.json)
	{
		PrintDiagnostics(r, input);
		if (command == "inspect")
		{
			Out() << "Element " << r.name << " (" << r.width << "x" << r.height << "), fonts: " << r.fonts.join(", ") << "\n";
			for (const WidgetInfo& w : r.widgets)
				Out() << "  widget " << w.kind << " id=" << w.id << " clip=" << w.clipPath << (w.eventName.isEmpty() ? "" : " event=" + w.eventName) << "\n";
			for (const EngineFunction& f : r.functions) Out() << "  function " << f.name << "(" << f.params.join(", ") << ")\n";
			for (const EngineEvent& e : r.events) Out() << "  event " << e.name << "(" << e.params.join(", ") << ")\n";
		}
	}
	if (!r.ok)
	{
		if (!a.json) Out() << "FAILED: " << QDir::toNativeSeparators(input) << "\n";
		return 1;
	}
	QJsonArray written;
	QStringList files;
	QString error;
	if (command == "convert")
	{
		const QString folder = a.out.isEmpty() ? QFileInfo(input).absolutePath() : a.out;
		if (!Converter::WriteOutputs(r, folder, files, error)) { report["error"] = error; if (!a.json) Out() << error << "\n"; return 1; }
	}
	if (command == "preview")
	{
		const QString png = a.out.isEmpty() ? QFileInfo(input).absolutePath() + "/" + r.name + ".png" : a.out;
		if (!r.preview.save(png)) { report["error"] = "Cannot write " + png; return 1; }
		files << QDir::toNativeSeparators(QFileInfo(png).absoluteFilePath());
	}
	if (command == "deploy" || (command == "convert" && !a.project.isEmpty()))
	{
		if (a.project.isEmpty()) { report["error"] = "deploy needs --project or HTMLTOSWF_PROJECT"; return 2; }
		if (!Converter::Deploy(r, a.project, a.lua, files, error)) { report["error"] = error; if (!a.json) Out() << error << "\n"; return 1; }
		report["project"] = QDir::toNativeSeparators(a.project);
	}
	for (const QString& f : files) written.append(f);
	report["written"] = written;
	if (!a.json)
	{
		for (const QString& f : files) Out() << "wrote " << f << "\n";
		if (command == "validate") Out() << "OK: " << QDir::toNativeSeparators(input) << "\n";
	}
	return 0;
}

int Scaffold(const Args& a, QJsonObject& report)
{
	if (a.input.isEmpty()) return 2;
	const QStringList wh = a.stage.split('x');
	const QString html = Converter::ScaffoldHtml(QFileInfo(a.input).completeBaseName(), wh.value(0, "1920").toInt(), wh.value(1, "1080").toInt());
	QFile f(a.input);
	if (QFileInfo::exists(a.input)) { report["error"] = "File already exists: " + a.input; return 1; }
	if (!f.open(QIODevice::WriteOnly)) { report["error"] = "Cannot write " + a.input; return 1; }
	f.write(html.toUtf8());
	report["ok"] = true;
	report["written"] = QJsonArray{ QDir::toNativeSeparators(QFileInfo(a.input).absoluteFilePath()) };
	if (!a.json) Out() << "wrote " << QDir::toNativeSeparators(QFileInfo(a.input).absoluteFilePath()) << "\n";
	return 0;
}

int RunJob(const Args& a, QJsonObject& report)
{
	QFile f(a.input);
	if (!f.open(QIODevice::ReadOnly)) { report["error"] = "Cannot read " + a.input; return 2; }
	QJsonParseError pe;
	const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
	if (doc.isNull()) { report["error"] = "Invalid JSON: " + pe.errorString(); return 2; }
	const QJsonObject root = doc.object();
	const QJsonArray jobs = root.contains("jobs") ? root.value("jobs").toArray() : QJsonArray{ root };
	const QString base = QFileInfo(a.input).absolutePath();
	auto resolve = [&](const QString& p) { return p.isEmpty() ? p : QDir(base).absoluteFilePath(p); };
	int code = 0;
	QJsonArray results;
	for (const QJsonValue& v : jobs)
	{
		const QJsonObject j = v.toObject();
		Args ja = a;
		ja.json = true;
		ja.out = resolve(j.value("out").toString());
		ja.name = j.value("name").toString();
		ja.project = j.contains("project") ? resolve(j.value("project").toString()) : a.project;
		ja.lua = j.value("lua").toBool(true);
		ja.preview = j.value("preview").toBool(true);
		ja.layer = j.value("layer").toInt(5);
		ja.align = j.value("align").toString("fullscreen");
		ja.cursor = j.value("cursor").toBool(true);
		const QString command = j.value("command").toString("convert");
		QJsonObject one;
		const int c = ConvertOne(command, resolve(j.value("html").toString()), ja, one);
		one["command"] = command;
		one["exitCode"] = c;
		results.append(one);
		code = std::max(code, c);
	}
	report["ok"] = code == 0;
	report["jobs"] = results;
	if (!a.json)
		for (const QJsonValue& r : results)
			Out() << r.toObject().value("input").toString() << ": " << (r.toObject().value("exitCode").toInt() == 0 ? "ok" : "FAILED") << "\n";
	return code;
}
} // namespace

int main(int argc, char** argv)
{
	// QGuiApplication is needed by QImage/QPainter text-free drawing; the offscreen platform keeps it windowless.
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(argc, argv);
	const Args a = Parse(app.arguments());
	QJsonObject report;
	int code = 2;
	if (a.command.isEmpty() || a.command == "help" || a.command == "--help" || a.command == "-h")
	{
		Out() << kUsage;
		return a.command.isEmpty() ? 2 : 0;
	}
	if (!a.error.isEmpty())
	{
		report["error"] = a.error;
	}
	else if (a.input.isEmpty())
		report["error"] = "Missing input file";
	else if (a.command == "convert" || a.command == "deploy" || a.command == "validate" || a.command == "inspect" || a.command == "preview")
		code = ConvertOne(a.command, a.input, a, report);
	else if (a.command == "scaffold")
		code = Scaffold(a, report);
	else if (a.command == "run")
		code = RunJob(a, report);
	else
		report["error"] = "Unknown command " + a.command;

	if (a.json)
	{
		report["exitCode"] = code;
		Out() << QJsonDocument(report).toJson(QJsonDocument::Indented);
	}
	else if (report.contains("error"))
	{
		Out() << "error: " << report.value("error").toString() << "\n";
		if (code == 2) Out() << "\n" << kUsage;
	}
	Out().flush();
	return code;
}
