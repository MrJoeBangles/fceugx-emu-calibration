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

// The fit is held to this fraction of the visible picture's longer side (about 19 canvas units, or 9-10 NES
// pixels, on a 16:9-corrected picture): the centre check and how well all the shots agree. A real remote's turning
// is not exactly a perspective (or quadratic) map, so a careful calibration from a close or off-centre seat can miss the centre
// by a few pixels; this still catches a shot fired away from its target.
#define ZAPPER_AIM_TOLERANCE 0.04

// A usable map: what a Wii Remote pointing at a TV from a couch can produce, and stock-like in orientation.
// Canvas units per IR camera unit, along either axis. Stock maps 560 IR units onto 640, about 1.14; standing a
// metre from a small TV or across a big room stays well inside these.
#define ZAPPER_AIM_MIN_SCALE 0.1
#define ZAPPER_AIM_MAX_SCALE 12.0
#define ZAPPER_AIM_MAX_ANISOTROPY 4.0	// one axis may not be more than this many times the other
#define ZAPPER_AIM_MAX_TILT 30.0		// degrees
// w, the perspective divisor, across the camera's view: 1 everywhere for an affine map
#define ZAPPER_AIM_MIN_W 0.25
#define ZAPPER_AIM_MAX_W 4.0
// How far a curved map's curve may bend the aim, anywhere in the camera's view, in canvas units: more than the canvas
// is wide is no pointer
#define ZAPPER_AIM_MAX_CURVE 640.0
// The curve's coordinates: the camera's middle at 0, half its width 1
#define ZAPPER_AIM_U(x) (((x) - ZAPPER_AIM_IR_WIDTH * 0.5) / (ZAPPER_AIM_IR_WIDTH * 0.5))
#define ZAPPER_AIM_V(y) (((y) - ZAPPER_AIM_IR_HEIGHT * 0.5) / (ZAPPER_AIM_IR_WIDTH * 0.5))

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

int ZapperAim_TargetLayout(ZapperAimMode mode, double x, double y, double w, double h, ZapperAimPoint out[ZAPPER_AIM_MAX_SHOTS])
{
	if(mode == ZapperAimMode::QUICK)
	{
		ZapperAim_TargetPositions(x, y, w, h, out);
		return ZAPPER_AIM_SHOTS;
	}

	const double left = x + w * ZAPPER_AIM_CORNER_INSET, middle = x + w * 0.5, right = x + w * (1.0 - ZAPPER_AIM_CORNER_INSET);
	const double top = y + h * ZAPPER_AIM_CORNER_INSET, centre = y + h * 0.5, bottom = y + h * (1.0 - ZAPPER_AIM_CORNER_INSET);
	out[0] = { middle, centre };
	out[1] = { left, top };
	out[2] = { middle, top };
	out[3] = { right, top };
	out[4] = { right, centre };
	out[5] = { right, bottom };
	out[6] = { middle, bottom };
	out[7] = { left, bottom };
	out[8] = { left, centre };
	return ZAPPER_AIM_PRECISE_SHOTS;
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
	memset(&p, 0, sizeof(p));
	p.xx = ( svv * sux - suv * svx) / det;
	p.xy = (-suv * sux + suu * svx) / det;
	p.yx = ( svv * suy - suv * svy) / det;
	p.yy = (-suv * suy + suu * svy) / det;
	p.x0 = mcx - p.xx * mx - p.xy * my;
	p.y0 = mcy - p.yx * mx - p.yy * my;
	p.px = p.py = 0.0;
	p.valid = true;

	*out = p;
	return true;
}

/****************************************************************************
 * Perspective fit
 ***************************************************************************/
// Gaussian elimination with partial pivoting: solves A x = b in place (x in b). A is n x n, row-major.
static bool SolveLinear(double * A, double * b, int n)
{
	double largest = 0;
	for(int i = 0; i < n * n; i++)
		largest = std::max(largest, fabs(A[i]));
	if(!(largest > 0))
		return false;

	for(int col = 0; col < n; col++)
	{
		int pivot = col;
		for(int r = col + 1; r < n; r++)
			if(fabs(A[r * n + col]) > fabs(A[pivot * n + col]))
				pivot = r;
		if(!(fabs(A[pivot * n + col]) > 1e-13 * largest))
			return false; // singular
		if(pivot != col)
		{
			for(int c = 0; c < n; c++)
				std::swap(A[col * n + c], A[pivot * n + c]);
			std::swap(b[col], b[pivot]);
		}
		for(int r = col + 1; r < n; r++)
		{
			const double f = A[r * n + col] / A[col * n + col];
			for(int c = col; c < n; c++)
				A[r * n + c] -= f * A[col * n + c];
			b[r] -= f * b[col];
		}
	}
	for(int r = n - 1; r >= 0; r--)
	{
		double sum = b[r];
		for(int c = r + 1; c < n; c++)
			sum -= A[r * n + c] * b[c];
		b[r] = sum / A[r * n + r];
		if(!isfinite(b[r]))
			return false;
	}
	return true;
}

// Moves points to their centroid and scales them to an average distance of sqrt(2) from it (Hartley's
// normalization), which keeps the fit well conditioned whatever the units
struct Normalization
{
	double mx, my, s;
	bool set(const ZapperAimPoint * pts, int count)
	{
		mx = my = 0;
		for(int i = 0; i < count; i++) { mx += pts[i].x; my += pts[i].y; }
		mx /= count; my /= count;
		double d = 0;
		for(int i = 0; i < count; i++) d += sqrt((pts[i].x - mx) * (pts[i].x - mx) + (pts[i].y - my) * (pts[i].y - my));
		d /= count;
		if(!(d > 1e-9))
			return false; // all at one spot
		s = sqrt(2.0) / d;
		return true;
	}
};

// q = (a b c d e f g h): U = (a u + b v + c) / (g u + h v + 1), V = (d u + e v + f) / (g u + h v + 1)
static bool MapNormalized(const double * q, double u, double v, double * U, double * V)
{
	const double w = q[6] * u + q[7] * v + 1.0;
	if(!(fabs(w) > 1e-9))
		return false;
	*U = (q[0] * u + q[1] * v + q[2]) / w;
	*V = (q[3] * u + q[4] * v + q[5]) / w;
	return true;
}

static double Cost(const double * q, const double * u, const double * v, const double * U, const double * V, int count)
{
	double sum = 0;
	for(int i = 0; i < count; i++)
	{
		double pu, pv;
		if(!MapNormalized(q, u[i], v[i], &pu, &pv))
			return INFINITY;
		sum += (pu - U[i]) * (pu - U[i]) + (pv - V[i]) * (pv - V[i]);
	}
	return sum;
}

bool ZapperAim_FitPerspective(const ZapperAimPoint * ir, const ZapperAimPoint * canvas, int count, ZapperAimProfile * out)
{
	if(!ir || !canvas || !out || count < 4 || count > 64)
		return false;
	for(int i = 0; i < count; i++)
		if(!isfinite(ir[i].x) || !isfinite(ir[i].y) || !isfinite(canvas[i].x) || !isfinite(canvas[i].y))
			return false;

	Normalization ni, nc;
	if(!ni.set(ir, count) || !nc.set(canvas, count))
		return false;
	double u[64], v[64], U[64], V[64];
	for(int i = 0; i < count; i++)
	{
		u[i] = (ir[i].x - ni.mx) * ni.s;
		v[i] = (ir[i].y - ni.my) * ni.s;
		U[i] = (canvas[i].x - nc.mx) * nc.s;
		V[i] = (canvas[i].y - nc.my) * nc.s;
	}

	// 1. The linear (algebraic) fit: two equations per point, linear in q once multiplied out
	//    a u + b v + c - g u U - h v U = U,   d u + e v + f - g u V - h v V = V
	double ata[64] = { 0 }, atb[8] = { 0 };
	for(int i = 0; i < count; i++)
	{
		const double rows[2][8] = {
			{ u[i], v[i], 1, 0, 0, 0, -u[i] * U[i], -v[i] * U[i] },
			{ 0, 0, 0, u[i], v[i], 1, -u[i] * V[i], -v[i] * V[i] } };
		const double rhs[2] = { U[i], V[i] };
		for(int k = 0; k < 2; k++)
			for(int r = 0; r < 8; r++)
			{
				atb[r] += rows[k][r] * rhs[k];
				for(int c = 0; c < 8; c++)
					ata[r * 8 + c] += rows[k][r] * rows[k][c];
			}
	}
	double q[8];
	memcpy(q, atb, sizeof(q));
	if(!SolveLinear(ata, q, 8))
		return false; // e.g. three of the points in a line: no single map through them

	// 2. With more than four points, the least-squares fit of the error where it matters, on the screen
	//    (Levenberg-Marquardt from the linear fit; four points are already fitted exactly)
	if(count > 4)
	{
		double cost = Cost(q, u, v, U, V, count);
		double lambda = 1e-3;
		for(int iter = 0; iter < 50 && isfinite(cost); iter++)
		{
			double jtj[64] = { 0 }, jtr[8] = { 0 };
			for(int i = 0; i < count; i++)
			{
				const double w = q[6] * u[i] + q[7] * v[i] + 1.0;
				double pu = 0, pv = 0;
				MapNormalized(q, u[i], v[i], &pu, &pv); // cannot fail: the cost of q, which used it, is finite
				const double ju[8] = { u[i] / w, v[i] / w, 1 / w, 0, 0, 0, -pu * u[i] / w, -pu * v[i] / w };
				const double jv[8] = { 0, 0, 0, u[i] / w, v[i] / w, 1 / w, -pv * u[i] / w, -pv * v[i] / w };
				const double ru = pu - U[i], rv = pv - V[i];
				for(int r = 0; r < 8; r++)
				{
					jtr[r] += ju[r] * ru + jv[r] * rv;
					for(int c = 0; c < 8; c++)
						jtj[r * 8 + c] += ju[r] * ju[c] + jv[r] * jv[c];
				}
			}

			bool improved = false;
			for(int tries = 0; tries < 10 && !improved; tries++)
			{
				double a[64], step[8], next[8];
				memcpy(a, jtj, sizeof(a));
				for(int r = 0; r < 8; r++)
				{
					a[r * 8 + r] += lambda * (jtj[r * 8 + r] > 0 ? jtj[r * 8 + r] : 1.0);
					step[r] = -jtr[r];
				}
				if(SolveLinear(a, step, 8))
				{
					for(int r = 0; r < 8; r++)
						next[r] = q[r] + step[r];
					const double nextCost = Cost(next, u, v, U, V, count);
					if(nextCost < cost)
					{
						const double gain = cost - nextCost;
						memcpy(q, next, sizeof(q));
						cost = nextCost;
						lambda = std::max(lambda * 0.1, 1e-12);
						improved = true;
						if(gain < 1e-15 * (1.0 + cost))
							iter = 1000; // converged
						continue;
					}
				}
				lambda *= 10.0;
			}
			if(!improved)
				break; // as good as it gets
		}
	}

	// 3. Back to IR and canvas units: H = Tc^-1 * Hn * Ti, then scaled so its last entry is 1
	const double Hn[3][3] = { { q[0], q[1], q[2] }, { q[3], q[4], q[5] }, { q[6], q[7], 1.0 } };
	const double Ti[3][3] = { { ni.s, 0, -ni.s * ni.mx }, { 0, ni.s, -ni.s * ni.my }, { 0, 0, 1 } };
	const double Tc[3][3] = { { 1 / nc.s, 0, nc.mx }, { 0, 1 / nc.s, nc.my }, { 0, 0, 1 } };
	double M[3][3] = { { 0 } }, H[3][3] = { { 0 } };
	for(int r = 0; r < 3; r++)
		for(int c = 0; c < 3; c++)
			for(int k = 0; k < 3; k++)
				M[r][c] += Hn[r][k] * Ti[k][c];
	for(int r = 0; r < 3; r++)
		for(int c = 0; c < 3; c++)
			for(int k = 0; k < 3; k++)
				H[r][c] += Tc[r][k] * M[k][c];
	if(!(fabs(H[2][2]) > 1e-12))
		return false;

	ZapperAimProfile p;
	memset(&p, 0, sizeof(p));
	p.xx = H[0][0] / H[2][2]; p.xy = H[0][1] / H[2][2]; p.x0 = H[0][2] / H[2][2];
	p.yx = H[1][0] / H[2][2]; p.yy = H[1][1] / H[2][2]; p.y0 = H[1][2] / H[2][2];
	p.px = H[2][0] / H[2][2]; p.py = H[2][1] / H[2][2];
	p.valid = true;
	const double c[8] = { p.xx, p.xy, p.x0, p.yx, p.yy, p.y0, p.px, p.py };
	for(double x : c)
		if(!isfinite(x))
			return false;
	*out = p;
	return true;
}

bool ZapperAim_FitCurved(const ZapperAimPoint * ir, const ZapperAimPoint * canvas, int count, ZapperAimProfile * out)
{
	if(!ir || !canvas || !out || count < 6 || count > 64)
		return false;

	// canvas = a0 + a1 u + a2 v + a3 u^2 + a4 u v + a5 v^2, each axis, by least squares (normal equations; u and v are
	// within about +-1, so they stay well conditioned)
	double ata[36] = { 0 }, atx[6] = { 0 }, aty[6] = { 0 };
	for(int i = 0; i < count; i++)
	{
		if(!isfinite(ir[i].x) || !isfinite(ir[i].y) || !isfinite(canvas[i].x) || !isfinite(canvas[i].y))
			return false;
		const double u = ZAPPER_AIM_U(ir[i].x), v = ZAPPER_AIM_V(ir[i].y);
		const double f[6] = { 1, u, v, u * u, u * v, v * v };
		for(int r = 0; r < 6; r++)
		{
			atx[r] += f[r] * canvas[i].x;
			aty[r] += f[r] * canvas[i].y;
			for(int c = 0; c < 6; c++)
				ata[r * 6 + c] += f[r] * f[c];
		}
	}
	double ata2[36];
	memcpy(ata2, ata, sizeof(ata));
	if(!SolveLinear(ata, atx, 6) || !SolveLinear(ata2, aty, 6))
		return false; // the shots don't pin a curve down

	// The linear part in IR units: a1 u + a2 v = a1 (x / 512 - 1) + a2 (y / 512 - 0.75)
	const double s = 1.0 / (ZAPPER_AIM_IR_WIDTH * 0.5);
	const double ox = ZAPPER_AIM_IR_WIDTH * 0.5 * s, oy = ZAPPER_AIM_IR_HEIGHT * 0.5 * s;
	ZapperAimProfile p;
	memset(&p, 0, sizeof(p));
	p.xx = atx[1] * s; p.xy = atx[2] * s; p.x0 = atx[0] - atx[1] * ox - atx[2] * oy;
	p.yx = aty[1] * s; p.yy = aty[2] * s; p.y0 = aty[0] - aty[1] * ox - aty[2] * oy;
	for(int k = 0; k < 3; k++)
	{
		p.kx[k] = atx[3 + k];
		p.ky[k] = aty[3 + k];
	}
	p.valid = true;
	*out = p;
	return true;
}

// What the curve adds at an IR position
static void Curve(const ZapperAimProfile & p, double irX, double irY, double * dx, double * dy)
{
	const double u = ZAPPER_AIM_U(irX), v = ZAPPER_AIM_V(irY);
	*dx = p.kx[0] * u * u + p.kx[1] * u * v + p.kx[2] * v * v;
	*dy = p.ky[0] * u * u + p.ky[1] * u * v + p.ky[2] * v * v;
}

static bool HasCurve(const ZapperAimProfile & p)
{
	return p.kx[0] != 0 || p.kx[1] != 0 || p.kx[2] != 0 || p.ky[0] != 0 || p.ky[1] != 0 || p.ky[2] != 0;
}

bool ZapperAim_Apply(const ZapperAimProfile & p, double irX, double irY, double * canvasX, double * canvasY)
{
	const double w = p.px * irX + p.py * irY + 1.0;
	if(!(w > 1e-3))
		return false; // behind the map's horizon
	double cx, cy;
	Curve(p, irX, irY, &cx, &cy);
	const double x = (p.xx * irX + p.xy * irY + p.x0) / w + cx;
	const double y = (p.yx * irX + p.yy * irY + p.y0) / w + cy;
	if(!isfinite(x) || !isfinite(y))
		return false;
	*canvasX = x;
	*canvasY = y;
	return true;
}

/****************************************************************************
 * Plausibility
 ***************************************************************************/
// The map's local linear part (its Jacobian) at an IR position
static bool LocalLinear(const ZapperAimProfile & p, double x, double y, ZapperAimProfile * out)
{
	const double w = p.px * x + p.py * y + 1.0;
	double X, Y;
	if(!(w > 1e-3) || !ZapperAim_Apply(p, x, y, &X, &Y))
		return false;
	// (X and Y without the curve, for the perspective part's derivative)
	double cx, cy;
	Curve(p, x, y, &cx, &cy);
	X -= cx;
	Y -= cy;
	memset(out, 0, sizeof(*out));
	out->xx = (p.xx - X * p.px) / w;
	out->xy = (p.xy - X * p.py) / w;
	out->yx = (p.yx - Y * p.px) / w;
	out->yy = (p.yy - Y * p.py) / w;
	// ...and the curve's: d/dx of k0 u^2 + k1 u v + k2 v^2, with du/dx = dv/dy = 1/512
	const double u = ZAPPER_AIM_U(x), v = ZAPPER_AIM_V(y), s = 1.0 / (ZAPPER_AIM_IR_WIDTH * 0.5);
	out->xx += (2 * p.kx[0] * u + p.kx[1] * v) * s;
	out->xy += (p.kx[1] * u + 2 * p.kx[2] * v) * s;
	out->yx += (2 * p.ky[0] * u + p.ky[1] * v) * s;
	out->yy += (p.ky[1] * u + 2 * p.ky[2] * v) * s;
	out->valid = true;
	return true;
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

// Pointing at a TV from a couch, around that spot: stock-like orientation (right is right, down is down; a mirrored
// or swapped fit means shots went to the wrong targets), a believable scale, not far more stretched one way than the
// other, and only a small tilt
static bool PlausibleAt(const ZapperAimProfile & p, double x, double y)
{
	ZapperAimProfile j;
	if(!LocalLinear(p, x, y, &j))
		return false;
	if(!(j.xx > 0) || !(j.yy > 0) || !(j.xx * j.yy - j.xy * j.yx > 0))
		return false;
	double sMax, sMin, tilt;
	Decompose(j, &sMax, &sMin, &tilt);
	return sMin >= ZAPPER_AIM_MIN_SCALE && sMax <= ZAPPER_AIM_MAX_SCALE && sMax <= sMin * ZAPPER_AIM_MAX_ANISOTROPY &&
		fabs(tilt) <= ZAPPER_AIM_MAX_TILT;
}

static bool IsPlausibleMap(const ZapperAimProfile & p)
{
	const double c[14] = { p.xx, p.xy, p.x0, p.yx, p.yy, p.y0, p.px, p.py, p.kx[0], p.kx[1], p.kx[2], p.ky[0], p.ky[1], p.ky[2] };
	for(double v : c)
		if(!isfinite(v))
			return false;

	// A curve bends the aim only so far anywhere in the camera's view (its largest bend is at the view's corners),
	// and nowhere in the view does it fold the map over: the right way round all across it
	if(HasCurve(p))
	{
		for(double x = 0; x <= ZAPPER_AIM_IR_WIDTH; x += ZAPPER_AIM_IR_WIDTH)
			for(double y = 0; y <= ZAPPER_AIM_IR_HEIGHT; y += ZAPPER_AIM_IR_HEIGHT)
			{
				double dx, dy;
				Curve(p, x, y, &dx, &dy);
				if(!(fabs(dx) <= ZAPPER_AIM_MAX_CURVE) || !(fabs(dy) <= ZAPPER_AIM_MAX_CURVE))
					return false;
			}
		for(int gy = 0; gy <= 6; gy++)
			for(int gx = 0; gx <= 8; gx++)
			{
				ZapperAimProfile j;
				if(!LocalLinear(p, ZAPPER_AIM_IR_WIDTH * gx / 8.0, ZAPPER_AIM_IR_HEIGHT * gy / 6.0, &j))
					return false;
				if(!(j.xx > 0) || !(j.yy > 0) || !(j.xx * j.yy - j.xy * j.yx > 0))
					return false;
			}
	}

	// Across the camera's whole view the map stays in one piece: w (linear, so its extremes are at the corners) keeps
	// well away from zero and doesn't swing wildly - pointing from a couch is only a mild perspective
	const double corners[4][2] = { { 0, 0 }, { ZAPPER_AIM_IR_WIDTH, 0 }, { 0, ZAPPER_AIM_IR_HEIGHT }, { ZAPPER_AIM_IR_WIDTH, ZAPPER_AIM_IR_HEIGHT } };
	for(const auto & k : corners)
	{
		const double w = p.px * k[0] + p.py * k[1] + 1.0;
		if(!(w >= ZAPPER_AIM_MIN_W) || !(w <= ZAPPER_AIM_MAX_W))
			return false;
	}
	// ...and never folds over: with w positive throughout, the orientation is the sign of the 3x3 determinant
	const double det = p.xx * (p.yy - p.y0 * p.py) - p.xy * (p.yx - p.y0 * p.px) + p.x0 * (p.yx * p.py - p.yy * p.px);
	if(!(det > 0))
		return false;

	// Around the camera's middle, a believable pointer
	if(!PlausibleAt(p, ZAPPER_AIM_IR_WIDTH * 0.5, ZAPPER_AIM_IR_HEIGHT * 0.5))
		return false;

	// The camera's middle lands somewhere near the canvas
	double cx, cy;
	if(!ZapperAim_Apply(p, ZAPPER_AIM_IR_WIDTH * 0.5, ZAPPER_AIM_IR_HEIGHT * 0.5, &cx, &cy) || !(fabs(cx) < 100000.0) || !(fabs(cy) < 100000.0))
		return false;

	return true;
}

bool ZapperAim_IsUsable(const ZapperAimProfile & p)
{
	return p.valid && IsPlausibleMap(p);
}

// A fit from shots: plausible as a whole, and where each shot was taken
static bool PlausibleFit(const ZapperAimProfile & p, const ZapperAimPoint * ir, int count)
{
	if(!IsPlausibleMap(p))
		return false;
	for(int i = 0; i < count; i++)
		if(!PlausibleAt(p, ir[i].x, ir[i].y))
			return false;
	return true;
}

ZapperAimFitResult ZapperAim_Calibrate(ZapperAimMode mode, const ZapperAimPoint * ir, const ZapperAimPoint * targets,
	double pictureW, double pictureH)
{
	ZapperAimFitResult r;
	memset(&r, 0, sizeof(r));
	r.status = ZapperAimFitStatus::DEGENERATE;
	r.tolerance = ZAPPER_AIM_TOLERANCE * std::max(pictureW, pictureH);
	const bool precise = mode == ZapperAimMode::PRECISE;
	const int count = precise ? ZAPPER_AIM_PRECISE_SHOTS : ZAPPER_AIM_SHOTS;
	if(!ir || !targets)
		return r;

	// 1. Every shot but the centre: Quick's four corners, which a perspective map passes through exactly, or Precise's
	//    eight edge shots, which a curved map fits by least squares
	ZapperAimProfile edges;
	const bool fitted = precise ? ZapperAim_FitCurved(&ir[1], &targets[1], count - 1, &edges)
		: ZapperAim_FitPerspective(&ir[1], &targets[1], count - 1, &edges);
	if(!fitted || !PlausibleFit(edges, ir, count))
		return r;

	// 2. The centre shot, which played no part in that fit, is the check
	double cx, cy;
	if(!ZapperAim_Apply(edges, ir[ZAPPER_AIM_CENTER].x, ir[ZAPPER_AIM_CENTER].y, &cx, &cy))
		return r;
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
	const bool fittedAll = precise ? ZapperAim_FitCurved(ir, targets, count, &all) : ZapperAim_FitPerspective(ir, targets, count, &all);
	if(!fittedAll || !PlausibleFit(all, ir, count))
		return r; // DEGENERATE

	double ss = 0;
	for(int i = 0; i < count; i++)
	{
		double x, y;
		if(!ZapperAim_Apply(all, ir[i].x, ir[i].y, &x, &y))
			return r;
		ss += (x - targets[i].x) * (x - targets[i].x) + (y - targets[i].y) * (y - targets[i].y);
	}
	r.rms = sqrt(ss / count);
	if(!(r.rms <= r.tolerance))
	{
		r.status = ZapperAimFitStatus::INCONSISTENT;
		return r;
	}

	ZapperAimProfile j;
	double sMax, sMin;
	LocalLinear(all, ir[ZAPPER_AIM_CENTER].x, ir[ZAPPER_AIM_CENTER].y, &j);
	Decompose(j, &sMax, &sMin, &r.tiltDegrees);
	r.scaleX = sqrt(j.xx * j.xx + j.yx * j.yx);
	r.scaleY = sqrt(j.xy * j.xy + j.yy * j.yy);
	r.profile = all;
	r.profile.shots = count;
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
