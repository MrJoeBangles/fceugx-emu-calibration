/****************************************************************************
 * FCE Ultra GX
 *
 * zapperaim.cpp
 *
 * Zapper sight calibration math (see zapperaim.h)
 ***************************************************************************/

#include <math.h>
#include <string.h>
#include <algorithm>

#include "zapperaim.h"

// The fit is held to this fraction of the visible picture's longer side (about 19 canvas units, or 7-8 NES
// pixels, on a picture that fills the 640-wide canvas): both the corners' agreement and the centre check
#define ZAPPER_AIM_TOLERANCE 0.03

// A usable map: what a Wii Remote pointing at a TV from a couch can produce, and stock-like in orientation.
// Canvas units per IR camera unit, along either axis. Stock maps 560 IR units onto 640, about 1.14; standing a
// metre from a small TV or across a big room stays well inside these.
#define ZAPPER_AIM_MIN_SCALE 0.1
#define ZAPPER_AIM_MAX_SCALE 12.0
#define ZAPPER_AIM_MAX_ANISOTROPY 4.0	// one axis may not be more than this many times the other
#define ZAPPER_AIM_MAX_TILT 30.0		// degrees

void ZapperAim_TargetPositions(double x, double y, double w, double h, ZapperAimPoint out[ZAPPER_AIM_SHOTS])
{
	const double left = x + w * ZAPPER_AIM_CORNER_INSET;
	const double right = x + w * (1.0 - ZAPPER_AIM_CORNER_INSET);
	const double top = y + h * ZAPPER_AIM_CORNER_INSET;
	const double bottom = y + h * (1.0 - ZAPPER_AIM_CORNER_INSET);

	out[ZAPPER_AIM_CENTER] = { x + w * 0.5, y + h * 0.5 };
	out[ZAPPER_AIM_UPPER_LEFT] = { left, top };
	out[ZAPPER_AIM_UPPER_RIGHT] = { right, top };
	out[ZAPPER_AIM_LOWER_LEFT] = { left, bottom };
	out[ZAPPER_AIM_LOWER_RIGHT] = { right, bottom };
}

bool ZapperAim_FitAffine(const ZapperAimPoint * ir, const ZapperAimPoint * canvas, int count, ZapperAimProfile * out)
{
	if(!ir || !canvas || !out || count < 3)
		return false;

	// Centre the IR points: the normal equations then split into a 2x2 system per output, and stay well
	// conditioned however far from the origin the readings are
	double mx = 0, my = 0, mcx = 0, mcy = 0;
	for(int i = 0; i < count; i++)
	{
		mx += ir[i].x;
		my += ir[i].y;
		mcx += canvas[i].x;
		mcy += canvas[i].y;
	}
	mx /= count; my /= count; mcx /= count; mcy /= count;

	double suu = 0, suv = 0, svv = 0, sux = 0, svx = 0, suy = 0, svy = 0;
	for(int i = 0; i < count; i++)
	{
		const double u = ir[i].x - mx;
		const double v = ir[i].y - my;
		const double cx = canvas[i].x - mcx;
		const double cy = canvas[i].y - mcy;
		suu += u * u;
		suv += u * v;
		svv += v * v;
		sux += u * cx;
		svx += v * cx;
		suy += u * cy;
		svy += v * cy;
	}

	const double det = suu * svv - suv * suv;
	// Collinear (or coincident) IR points: no unique plane through them. Relative, so it doesn't depend on units.
	if(!(det > 1e-9 * suu * svv) || !(suu > 0) || !(svv > 0))
		return false;

	ZapperAimProfile p;
	p.xx = ( svv * sux - suv * svx) / det;
	p.xy = (-suv * sux + suu * svx) / det;
	p.yx = ( svv * suy - suv * svy) / det;
	p.yy = (-suv * suy + suu * svy) / det;
	p.x0 = mcx - p.xx * mx - p.xy * my;
	p.y0 = mcy - p.yx * mx - p.yy * my;
	p.valid = true;

	*out = p;
	return true;
}

void ZapperAim_Apply(const ZapperAimProfile & p, double irX, double irY, double * canvasX, double * canvasY)
{
	*canvasX = p.xx * irX + p.xy * irY + p.x0;
	*canvasY = p.yx * irX + p.yy * irY + p.y0;
}

// The linear part's singular values and rotation (closed form for 2x2)
static void Decompose(const ZapperAimProfile & p, double * sMax, double * sMin, double * tiltDegrees)
{
	const double e = (p.xx + p.yy) * 0.5;
	const double f = (p.xx - p.yy) * 0.5;
	const double g = (p.yx + p.xy) * 0.5;
	const double h = (p.yx - p.xy) * 0.5;
	const double q = sqrt(e * e + h * h);
	const double r = sqrt(f * f + g * g);
	*sMax = q + r;
	*sMin = fabs(q - r);
	*tiltDegrees = atan2(h, e) * (180.0 / M_PI);
}

static bool IsPlausibleMap(const ZapperAimProfile & p)
{
	const double c[6] = { p.xx, p.xy, p.x0, p.yx, p.yy, p.y0 };
	for(double v : c)
		if(!isfinite(v))
			return false;

	// Same orientation as the stock pointer: right is right and down is down (a mirrored or swapped fit means
	// shots went to the wrong targets)
	if(!(p.xx > 0) || !(p.yy > 0) || !(p.xx * p.yy - p.xy * p.yx > 0))
		return false;

	double sMax, sMin, tilt;
	Decompose(p, &sMax, &sMin, &tilt);
	if(!(sMin >= ZAPPER_AIM_MIN_SCALE) || !(sMax <= ZAPPER_AIM_MAX_SCALE) || !(sMax <= sMin * ZAPPER_AIM_MAX_ANISOTROPY))
		return false;
	if(!(fabs(tilt) <= ZAPPER_AIM_MAX_TILT))
		return false;

	// The IR camera is 1024x768: its middle has to land somewhere near the canvas
	double cx, cy;
	ZapperAim_Apply(p, 512.0, 384.0, &cx, &cy);
	if(!(fabs(cx) < 100000.0) || !(fabs(cy) < 100000.0))
		return false;

	return true;
}

bool ZapperAim_IsUsable(const ZapperAimProfile & p)
{
	return p.valid && IsPlausibleMap(p);
}

ZapperAimFitResult ZapperAim_Calibrate(const ZapperAimPoint ir[ZAPPER_AIM_SHOTS], const ZapperAimPoint targets[ZAPPER_AIM_SHOTS],
	double pictureW, double pictureH)
{
	ZapperAimFitResult r;
	memset(&r, 0, sizeof(r));
	r.status = ZapperAimFitStatus::DEGENERATE;
	r.tolerance = ZAPPER_AIM_TOLERANCE * std::max(pictureW, pictureH);

	// 1. The four corners alone
	ZapperAimProfile corners;
	if(!ZapperAim_FitAffine(&ir[ZAPPER_AIM_UPPER_LEFT], &targets[ZAPPER_AIM_UPPER_LEFT], 4, &corners) || !IsPlausibleMap(corners))
		return r;

	double ss = 0;
	for(int i = ZAPPER_AIM_UPPER_LEFT; i < ZAPPER_AIM_SHOTS; i++)
	{
		double cx, cy;
		ZapperAim_Apply(corners, ir[i].x, ir[i].y, &cx, &cy);
		ss += (cx - targets[i].x) * (cx - targets[i].x) + (cy - targets[i].y) * (cy - targets[i].y);
	}
	r.cornerRms = sqrt(ss / 4.0);
	if(!(r.cornerRms <= r.tolerance))
	{
		r.status = ZapperAimFitStatus::INCONSISTENT;
		return r;
	}

	// 2. The centre shot, which played no part in that fit, is the check
	double cx, cy;
	ZapperAim_Apply(corners, ir[ZAPPER_AIM_CENTER].x, ir[ZAPPER_AIM_CENTER].y, &cx, &cy);
	r.centerErrX = cx - targets[ZAPPER_AIM_CENTER].x;
	r.centerErrY = cy - targets[ZAPPER_AIM_CENTER].y;
	r.centerError = sqrt(r.centerErrX * r.centerErrX + r.centerErrY * r.centerErrY);
	if(!(r.centerError <= r.tolerance))
	{
		r.status = ZapperAimFitStatus::CENTER_MISSED;
		return r;
	}

	// 3. It passed, so it joins the final fit
	ZapperAimProfile all;
	if(!ZapperAim_FitAffine(ir, targets, ZAPPER_AIM_SHOTS, &all) || !IsPlausibleMap(all))
		return r; // DEGENERATE

	double sMax, sMin;
	Decompose(all, &sMax, &sMin, &r.tiltDegrees);
	r.scaleX = sqrt(all.xx * all.xx + all.yx * all.yx);
	r.scaleY = sqrt(all.xy * all.xy + all.yy * all.yy);
	r.profile = all;
	r.status = ZapperAimFitStatus::OK;
	return r;
}

/****************************************************************************
 * Capture
 ***************************************************************************/
bool ZapperAim_Median(const ZapperAimSample * samples, int count, int minValid, ZapperAimPoint * out, double * spread)
{
	double xs[64], ys[64];
	int n = 0;
	for(int i = 0; i < count && n < 64; i++)
	{
		if(!samples[i].valid || !isfinite(samples[i].x) || !isfinite(samples[i].y))
			continue;
		xs[n] = samples[i].x;
		ys[n] = samples[i].y;
		n++;
	}
	if(n < minValid || n == 0)
		return false;

	double sx[64], sy[64];
	memcpy(sx, xs, sizeof(double) * n);
	memcpy(sy, ys, sizeof(double) * n);
	std::sort(sx, sx + n);
	std::sort(sy, sy + n);
	const double mx = (n & 1) ? sx[n / 2] : (sx[n / 2 - 1] + sx[n / 2]) * 0.5;
	const double my = (n & 1) ? sy[n / 2] : (sy[n / 2 - 1] + sy[n / 2]) * 0.5;

	if(spread)
	{
		double worst = 0;
		for(int i = 0; i < n; i++)
			worst = std::max(worst, sqrt((xs[i] - mx) * (xs[i] - mx) + (ys[i] - my) * (ys[i] - my)));
		*spread = worst;
	}

	out->x = mx;
	out->y = my;
	return true;
}

void ZapperAimSampleWindow::clear()
{
	memset(ring, 0, sizeof(ring));
	head = 0;
	count = 0;
}

void ZapperAimSampleWindow::push(const ZapperAimSample & s)
{
	ring[head] = s;
	head = (head + 1) % (SIZE + 1);
	if(count < SIZE + 1)
		count++;
}

ZapperAimSampleWindow::Result ZapperAimSampleWindow::capture(ZapperAimPoint * out, double * spread) const
{
	// The newest reading is the press frame: leave it out, take the SIZE before it
	ZapperAimSample before[SIZE];
	int n = 0;
	for(int age = 1; age < count && n < SIZE; age++)
	{
		const int idx = (head - 1 - age + 2 * (SIZE + 1)) % (SIZE + 1);
		before[n++] = ring[idx];
	}

	double s = 0;
	if(!ZapperAim_Median(before, n, MIN_VALID, out, &s))
		return Result::LOST_TRACKING;
	if(spread)
		*spread = s;
	if(s > MAX_SPREAD)
		return Result::UNSTEADY;
	return Result::OK;
}
