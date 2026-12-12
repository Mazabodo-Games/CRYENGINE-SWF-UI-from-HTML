// HtmlToSwf Studio: dark editor window to convert, preview, inspect and deploy HTML user interfaces.
#pragma once

#include "../Core/Converter.h"

#include <QImage>
#include <QMainWindow>

class QAction;
class QComboBox;
class QFileSystemWatcher;
class QLabel;
class QPlainTextEdit;
class QTableWidget;
class QTimer;
class QTreeWidget;

// Shows the preview image scaled to fit, on a checkerboard canvas.
class PreviewView : public QWidget
{
	Q_OBJECT
public:
	explicit PreviewView(QWidget* parent = nullptr);
	void SetImage(const QImage& image);

protected:
	void paintEvent(QPaintEvent*) override;

private:
	QImage m_image;
};

class MainWindow : public QMainWindow
{
	Q_OBJECT
public:
	MainWindow();
	void OpenHtml(const QString& path);

protected:
	void dragEnterEvent(QDragEnterEvent* e) override;
	void dropEvent(QDropEvent* e) override;
	void closeEvent(QCloseEvent* e) override;

private slots:
	void OnOpen();
	void OnNew();
	void OnConvert();
	void OnDeploy();
	void OnChooseProject();
	void OnChooseOutput();
	void OnShowOutput();
	void OnFileChanged();

private:
	void BuildUi();
	void Log(const QString& line);
	void ShowResult();
	void SaveSettings();
	QString OutputFolder() const;

	QString m_html;
	QString m_project;
	QString m_output; // empty: next to the HTML
	HtmlToSwf::ConvertResult m_result;

	PreviewView* m_preview = nullptr;
	QTreeWidget* m_widgets = nullptr;
	QTreeWidget* m_api = nullptr;
	QTableWidget* m_diags = nullptr;
	QPlainTextEdit* m_log = nullptr;
	QLabel* m_status = nullptr;
	QLabel* m_projectLabel = nullptr;
	QAction* m_watch = nullptr;
	QAction* m_autoDeploy = nullptr;
	QFileSystemWatcher* m_watcher = nullptr;
	QTimer* m_debounce = nullptr;
};
