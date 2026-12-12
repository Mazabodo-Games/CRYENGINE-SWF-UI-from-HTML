#include "MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QMimeData>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSettings>
#include <QStatusBar>
#include <QTableWidget>
#include <QTime>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>

using namespace HtmlToSwf;

// ------------------------------------------------------------------------------------------------- preview

PreviewView::PreviewView(QWidget* parent) : QWidget(parent)
{
	setMinimumSize(320, 180);
}

void PreviewView::SetImage(const QImage& image)
{
	m_image = image;
	update();
}

void PreviewView::paintEvent(QPaintEvent*)
{
	QPainter g(this);
	g.fillRect(rect(), QColor(30, 30, 30));
	if (m_image.isNull())
	{
		g.setPen(QColor(140, 140, 140));
		g.drawText(rect(), Qt::AlignCenter, "Open an HTML file (File > Open) or drop one on the window");
		return;
	}
	const QSize fit = m_image.size().scaled(size() - QSize(24, 24), Qt::KeepAspectRatio);
	const QRect target(QPoint((width() - fit.width()) / 2, (height() - fit.height()) / 2), fit);
	g.setRenderHint(QPainter::SmoothPixmapTransform);
	g.drawImage(target, m_image);
	g.setPen(QColor(70, 70, 70));
	g.drawRect(target.adjusted(-1, -1, 0, 0));
}

// ------------------------------------------------------------------------------------------------- window

MainWindow::MainWindow()
{
	setWindowTitle("HtmlToSwf Studio");
	resize(1500, 900);
	setAcceptDrops(true);
	m_watcher = new QFileSystemWatcher(this);
	m_debounce = new QTimer(this);
	m_debounce->setSingleShot(true);
	m_debounce->setInterval(250);
	connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this]() { m_debounce->start(); });
	connect(m_debounce, &QTimer::timeout, this, &MainWindow::OnFileChanged);
	BuildUi();

	QSettings s("HtmlToSwf", "Studio");
	m_project = s.value("project", qEnvironmentVariable("HTMLTOSWF_PROJECT")).toString();
	m_output = s.value("output").toString();
	m_watch->setChecked(s.value("watch", true).toBool());
	m_autoDeploy->setChecked(s.value("autoDeploy", false).toBool());
	m_projectLabel->setText(m_project.isEmpty() ? "Project: none" : "Project: " + QDir::toNativeSeparators(m_project));
	restoreState(s.value("state").toByteArray());
	const QString last = s.value("html").toString();
	if (!last.isEmpty() && QFileInfo::exists(last))
		OpenHtml(last);
}

void MainWindow::BuildUi()
{
	m_preview = new PreviewView(this);
	setCentralWidget(m_preview);

	QMenu* file = menuBar()->addMenu("&File");
	QAction* open = file->addAction("&Open HTML...", this, &MainWindow::OnOpen, QKeySequence::Open);
	QAction* create = file->addAction("&New HTML from template...", this, &MainWindow::OnNew, QKeySequence::New);
	file->addSeparator();
	file->addAction("Choose &output folder...", this, &MainWindow::OnChooseOutput);
	file->addAction("Choose CRYENGINE &project...", this, &MainWindow::OnChooseProject);
	file->addSeparator();
	file->addAction("E&xit", this, &QWidget::close);

	QMenu* build = menuBar()->addMenu("&Build");
	QAction* convert = build->addAction("&Convert", this, &MainWindow::OnConvert, QKeySequence("F5"));
	QAction* deploy = build->addAction("&Deploy to project", this, &MainWindow::OnDeploy, QKeySequence("F6"));
	build->addSeparator();
	m_watch = build->addAction("&Watch file (convert on save)");
	m_watch->setCheckable(true);
	m_autoDeploy = build->addAction("Deploy &after each conversion");
	m_autoDeploy->setCheckable(true);
	QAction* show = build->addAction("Show &output in Explorer", this, &MainWindow::OnShowOutput);

	QMenu* help = menuBar()->addMenu("&Help");
	help->addAction("HTML &rules", this, [this]() {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(QApplication::applicationDirPath() + "/../Docs").absoluteFilePath("HTML_REFERENCE.md")));
	});
	help->addAction("&Commands for scripts and AI", this, [this]() {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(QApplication::applicationDirPath() + "/../Docs").absoluteFilePath("COMMAND_LINE.md")));
	});

	QToolBar* tb = addToolBar("Main");
	tb->setObjectName("MainToolbar");
	tb->setMovable(false);
	tb->addAction(open);
	tb->addAction(create);
	tb->addSeparator();
	tb->addAction(convert);
	tb->addAction(deploy);
	tb->addAction(m_watch);
	tb->addAction(m_autoDeploy);
	tb->addSeparator();
	tb->addAction(show);
	m_projectLabel = new QLabel(this);
	m_projectLabel->setContentsMargins(12, 0, 8, 0);
	tb->addWidget(m_projectLabel);

	auto dock = [this](const QString& title, const QString& name, QWidget* w, Qt::DockWidgetArea area) {
		QDockWidget* d = new QDockWidget(title, this);
		d->setObjectName(name);
		d->setWidget(w);
		d->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
		addDockWidget(area, d);
		if (area == Qt::RightDockWidgetArea) w->setMinimumWidth(380);
		return d;
	};
	m_widgets = new QTreeWidget(this);
	m_widgets->setHeaderLabels({ "Id", "Kind", "Event", "Clip" });
	m_widgets->setRootIsDecorated(false);
	m_widgets->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
	dock("Widgets", "WidgetsDock", m_widgets, Qt::RightDockWidgetArea);
	m_api = new QTreeWidget(this);
	m_api->setHeaderLabels({ "Engine API", "Parameters" });
	m_api->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
	dock("Functions and events", "ApiDock", m_api, Qt::RightDockWidgetArea);
	m_diags = new QTableWidget(0, 3, this);
	m_diags->setHorizontalHeaderLabels({ "Level", "Line", "Message" });
	m_diags->horizontalHeader()->setStretchLastSection(true);
	m_diags->verticalHeader()->hide();
	m_diags->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_diags->setSelectionBehavior(QAbstractItemView::SelectRows);
	QDockWidget* diagDock = dock("Rule check", "DiagDock", m_diags, Qt::BottomDockWidgetArea);
	m_log = new QPlainTextEdit(this);
	m_log->setReadOnly(true);
	m_log->setMaximumBlockCount(2000);
	QDockWidget* logDock = dock("Log", "LogDock", m_log, Qt::BottomDockWidgetArea);
	tabifyDockWidget(diagDock, logDock);
	diagDock->raise();

	m_status = new QLabel(this);
	statusBar()->addWidget(m_status, 1);
}

void MainWindow::Log(const QString& line)
{
	m_log->appendPlainText(QTime::currentTime().toString("HH:mm:ss") + "  " + line);
}

QString MainWindow::OutputFolder() const
{
	return m_output.isEmpty() ? QFileInfo(m_html).absolutePath() : m_output;
}

void MainWindow::SaveSettings()
{
	QSettings s("HtmlToSwf", "Studio");
	s.setValue("html", m_html);
	s.setValue("project", m_project);
	s.setValue("output", m_output);
	s.setValue("watch", m_watch->isChecked());
	s.setValue("autoDeploy", m_autoDeploy->isChecked());
	s.setValue("state", saveState());
}

void MainWindow::OpenHtml(const QString& path)
{
	if (!m_html.isEmpty()) m_watcher->removePath(m_html);
	m_html = QFileInfo(path).absoluteFilePath();
	m_watcher->addPath(m_html);
	setWindowTitle("HtmlToSwf Studio - " + QDir::toNativeSeparators(m_html));
	SaveSettings();
	OnConvert();
}

void MainWindow::OnOpen()
{
	const QString path = QFileDialog::getOpenFileName(this, "Open HTML", QFileInfo(m_html).absolutePath(), "HTML (*.html *.htm)");
	if (!path.isEmpty()) OpenHtml(path);
}

void MainWindow::OnNew()
{
	const QString path = QFileDialog::getSaveFileName(this, "New HTML from template", QFileInfo(m_html).absolutePath() + "/NewUi.html", "HTML (*.html)");
	if (path.isEmpty()) return;
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly))
	{
		Log("Cannot write " + path);
		return;
	}
	f.write(Converter::ScaffoldHtml(QFileInfo(path).completeBaseName(), 1920, 1080).toUtf8());
	f.close();
	Log("Created " + QDir::toNativeSeparators(path));
	OpenHtml(path);
	QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MainWindow::OnChooseOutput()
{
	const QString dir = QFileDialog::getExistingDirectory(this, "Output folder (cancel = next to the HTML)", OutputFolder());
	m_output = dir;
	SaveSettings();
	Log("Output folder: " + (m_output.isEmpty() ? QString("next to the HTML") : QDir::toNativeSeparators(m_output)));
}

void MainWindow::OnChooseProject()
{
	const QString path = QFileDialog::getOpenFileName(this, "CRYENGINE project", QFileInfo(m_project).absolutePath(), "CRYENGINE project (*.cryproject)");
	if (path.isEmpty()) return;
	m_project = path;
	QString error;
	const QString assets = Converter::ProjectAssetsDir(m_project, error);
	m_projectLabel->setText("Project: " + QDir::toNativeSeparators(m_project));
	Log(assets.isEmpty() ? error : "UI files will go to " + QDir::toNativeSeparators(QDir(assets).filePath("Libs/UI")));
	SaveSettings();
}

void MainWindow::OnFileChanged()
{
	// Editors often replace the file on save, which drops it from the watcher.
	if (!m_watcher->files().contains(m_html) && QFileInfo::exists(m_html))
		m_watcher->addPath(m_html);
	if (m_watch->isChecked())
		OnConvert();
}

void MainWindow::OnConvert()
{
	if (m_html.isEmpty())
	{
		OnOpen();
		return;
	}
	Converter conv;
	ConvertOptions opt;
	QElapsedTimer timer;
	timer.start();
	m_result = conv.ConvertFile(m_html, opt);
	const qint64 ms = timer.elapsed();
	if (m_result.ok)
	{
		QStringList written;
		QString error;
		if (Converter::WriteOutputs(m_result, OutputFolder(), written, error))
			Log(QString("Converted %1 in %2 ms -> %3").arg(QFileInfo(m_html).fileName()).arg(ms).arg(QDir::toNativeSeparators(written.value(0))));
		else
			Log(error);
		if (m_autoDeploy->isChecked() && !m_project.isEmpty())
			OnDeploy();
	}
	else
		Log(QString("Conversion of %1 failed: see Rule check").arg(QFileInfo(m_html).fileName()));
	ShowResult();
}

void MainWindow::OnDeploy()
{
	if (m_project.isEmpty())
	{
		OnChooseProject();
		if (m_project.isEmpty()) return;
	}
	if (!m_result.ok)
	{
		Log("Nothing to deploy: the last conversion failed");
		return;
	}
	QStringList written;
	QString error;
	if (Converter::Deploy(m_result, m_project, true, written, error))
		for (const QString& w : written) Log("Deployed " + w);
	else
		Log("Deploy failed: " + error);
}

void MainWindow::OnShowOutput()
{
	const QString swf = QDir(OutputFolder()).filePath(m_result.name + ".swf");
	if (QFileInfo::exists(swf))
		QProcess::startDetached("explorer.exe", { "/select," + QDir::toNativeSeparators(swf) });
	else
		QDesktopServices::openUrl(QUrl::fromLocalFile(OutputFolder()));
}

void MainWindow::ShowResult()
{
	m_preview->SetImage(m_result.preview);
	m_widgets->clear();
	for (const WidgetInfo& w : m_result.widgets)
		m_widgets->addTopLevelItem(new QTreeWidgetItem({ w.id, w.kind, w.eventName, w.clipPath }));
	m_api->clear();
	auto* fn = new QTreeWidgetItem({ "Functions (engine -> SWF)" });
	for (const EngineFunction& f : m_result.functions) fn->addChild(new QTreeWidgetItem({ f.name, f.params.join(", ") }));
	auto* ev = new QTreeWidgetItem({ "Events (SWF -> engine)" });
	for (const EngineEvent& e : m_result.events) ev->addChild(new QTreeWidgetItem({ e.name, e.params.join(", ") }));
	m_api->addTopLevelItems({ fn, ev });
	m_api->expandAll();
	m_diags->setRowCount(0);
	int errors = 0, warnings = 0;
	for (const Diagnostic& d : m_result.diagnostics)
	{
		const int row = m_diags->rowCount();
		m_diags->insertRow(row);
		const QString level = d.level == Diagnostic::Error ? "Error" : d.level == Diagnostic::Warning ? "Warning" : "Info";
		auto* li = new QTableWidgetItem(level);
		li->setForeground(d.level == Diagnostic::Error ? QColor(255, 110, 110) : d.level == Diagnostic::Warning ? QColor(240, 200, 90) : QColor(150, 170, 190));
		m_diags->setItem(row, 0, li);
		m_diags->setItem(row, 1, new QTableWidgetItem(QString::number(d.line)));
		m_diags->setItem(row, 2, new QTableWidgetItem(d.message));
		errors += d.level == Diagnostic::Error;
		warnings += d.level == Diagnostic::Warning;
	}
	m_status->setText(QString("%1  |  %2x%3  |  SWF %4 KB  |  %5 widgets  |  %6 errors, %7 warnings")
	                      .arg(m_result.name).arg(m_result.width).arg(m_result.height).arg(m_result.swf.size() / 1024.0, 0, 'f', 1)
	                      .arg(m_result.widgets.size()).arg(errors).arg(warnings));
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e)
{
	for (const QUrl& u : e->mimeData()->urls())
		if (u.toLocalFile().endsWith(".html", Qt::CaseInsensitive) || u.toLocalFile().endsWith(".htm", Qt::CaseInsensitive))
		{
			e->acceptProposedAction();
			return;
		}
}

void MainWindow::dropEvent(QDropEvent* e)
{
	for (const QUrl& u : e->mimeData()->urls())
		if (u.toLocalFile().endsWith(".html", Qt::CaseInsensitive) || u.toLocalFile().endsWith(".htm", Qt::CaseInsensitive))
		{
			OpenHtml(u.toLocalFile());
			return;
		}
}

void MainWindow::closeEvent(QCloseEvent* e)
{
	SaveSettings();
	QMainWindow::closeEvent(e);
}
