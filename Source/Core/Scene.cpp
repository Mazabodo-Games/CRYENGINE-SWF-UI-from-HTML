#include "Scene.h"

#include <algorithm>
#include <cmath>

namespace HtmlToSwf
{

namespace
{
const double kPi = 3.14159265358979323846;

// Appends an elliptical arc as quadratic segments of at most 45 degrees (screen angles, y down, clockwise positive).
void ArcTo(VectorPath& p, double cx, double cy, double rx, double ry, double a0, double a1)
{
	const double sweep = a1 - a0;
	const int steps = std::max(1, int(std::ceil(std::fabs(sweep) / (kPi / 4) - 1e-9)));
	const double step = sweep / steps;
	for (int i = 0; i < steps; ++i)
	{
		const double s = a0 + step * i, e = s + step, m = (s + e) / 2;
		const double k = 1.0 / std::cos(step / 2);
		p.QuadTo(cx + rx * k * std::cos(m), cy + ry * k * std::sin(m), cx + rx * std::cos(e), cy + ry * std::sin(e));
	}
}
} // namespace

void VectorPath::Bounds(double& x0, double& y0, double& x1, double& y1) const
{
	x0 = y0 = 1e30;
	x1 = y1 = -1e30;
	for (const PathSegment& s : segments)
	{
		x0 = std::min(x0, s.x); x1 = std::max(x1, s.x);
		y0 = std::min(y0, s.y); y1 = std::max(y1, s.y);
		if (s.type == PathSegment::Quad)
		{
			x0 = std::min(x0, s.cx); x1 = std::max(x1, s.cx);
			y0 = std::min(y0, s.cy); y1 = std::max(y1, s.cy);
		}
	}
	if (segments.empty())
		x0 = y0 = x1 = y1 = 0;
}

VectorPath VectorPath::Transformed(double scale, double dx, double dy) const
{
	VectorPath r = *this;
	for (PathSegment& s : r.segments)
	{
		s.x = s.x * scale + dx; s.y = s.y * scale + dy;
		s.cx = s.cx * scale + dx; s.cy = s.cy * scale + dy;
	}
	return r;
}

VectorPath VectorPath::Reversed() const
{
	VectorPath out;
	size_t i = 0;
	while (i < segments.size())
	{
		size_t j = i + 1;
		while (j < segments.size() && segments[j].type != PathSegment::Move)
			++j;
		// Contour [i, j): Move followed by edges.
		out.MoveTo(segments[j - 1].x, segments[j - 1].y);
		for (size_t k = j - 1; k > i; --k)
		{
			const PathSegment& s = segments[k];
			const PathSegment& prev = segments[k - 1];
			if (s.type == PathSegment::Quad)
				out.QuadTo(s.cx, s.cy, prev.x, prev.y);
			else
				out.LineTo(prev.x, prev.y);
		}
		i = j;
	}
	return out;
}

VectorPath VectorPath::Rect(double x, double y, double w, double h)
{
	VectorPath p;
	p.MoveTo(x, y);
	p.LineTo(x + w, y);
	p.LineTo(x + w, y + h);
	p.LineTo(x, y + h);
	p.LineTo(x, y);
	return p;
}

VectorPath VectorPath::RoundedRect(double x, double y, double w, double h, const double radiiIn[4])
{
	double r[4];
	for (int i = 0; i < 4; ++i)
		r[i] = std::max(0.0, std::min(radiiIn[i], std::min(w, h) / 2));
	if (r[0] + r[1] + r[2] + r[3] < 0.01)
		return Rect(x, y, w, h);
	VectorPath p;
	p.MoveTo(x + r[0], y);
	p.LineTo(x + w - r[1], y);
	if (r[1] > 0) ArcTo(p, x + w - r[1], y + r[1], r[1], r[1], -kPi / 2, 0);
	p.LineTo(x + w, y + h - r[2]);
	if (r[2] > 0) ArcTo(p, x + w - r[2], y + h - r[2], r[2], r[2], 0, kPi / 2);
	p.LineTo(x + r[3], y + h);
	if (r[3] > 0) ArcTo(p, x + r[3], y + h - r[3], r[3], r[3], kPi / 2, kPi);
	p.LineTo(x, y + r[0]);
	if (r[0] > 0) ArcTo(p, x + r[0], y + r[0], r[0], r[0], kPi, 1.5 * kPi);
	return p;
}

VectorPath VectorPath::Ellipse(double cx, double cy, double rx, double ry)
{
	VectorPath p;
	p.MoveTo(cx + rx, cy);
	ArcTo(p, cx, cy, rx, ry, 0, 2 * kPi);
	return p;
}

VectorPath VectorPath::ArcBand(double cx, double cy, double rInner, double rOuter, double startDeg, double sweepDeg)
{
	VectorPath p;
	if (std::fabs(sweepDeg) < 0.01)
		return p;
	sweepDeg = std::max(-360.0, std::min(360.0, sweepDeg));
	const double a0 = (startDeg - 90) * kPi / 180, a1 = (startDeg + sweepDeg - 90) * kPi / 180;
	if (std::fabs(sweepDeg) >= 359.99)
	{
		// Full ring: outer circle clockwise, inner circle counter-clockwise (hole).
		p = Ellipse(cx, cy, rOuter, rOuter);
		p.Append(Ellipse(cx, cy, rInner, rInner).Reversed());
		return p;
	}
	p.MoveTo(cx + rOuter * std::cos(a0), cy + rOuter * std::sin(a0));
	ArcTo(p, cx, cy, rOuter, rOuter, a0, a1);
	p.LineTo(cx + rInner * std::cos(a1), cy + rInner * std::sin(a1));
	ArcTo(p, cx, cy, rInner, rInner, a1, a0);
	p.LineTo(cx + rOuter * std::cos(a0), cy + rOuter * std::sin(a0));
	if (sweepDeg < 0)
		return p.Reversed();
	return p;
}

} // namespace HtmlToSwf
