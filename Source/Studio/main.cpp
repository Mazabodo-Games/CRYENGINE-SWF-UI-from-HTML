// HtmlToSwf Studio entry point: dark Qt window in the style of the CRYENGINE Sandbox.
#include "MainWindow.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStringList>
#include <QStyleFactory>

int main(int argc, char** argv)
{
	QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
	QApplication app(argc, argv);
	app.setFont(QFont("Segoe UI", 9));
	app.setApplicationName("HtmlToSwf Studio");
	app.setStyle(QStyleFactory::create("Fusion"));

	// Dark palette close to the Sandbox editor theme.
	QPalette p;
	const QColor window(45, 45, 48), base(32, 32, 34), text(220, 220, 220), accent(56, 120, 190);
	p.setColor(QPalette::Window, window);
	p.setColor(QPalette::WindowText, text);
	p.setColor(QPalette::Base, base);
	p.setColor(QPalette::AlternateBase, QColor(40, 40, 42));
	p.setColor(QPalette::ToolTipBase, base);
	p.setColor(QPalette::ToolTipText, text);
	p.setColor(QPalette::Text, text);
	p.setColor(QPalette::Button, QColor(58, 58, 62));
	p.setColor(QPalette::ButtonText, text);
	p.setColor(QPalette::Highlight, accent);
	p.setColor(QPalette::HighlightedText, Qt::white);
	p.setColor(QPalette::Link, QColor(90, 160, 230));
	p.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 120, 120));
	p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 120, 120));
	app.setPalette(p);
	app.setStyleSheet(
		"QToolBar { background: #2d2d30; border: none; border-bottom: 1px solid #1e1e1e; spacing: 4px; padding: 3px; }"
		"QToolButton { padding: 4px 8px; border-radius: 3px; } QToolButton:hover { background: #3e3e42; }"
		"QToolButton:checked { background: #38557a; }"
		"QDockWidget::title { background: #333337; padding: 4px 6px; }"
		"QHeaderView::section { background: #3a3a3e; color: #dcdcdc; border: none; border-right: 1px solid #2a2a2a; padding: 3px 6px; }"
		"QStatusBar { background: #252527; }");

	// Arguments: [file.html] [--screenshot out.png] (the screenshot option renders the window once and exits; used for docs and tests).
	const QStringList args = app.arguments();
	QString html, shot;
	for (int i = 1; i < args.size(); ++i)
	{
		if (args[i] == "--screenshot" && i + 1 < args.size()) shot = args[++i];
		else html = args[i];
	}
	MainWindow w;
	if (!html.isEmpty())
		w.OpenHtml(html);
	if (!shot.isEmpty())
	{
		// Rendered without showing the window, so nothing appears on the desktop.
		w.setAttribute(Qt::WA_DontShowOnScreen);
		w.resize(1600, 950);
		w.show();
		app.processEvents();
		return w.grab().save(shot) ? 0 : 1;
	}
	w.show();
	return app.exec();
}
