// One call that turns an HTML file into the SWF, the UIElement XML, the UIAction Lua and a PNG preview,
// and optionally installs them into a CRYENGINE project.
#pragma once

#include "Document.h"
#include "Scene.h"

#include <QByteArray>
#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <vector>

namespace HtmlToSwf
{

struct ConvertOptions
{
	QString name;            // element name; default: data-swf-name or the file name
	int layer = 5;           // GFx layer in the UIElement XML
	bool mouseEvents = true;
	bool cursor = true;      // show the engine cursor while the element is visible
	bool makeLua = true;
	bool makePreview = true;
	QString align = "fullscreen"; // fullscreen, dynamic or fixed
};

struct EngineFunction
{
	QString name;
	QStringList params; // parameter names; all typed "any"
	QString desc;
};

struct EngineEvent
{
	QString name;       // fscommand name and display name
	QStringList params;
	QString desc;
};

struct ConvertResult
{
	bool ok = false;
	QString name;
	QByteArray swf;
	QString xml, lua;
	QImage preview;
	std::vector<Diagnostic> diagnostics;
	std::vector<WidgetInfo> widgets;
	std::vector<EngineFunction> functions;
	std::vector<EngineEvent> events;
	double width = 0, height = 0;
	QStringList fonts;
	QString initScript; // generated registration script (shown by inspect --json, for debugging)
	QJsonObject ToJson() const;
};

class Converter
{
public:
	ConvertResult ConvertFile(const QString& htmlPath, const ConvertOptions& options);
	ConvertResult ConvertString(const QString& html, const QString& baseDir, const QString& fallbackName, const ConvertOptions& options);

	// Writes <name>.swf, <name>.xml, <name>.lua and <name>.png into a folder.
	static bool WriteOutputs(const ConvertResult& r, const QString& folder, QStringList& written, QString& error);
	// Installs into a CRYENGINE project (.cryproject file or its folder): <assets>/Libs/UI/...
	static bool Deploy(const ConvertResult& r, const QString& project, bool withLua, QStringList& written, QString& error);
	// Asset folder of a project, from the .cryproject "content.assets" entry.
	static QString ProjectAssetsDir(const QString& project, QString& error);
	static QString RuntimeSource();
	// Starter page that follows the rules, with one panel, a bound text, a button and an exported function.
	static QString ScaffoldHtml(const QString& name, int width, int height);
};

} // namespace HtmlToSwf
