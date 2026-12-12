// Scene model shared by the HTML builder, the SWF writer and the PNG preview.
// Coordinates are pixels; the SWF writer converts to twips.
#pragma once

#include <QImage>
#include <QString>
#include <QStringList>
#include <QMap>
#include <memory>
#include <vector>
#include <deque>

namespace HtmlToSwf
{

struct Color
{
	int r = 0, g = 0, b = 0;
	double a = 1.0;
	bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
	bool IsTransparent() const { return a <= 0.0; }
	Color WithAlpha(double alpha) const { Color c = *this; c.a = alpha; return c; }
};

// Vector path made of lines and quadratic curves only, the primitives the SWF format stores.
struct PathSegment
{
	enum Type { Move, Line, Quad } type;
	double cx = 0, cy = 0; // control point (Quad)
	double x = 0, y = 0;   // end point
};

struct VectorPath
{
	std::vector<PathSegment> segments;

	void MoveTo(double x, double y) { segments.push_back({ PathSegment::Move, 0, 0, x, y }); }
	void LineTo(double x, double y) { segments.push_back({ PathSegment::Line, 0, 0, x, y }); }
	void QuadTo(double cx, double cy, double x, double y) { segments.push_back({ PathSegment::Quad, cx, cy, x, y }); }
	void Append(const VectorPath& other) { segments.insert(segments.end(), other.segments.begin(), other.segments.end()); }
	bool IsEmpty() const { return segments.empty(); }
	void Bounds(double& x0, double& y0, double& x1, double& y1) const;
	VectorPath Transformed(double scale, double dx, double dy) const;
	VectorPath Reversed() const;

	static VectorPath Rect(double x, double y, double w, double h);
	// Rounded rectangle; radii are top-left, top-right, bottom-right, bottom-left. Clockwise on screen.
	static VectorPath RoundedRect(double x, double y, double w, double h, const double radii[4]);
	static VectorPath Ellipse(double cx, double cy, double rx, double ry);
	// Thick arc band between two radii, angles in degrees (0 = up, clockwise).
	static VectorPath ArcBand(double cx, double cy, double rInner, double rOuter, double startDeg, double sweepDeg);
};

struct GradientStop
{
	double position = 0; // 0..1
	Color color;
};

struct Paint
{
	enum Kind { None, Solid, Linear, Radial, Bitmap } kind = None;
	Color color;
	std::vector<GradientStop> stops;
	double x0 = 0, y0 = 0, x1 = 0, y1 = 0; // Linear: start/end. Radial: centre (x0,y0) and radii (x1,y1)
	int bitmapIndex = -1;                  // Bitmap: index in Scene::bitmaps
	double bx = 0, by = 0, bw = 0, bh = 0; // Bitmap: destination rectangle
};

struct Filter
{
	enum Kind { DropShadow, Blur, Glow } kind = DropShadow;
	Color color;
	double blurX = 0, blurY = 0, angleDeg = 90, distance = 0, strength = 1;
	bool inner = false;
};

class Font;

struct GlyphRun
{
	const Font* font = nullptr;
	double size = 16;
	Color color;
	double x = 0, baseline = 0; // start of the run
	std::vector<int> glyphs;     // glyph indices in the embedded font
	std::vector<double> advances;
};

struct Node
{
	enum Type { Group, Shape, Text, EditText, Bitmap } type = Group;

	QString name;    // instance name, empty for anonymous
	double x = 0, y = 0, scaleX = 1, scaleY = 1, rotationDeg = 0;
	double alpha = 1.0;
	bool visible = true;
	std::vector<Filter> filters;
	QString blendMode; // "", "add", "multiply", "screen"

	// Shape
	VectorPath path;
	Paint fill;

	// Text (static)
	std::vector<GlyphRun> runs;

	// EditText (dynamic)
	const Font* font = nullptr;
	double fontSize = 16, boxW = 0, boxH = 0, letterSpacing = 0;
	Color textColor;
	int align = 0; // 0 left, 1 right, 2 center
	QString text;
	bool multiline = false;

	std::vector<std::unique_ptr<Node>> children;

	Node* Add(std::unique_ptr<Node> child)
	{
		children.push_back(std::move(child));
		return children.back().get();
	}
};

// Behaviour description of one interactive or bound element, turned into ActionScript init calls and into the
// UIElement XML functions/events.
struct WidgetInfo
{
	QString id;
	QString kind;           // button, toggle, checkbox, radio, slider, knob, stepper, cycler, dropdown, tabs, progress, ring, pips, text
	QString clipPath;       // path from _root, e.g. "w_volume"
	QString eventName;      // data-event, may be empty
	QMap<QString, QString> options; // min, max, value, step, orient, options, group, animate, ...
};

struct Scene
{
	double width = 1920, height = 1080, fps = 30;
	QString name = "HtmlUi";
	Color background { 0, 0, 0, 0 };
	Node root;
	std::vector<QImage> bitmaps;
	std::deque<WidgetInfo> widgets; // deque: pointers stay valid while widgets are appended
	QStringList userScripts;     // <script type="text/x-swf"> sources
	QStringList exportedFunctions; // functions exported to the engine from user scripts
	QStringList extraEvents;       // events raised from user scripts (data-events on <body>)
};

} // namespace HtmlToSwf
