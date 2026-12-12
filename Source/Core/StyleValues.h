// Parsing of CSS values: colours, lengths (px, %, em, rem, vw, vh, pt, calc()), gradients, shadows, transforms.
#pragma once

#include "Scene.h"
#include <QString>

namespace HtmlToSwf
{

struct LengthContext
{
	double percentBase = 0;
	double fontSize = 16;
	double rootFontSize = 16;
	double stageW = 1920, stageH = 1080;
};

bool ParseColor(const QString& value, Color& out, const Color& current = Color{ 0, 0, 0, 1 });
// Returns false for "auto"/"none"/empty or an invalid value.
bool ParseLength(const QString& value, const LengthContext& ctx, double& out);
double LengthOr(const QString& value, const LengthContext& ctx, double fallback);

struct ParsedShadow
{
	double dx = 0, dy = 0, blur = 0, spread = 0;
	Color color{ 0, 0, 0, 0.5 };
	bool inset = false;
};
QList<ParsedShadow> ParseShadows(const QString& value, const LengthContext& ctx, const Color& current);

// Fills 'paint' for a CSS gradient inside the rectangle (x,y,w,h). Returns false if not a gradient.
bool ParseGradient(const QString& value, double x, double y, double w, double h, const LengthContext& ctx, Paint& paint, QString& warning);

struct ParsedTransform
{
	double tx = 0, ty = 0, sx = 1, sy = 1, rotation = 0;
	bool IsIdentity() const { return tx == 0 && ty == 0 && sx == 1 && sy == 1 && rotation == 0; }
};
ParsedTransform ParseTransform(const QString& value, double w, double h, const LengthContext& ctx, QString& warning);

QString ColorToHex(const Color& c); // "0xRRGGBB" for ActionScript

} // namespace HtmlToSwf
