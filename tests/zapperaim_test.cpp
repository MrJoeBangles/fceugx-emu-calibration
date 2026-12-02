/****************************************************************************
 * Host-side checks for the Zapper sight calibration math (source/zapperaim.cpp)
 *
 *   tests/run_host_tests.sh
 ***************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <utility>
#include <algorithm>

#include "zapperaim.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...) do { checks++; if(!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

// A deterministic generator, so a failure can be reproduced
static unsigned int rngState = 12345;
static double Rand01() { rngState = rngState * 1103515245u + 12345u; return ((rngState >> 8) & 0xFFFFFF) / (double)0x1000000; }
static double RandRange(double a, double b) { return a + (b - a) * Rand01(); }
static double Gauss() { double u = Rand01() + 1e-12, v = Rand01(); return sqrt(-2.0 * log(u)) * cos(2 * M_PI * v); }

// The "true" relation a player's setup produces: IR = M * canvas + t (the inverse of what we fit)
struct Truth { double a, b, c, d, tx, ty; };
static ZapperAimPoint TruthIr(const Truth & T, ZapperAimPoint canvas)
{
	return { T.a * canvas.x + T.b * canvas.y + T.tx, T.c * canvas.x + T.d * canvas.y + T.ty };
}

// A picture as the renderer places it: 16:9-corrected NES picture, cropped 8px each side (240x224 of 256x240)
static void Picture(double * x, double * y, double * w, double * h)
{
	const double frameX = 64, frameY = 0, frameW = 512, frameH = 480;
	*x = frameX + frameW * 8.0 / 256.0;
	*y = frameY + frameH * 8.0 / 240.0;
	*w = frameW * 240.0 / 256.0;
	*h = frameH * 224.0 / 240.0;
}

static void TestTargets()
{
	ZapperAimPoint t[ZAPPER_AIM_SHOTS];
	ZapperAim_TargetPositions(100, 50, 400, 300, t);
	CHECK(t[ZAPPER_AIM_CENTER].x == 300 && t[ZAPPER_AIM_CENTER].y == 200, "centre");
	CHECK(fabs(t[ZAPPER_AIM_UPPER_LEFT].x - 140) < 1e-9 && fabs(t[ZAPPER_AIM_UPPER_LEFT].y - 80) < 1e-9, "UL %f %f", t[1].x, t[1].y);
	CHECK(fabs(t[ZAPPER_AIM_UPPER_RIGHT].x - 460) < 1e-9 && fabs(t[ZAPPER_AIM_UPPER_RIGHT].y - 80) < 1e-9, "UR");
	CHECK(fabs(t[ZAPPER_AIM_LOWER_LEFT].x - 140) < 1e-9 && fabs(t[ZAPPER_AIM_LOWER_LEFT].y - 320) < 1e-9, "LL");
	CHECK(fabs(t[ZAPPER_AIM_LOWER_RIGHT].x - 460) < 1e-9 && fabs(t[ZAPPER_AIM_LOWER_RIGHT].y - 320) < 1e-9, "LR");
}

// Different X and Y scales and offsets, no noise: recovered exactly, everywhere on the picture
static void TestSyntheticExact()
{
	double px, py, pw, ph;
	Picture(&px, &py, &pw, &ph);
	ZapperAimPoint targets[ZAPPER_AIM_SHOTS], ir[ZAPPER_AIM_SHOTS];
	ZapperAim_TargetPositions(px, py, pw, ph, targets);

	// IR units per canvas unit: 0.62 horizontally, 0.91 vertically (the stock pointer assumes one ratio for both),
	// with the sensor bar's picture offset to one side and up
	const Truth T = { 0.62, 0.0, 0.0, 0.91, 318.0, 141.0 };
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);

	ZapperAimFitResult r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::OK, "status %d", (int)r.status);
	CHECK(fabs(r.profile.xx - 1.0 / 0.62) < 1e-9, "xx %.12f", r.profile.xx);
	CHECK(fabs(r.profile.yy - 1.0 / 0.91) < 1e-9, "yy %.12f", r.profile.yy);
	CHECK(fabs(r.profile.xy) < 1e-9 && fabs(r.profile.yx) < 1e-9, "cross terms %g %g", r.profile.xy, r.profile.yx);
	CHECK(fabs(r.profile.x0 - (-318.0 / 0.62)) < 1e-6, "x0 %.9f", r.profile.x0);
	CHECK(fabs(r.profile.y0 - (-141.0 / 0.91)) < 1e-6, "y0 %.9f", r.profile.y0);
	CHECK(fabs(r.profile.px) < 1e-12 && fabs(r.profile.py) < 1e-12, "no perspective in an affine setup: %g %g", r.profile.px, r.profile.py);
	CHECK(r.centerError < 1e-7 && r.rms < 1e-7, "errors %g %g", r.centerError, r.rms);
	CHECK(fabs(r.scaleX - 1.0 / 0.62) < 1e-9 && fabs(r.scaleY - 1.0 / 0.91) < 1e-9, "scales %f %f", r.scaleX, r.scaleY);
	CHECK(ZapperAim_IsUsable(r.profile), "usable");

	// Points between the targets, and out at the very edges, land where they should
	double worst = 0;
	for(int gy = 0; gy <= 20; gy++)
		for(int gx = 0; gx <= 20; gx++)
		{
			ZapperAimPoint c = { px + pw * gx / 20.0, py + ph * gy / 20.0 };
			ZapperAimPoint i = TruthIr(T, c);
			double ox, oy;
			CHECK(ZapperAim_Apply(r.profile, i.x, i.y, &ox, &oy), "apply");
			worst = fmax(worst, hypot(ox - c.x, oy - c.y));
		}
	CHECK(worst < 1e-6, "grid worst %g", worst);

	// The stock pointer's single aspect, by contrast, cannot line both axes up (the user's complaint)
	const double stockScale = 640.0 / 560.0;
	double stockErrX = fabs((T.a * 400 + T.tx) * stockScale - (T.a * 200 + T.tx) * stockScale - 200);
	double stockErrY = fabs((T.d * 400 + T.ty) * stockScale - (T.d * 200 + T.ty) * stockScale - 200);
	CHECK(stockErrX > 10 || stockErrY > 10, "the scenario should be one the stock map gets wrong");
}

// A small tilt and shear plus aiming noise: a close fit, the centre check passes, the five-shot fit is used
static void TestSyntheticTiltNoise()
{
	double px, py, pw, ph;
	Picture(&px, &py, &pw, &ph);
	ZapperAimPoint targets[ZAPPER_AIM_SHOTS], ir[ZAPPER_AIM_SHOTS];
	ZapperAim_TargetPositions(px, py, pw, ph, targets);

	int okCount = 0;
	double worstGrid = 0;
	for(int trial = 0; trial < 500; trial++)
	{
		const double ang = RandRange(-4, 4) * M_PI / 180.0;
		const double sx = RandRange(0.35, 1.3), sy = RandRange(0.35, 1.3) * (sx / 0.8 > 1.6 ? 1.2 : 1.0);
		const double shear = RandRange(-0.03, 0.03);
		Truth T;
		T.a = sx * cos(ang); T.b = -sy * sin(ang) + shear;
		T.c = sx * sin(ang); T.d = sy * cos(ang);
		T.tx = RandRange(100, 500); T.ty = RandRange(50, 400);

		for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		{
			ir[i] = TruthIr(T, targets[i]);
			ir[i].x += Gauss() * 1.0; // about a camera unit of aiming error per shot
			ir[i].y += Gauss() * 1.0;
		}

		ZapperAimFitResult r = ZapperAim_Calibrate(ir, targets, pw, ph);
		if(r.status != ZapperAimFitStatus::OK)
		{
			CHECK(false, "trial %d status %d (centre %.2f, rms %.2f, tol %.2f)", trial, (int)r.status, r.centerError, r.rms, r.tolerance);
			continue;
		}
		okCount++;
		CHECK(fabs(r.tiltDegrees) < 6.0, "tilt %f", r.tiltDegrees);

		for(int gy = 0; gy <= 10; gy++)
			for(int gx = 0; gx <= 10; gx++)
			{
				ZapperAimPoint c = { px + pw * gx / 10.0, py + ph * gy / 10.0 };
				ZapperAimPoint i = TruthIr(T, c);
				double ox, oy;
				ZapperAim_Apply(r.profile, i.x, i.y, &ox, &oy);
				worstGrid = fmax(worstGrid, hypot(ox - c.x, oy - c.y));
			}
	}
	CHECK(okCount == 500, "ok %d/500", okCount);
	// A camera unit of noise is 1-3 canvas units at these scales; the fit should stay within a few NES pixels
	CHECK(worstGrid < 12.0, "worst grid error %.2f canvas units", worstGrid);
	printf("  tilt/noise: %d/500 fitted, worst error anywhere on the picture %.2f canvas units\n", okCount, worstGrid);
}

// A perspective setup (the IR reading a projective function of the aim, different scales, offsets, a tilt):
// recovered exactly, everywhere on the picture, from the five shots
struct Homography { double m[9]; };
static ZapperAimPoint ApplyH(const Homography & H, ZapperAimPoint p)
{
	const double w = H.m[6] * p.x + H.m[7] * p.y + H.m[8];
	return { (H.m[0] * p.x + H.m[1] * p.y + H.m[2]) / w, (H.m[3] * p.x + H.m[4] * p.y + H.m[5]) / w };
}
static void TestPerspectiveExact()
{
	double px, py, pw, ph;
	Picture(&px, &py, &pw, &ph);
	ZapperAimPoint targets[ZAPPER_AIM_SHOTS], ir[ZAPPER_AIM_SHOTS];
	ZapperAim_TargetPositions(px, py, pw, ph, targets);
	double worstAll = 0;
	for(int trial = 0; trial < 200; trial++)
	{
		const double ang = RandRange(-3, 3) * M_PI / 180.0, sx = RandRange(0.5, 1.2), sy = RandRange(0.5, 1.2);
		Homography G = { { sx * cos(ang), -sy * sin(ang), RandRange(150, 450), sx * sin(ang), sy * cos(ang), RandRange(80, 350),
			RandRange(-2.5e-4, 2.5e-4), RandRange(-2.5e-4, 2.5e-4), 1.0 } };
		for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
			ir[i] = ApplyH(G, targets[i]);
		ZapperAimFitResult r = ZapperAim_Calibrate(ir, targets, pw, ph);
		if(r.status != ZapperAimFitStatus::OK)
		{
			CHECK(false, "perspective trial %d: status %d", trial, (int)r.status);
			continue;
		}
		CHECK(r.centerError < 1e-6, "perspective centre check %g", r.centerError);
		for(int gy = 0; gy <= 16; gy++)
			for(int gx = 0; gx <= 16; gx++)
			{
				ZapperAimPoint c = { px + pw * gx / 16.0, py + ph * gy / 16.0 };
				ZapperAimPoint i = ApplyH(G, c);
				double ox, oy;
				CHECK(ZapperAim_Apply(r.profile, i.x, i.y, &ox, &oy), "apply");
				worstAll = fmax(worstAll, hypot(ox - c.x, oy - c.y));
			}
	}
	CHECK(worstAll < 1e-5, "perspective worst %g", worstAll);
	printf("  perspective setups: worst error anywhere on the picture %.2g canvas units\n", worstAll);
}

// What the Wii Remote's camera sees when the player turns it to aim at a point on the TV: the sensor bar's image,
// through a pinhole camera that yaws and pitches (libogc takes out the roll). Not exactly any 2D map; the affine fit
// misses the stretch toward the edges, the perspective fit follows it.
struct Room
{
	double tvWidth;		// metres, the picture's width on the canvas (640) is this
	double distance;	// from the TV
	double offX, offY;	// where the player sits, off the picture's centre (metres, + right, + down)
	double barY;		// the sensor bar, above (-) the picture's centre
	double focal;		// camera pixels per unit tangent
};
static ZapperAimPoint CameraSees(const Room & room, ZapperAimPoint canvas)
{
	const double k = room.tvWidth / 640.0;
	const double Q[3] = { (canvas.x - 320) * k, (canvas.y - 240) * k, 0 };	// the aimed point (x right, y down, z toward the player)
	const double P[3] = { room.offX, room.offY, room.distance };			// the remote
	const double S[3] = { 0, room.barY, 0 };								// the sensor bar
	double f[3] = { Q[0] - P[0], Q[1] - P[1], Q[2] - P[2] };
	double n = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	for(double & c : f) c /= n;
	// camera right = forward x world-down... kept level (no roll): right is horizontal
	double r[3] = { -f[2], 0, f[0] };
	n = sqrt(r[0] * r[0] + r[2] * r[2]);
	for(double & c : r) c /= n;
	const double d[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] }; // down = right x forward
	const double v[3] = { S[0] - P[0], S[1] - P[1], S[2] - P[2] };
	const double xc = v[0] * r[0] + v[1] * r[1] + v[2] * r[2];
	const double yc = v[0] * d[0] + v[1] * d[1] + v[2] * d[2];
	const double zc = v[0] * f[0] + v[1] * f[1] + v[2] * f[2];
	// turning right moves the bar's image left; libogc reports it so that aiming right is +x, as is this
	return { 512 - room.focal * xc / zc, 384 - room.focal * yc / zc };
}
static void TestPointingModel()
{
	double px, py, pw, ph;
	Picture(&px, &py, &pw, &ph);
	ZapperAimPoint targets[ZAPPER_AIM_SHOTS], ir[ZAPPER_AIM_SHOTS];
	ZapperAim_TargetPositions(px, py, pw, ph, targets);
	const Room rooms[] = {
		{ 1.2, 2.5, 0.0, 0.3, -0.42, 1300 },	// a 55" TV from the couch, in front
		{ 1.2, 1.8, 0.5, 0.4, -0.42, 1300 },	// closer, and off to one side
		{ 1.8, 2.0, -0.5, 0.2, 0.55, 1300 },	// a big TV, sensor bar below, other side
		{ 0.9, 3.0, 0.2, 0.0, -0.33, 1300 },	// a small TV from across the room
	};
	for(const Room & room : rooms)
	{
		for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
			ir[i] = CameraSees(room, targets[i]);
		ZapperAimFitResult r = ZapperAim_Calibrate(ir, targets, pw, ph);
		ZapperAimProfile affine;
		ZapperAim_FitAffine(ir, targets, ZAPPER_AIM_SHOTS, &affine);
		CHECK(r.status == ZapperAimFitStatus::OK, "room %.1fm off %.1f: status %d (centre %.1f)", room.distance, room.offX, (int)r.status, r.centerError);
		double worstP = 0, worstA = 0, minW = 1e9, maxW = -1e9;
		for(int gy = 0; gy <= 16; gy++)
			for(int gx = 0; gx <= 16; gx++)
			{
				ZapperAimPoint c = { px + pw * gx / 16.0, py + ph * gy / 16.0 };
				ZapperAimPoint i = CameraSees(room, c);
				double ox, oy;
				if(ZapperAim_Apply(r.profile, i.x, i.y, &ox, &oy))
					worstP = fmax(worstP, hypot(ox - c.x, oy - c.y));
				else
					worstP = INFINITY;
				ZapperAim_Apply(affine, i.x, i.y, &ox, &oy);
				worstA = fmax(worstA, hypot(ox - c.x, oy - c.y));
			}
		for(double x = 0; x <= ZAPPER_AIM_IR_WIDTH; x += ZAPPER_AIM_IR_WIDTH)
			for(double y = 0; y <= ZAPPER_AIM_IR_HEIGHT; y += ZAPPER_AIM_IR_HEIGHT)
			{
				const double w = r.profile.px * x + r.profile.py * y + 1;
				minW = fmin(minW, w); maxW = fmax(maxW, w);
			}
		CHECK(worstP < 0.7 * worstA, "perspective should clearly beat affine: %.2f vs %.2f", worstP, worstA);
		CHECK(worstP < 20.0, "perspective worst %.2f canvas units (whole picture, edges past the targets included)", worstP);
		printf("  room %.1f m, %+.1f m off centre: worst error affine %5.2f, perspective %5.2f canvas units (w %.2f..%.2f)\n",
			room.distance, room.offX, worstA, worstP, minW, maxW);
	}

	// Over many rooms (32" to 90" TVs, 1.5 to 3.5 m away, up to 0.7 m off to the side, sensor bar above or below)
	// with a canvas unit or so of aiming noise per shot: the worst error inside the targets, perspective against affine
	const int N = 1000;
	static double errA[N], errP[N];
	int fitted = 0;
	for(int k = 0; k < N; k++)
	{
		Room room = { RandRange(0.8, 2.0), RandRange(1.5, 3.5), RandRange(-0.7, 0.7), RandRange(-0.1, 0.6),
			(Rand01() < 0.5 ? -1 : 1) * RandRange(0.35, 0.6), 1300 };
		for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		{
			ir[i] = CameraSees(room, targets[i]);
			ir[i].x += Gauss();
			ir[i].y += Gauss();
		}
		ZapperAimProfile P, A;
		if(!ZapperAim_FitPerspective(ir, targets, ZAPPER_AIM_SHOTS, &P) || !ZapperAim_FitAffine(ir, targets, ZAPPER_AIM_SHOTS, &A))
			continue;
		double wp = 0, wa = 0;
		for(int gy = 2; gy <= 14; gy++)
			for(int gx = 2; gx <= 14; gx++)
			{
				ZapperAimPoint c = { px + pw * gx / 16.0, py + ph * gy / 16.0 };
				ZapperAimPoint i = CameraSees(room, c);
				double ox, oy;
				if(ZapperAim_Apply(P, i.x, i.y, &ox, &oy)) wp = fmax(wp, hypot(ox - c.x, oy - c.y)); else wp = INFINITY;
				ZapperAim_Apply(A, i.x, i.y, &ox, &oy); wa = fmax(wa, hypot(ox - c.x, oy - c.y));
			}
		errP[fitted] = wp;
		errA[fitted] = wa;
		fitted++;
	}
	std::sort(errA, errA + fitted);
	std::sort(errP, errP + fitted);
	const double medA = errA[fitted / 2], medP = errP[fitted / 2];
	const double p90A = errA[fitted * 9 / 10], p90P = errP[fitted * 9 / 10];
	CHECK(fitted == N, "fitted %d of %d", fitted, N);
	CHECK(medP < 0.75 * medA && p90P < 0.75 * p90A, "perspective median %.2f / 90%% %.2f vs affine %.2f / %.2f", medP, p90P, medA, p90A);
	printf("  %d random rooms, worst error inside the targets: affine median %.1f, 90%% %.1f; perspective median %.1f, 90%% %.1f\n",
		N, medA, p90A, medP, p90P);
}

// Precise: the curved fitter recovers a curved map exactly, and over many rooms the nine-shot calibration follows a
// real remote's aim closer than the five-shot one
static void ApplyCurveTruth(const double * ax, const double * ay, double x, double y, double * X, double * Y)
{
	const double u = (x - 512) / 512.0, v = (y - 384) / 512.0;
	const double f[6] = { 1, u, v, u * u, u * v, v * v };
	*X = *Y = 0;
	for(int k = 0; k < 6; k++) { *X += ax[k] * f[k]; *Y += ay[k] * f[k]; }
}
static void TestPrecise()
{
	// a) the fitter, exactly
	double worst = 0;
	for(int trial = 0; trial < 200; trial++)
	{
		const double ax[6] = { RandRange(250, 390), RandRange(450, 700), RandRange(-20, 20), RandRange(-40, 40), RandRange(-30, 30), RandRange(-40, 40) };
		const double ay[6] = { RandRange(170, 310), RandRange(-20, 20), RandRange(450, 700), RandRange(-40, 40), RandRange(-30, 30), RandRange(-40, 40) };
		ZapperAimPoint ir[9], cv[9];
		for(int i = 0; i < 9; i++)
		{
			ir[i] = { RandRange(200, 820), RandRange(150, 620) };
			ApplyCurveTruth(ax, ay, ir[i].x, ir[i].y, &cv[i].x, &cv[i].y);
		}
		ZapperAimProfile p;
		if(!ZapperAim_FitCurved(ir, cv, 9, &p)) { CHECK(false, "curved fit failed"); continue; }
		for(int k = 0; k < 50; k++)
		{
			const double x = RandRange(0, 1024), y = RandRange(0, 768);
			double X, Y, ex, ey;
			ApplyCurveTruth(ax, ay, x, y, &ex, &ey);
			CHECK(ZapperAim_Apply(p, x, y, &X, &Y), "apply");
			worst = fmax(worst, hypot(X - ex, Y - ey));
		}
	}
	CHECK(worst < 1e-6, "curved fit worst %g", worst);
	printf("  curved fits: worst error anywhere in the camera's view %.2g canvas units\n", worst);

	// b) the layout: the centre first, the same corners as Quick, all inside the picture
	double px, py, pw, ph;
	Picture(&px, &py, &pw, &ph);
	ZapperAimPoint quick[ZAPPER_AIM_MAX_SHOTS], precise[ZAPPER_AIM_MAX_SHOTS];
	CHECK(ZapperAim_TargetLayout(ZapperAimMode::QUICK, px, py, pw, ph, quick) == ZAPPER_AIM_SHOTS, "quick count");
	CHECK(ZapperAim_TargetLayout(ZapperAimMode::PRECISE, px, py, pw, ph, precise) == ZAPPER_AIM_PRECISE_SHOTS, "precise count");
	CHECK(precise[0].x == quick[0].x && precise[0].y == quick[0].y, "centre first");
	CHECK(precise[1].x == quick[ZAPPER_AIM_UPPER_LEFT].x && precise[3].x == quick[ZAPPER_AIM_UPPER_RIGHT].x &&
		precise[5].y == quick[ZAPPER_AIM_LOWER_RIGHT].y && precise[7].x == quick[ZAPPER_AIM_LOWER_LEFT].x, "same corners");
	for(int i = 0; i < 9; i++)
		CHECK(precise[i].x > px && precise[i].x < px + pw && precise[i].y > py && precise[i].y < py + ph, "target %d inside", i);

	// c) many rooms, a canvas unit or so of aiming noise: Precise against Quick, inside the targets and out to the edges
	const int N = 1000;
	static double inQ[N], inP[N], wholeP[N], wholeQ[N];
	int okP = 0, okQ = 0, n = 0, foldRejects = 0;
	for(int k = 0; k < N; k++)
	{
		Room room = { RandRange(0.8, 2.0), RandRange(1.5, 3.5), RandRange(-0.7, 0.7), RandRange(-0.1, 0.6),
			(Rand01() < 0.5 ? -1 : 1) * RandRange(0.35, 0.6), 1300 };
		ZapperAimPoint irQ[ZAPPER_AIM_MAX_SHOTS], irP[ZAPPER_AIM_MAX_SHOTS];
		for(int i = 0; i < ZAPPER_AIM_SHOTS; i++) { irQ[i] = CameraSees(room, quick[i]); irQ[i].x += Gauss(); irQ[i].y += Gauss(); }
		for(int i = 0; i < 9; i++) { irP[i] = CameraSees(room, precise[i]); irP[i].x += Gauss(); irP[i].y += Gauss(); }
		ZapperAimFitResult rQ = ZapperAim_Calibrate(ZapperAimMode::QUICK, irQ, quick, pw, ph);
		ZapperAimFitResult rP = ZapperAim_Calibrate(ZapperAimMode::PRECISE, irP, precise, pw, ph);
		if(rQ.status == ZapperAimFitStatus::OK) okQ++;
		if(rP.status == ZapperAimFitStatus::OK) okP++;
		else if(rP.status == ZapperAimFitStatus::DEGENERATE) foldRejects++;
		if(rQ.status != ZapperAimFitStatus::OK || rP.status != ZapperAimFitStatus::OK)
			continue;
		CHECK(rP.profile.shots == 9 && rQ.profile.shots == 5, "shots recorded");
		CHECK(ZapperAim_IsUsable(rP.profile), "a Precise result is usable when loaded again");
		double iq = 0, ip = 0, wq = 0, wp = 0;
		for(int gy = 0; gy <= 16; gy++)
			for(int gx = 0; gx <= 16; gx++)
			{
				ZapperAimPoint c = { px + pw * gx / 16.0, py + ph * gy / 16.0 };
				ZapperAimPoint i = CameraSees(room, c);
				double ox, oy;
				ZapperAim_Apply(rQ.profile, i.x, i.y, &ox, &oy);
				const double eq = hypot(ox - c.x, oy - c.y);
				ZapperAim_Apply(rP.profile, i.x, i.y, &ox, &oy);
				const double ep = hypot(ox - c.x, oy - c.y);
				wq = fmax(wq, eq); wp = fmax(wp, ep);
				if(gx >= 2 && gx <= 14 && gy >= 2 && gy <= 14) { iq = fmax(iq, eq); ip = fmax(ip, ep); }
			}
		inQ[n] = iq; inP[n] = ip; wholeQ[n] = wq; wholeP[n] = wp; n++;
	}
	std::sort(inQ, inQ + n); std::sort(inP, inP + n); std::sort(wholeQ, wholeQ + n); std::sort(wholeP, wholeP + n);
	CHECK(inP[n / 2] < 0.7 * inQ[n / 2] && inP[n * 9 / 10] < 0.7 * inQ[n * 9 / 10], "Precise should clearly beat Quick inside: %.1f/%.1f vs %.1f/%.1f",
		inP[n / 2], inP[n * 9 / 10], inQ[n / 2], inQ[n * 9 / 10]);
	CHECK(wholeP[n * 9 / 10] < wholeQ[n * 9 / 10], "and out to the edges: %.1f vs %.1f", wholeP[n * 9 / 10], wholeQ[n * 9 / 10]);
	CHECK(okP >= okQ, "Precise accepts at least as many honest calibrations: %d vs %d", okP, okQ);
	CHECK(foldRejects <= N / 100, "an honest Precise calibration is rarely called implausible: %d of %d", foldRejects, N);
	printf("  %d rooms: accepted Quick %d, Precise %d (implausible %d); worst error inside the targets Quick median %.1f / 90%% %.1f, "
		"Precise %.1f / %.1f; whole picture 90%% Quick %.1f, Precise %.1f\n", N, okQ, okP, foldRejects,
		inQ[n / 2], inQ[n * 9 / 10], inP[n / 2], inP[n * 9 / 10], wholeQ[n * 9 / 10], wholeP[n * 9 / 10]);

	// d) refused: all at one spot, mirrored, a shot at the wrong target, too few points
	const Truth T = { 0.8, 0.0, 0.0, 0.8, 300.0, 200.0 };
	ZapperAimPoint ir[9];
	for(int i = 0; i < 9; i++) ir[i] = { 512, 384 };
	CHECK(ZapperAim_Calibrate(ZapperAimMode::PRECISE, ir, precise, pw, ph).status == ZapperAimFitStatus::DEGENERATE, "precise, one spot");
	for(int i = 0; i < 9; i++) { ir[i] = TruthIr(T, precise[i]); ir[i].x = 1024 - ir[i].x; }
	CHECK(ZapperAim_Calibrate(ZapperAimMode::PRECISE, ir, precise, pw, ph).status == ZapperAimFitStatus::DEGENERATE, "precise, mirrored");
	for(int i = 0; i < 9; i++) ir[i] = TruthIr(T, precise[i]);
	CHECK(ZapperAim_Calibrate(ZapperAimMode::PRECISE, ir, precise, pw, ph).status == ZapperAimFitStatus::OK, "precise, affine setup");
	ir[4].y += 60; // the right-hand target fired well below it
	CHECK(ZapperAim_Calibrate(ZapperAimMode::PRECISE, ir, precise, pw, ph).status != ZapperAimFitStatus::OK, "precise, a wild shot");
	for(int i = 0; i < 9; i++) ir[i] = TruthIr(T, precise[i]);
	ir[0].x += 40; // the centre check
	CHECK(ZapperAim_Calibrate(ZapperAimMode::PRECISE, ir, precise, pw, ph).status == ZapperAimFitStatus::CENTER_MISSED, "precise, centre missed");
	ZapperAimProfile p;
	CHECK(!ZapperAim_FitCurved(ir, precise, 5, &p), "curved needs six");
}

// Degenerate sets: every one is refused, none produces a profile
static void TestDegenerate()
{
	double px, py, pw, ph;
	Picture(&px, &py, &pw, &ph);
	ZapperAimPoint targets[ZAPPER_AIM_SHOTS], ir[ZAPPER_AIM_SHOTS];
	ZapperAim_TargetPositions(px, py, pw, ph, targets);
	const Truth T = { 0.8, 0.0, 0.0, 0.8, 300.0, 200.0 };

	// a) all five shots at the same spot (the remote never moved)
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = { 512.0, 384.0 };
	ZapperAimFitResult r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::DEGENERATE, "same spot: status %d", (int)r.status);
	CHECK(!r.profile.valid, "same spot: no profile");

	// b) corners collinear (all along one line)
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = { 300.0 + 40.0 * i, 200.0 + 30.0 * i };
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::DEGENERATE, "collinear: status %d", (int)r.status);

	// c) left and right swapped (mirrored)
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	std::swap(ir[ZAPPER_AIM_UPPER_LEFT], ir[ZAPPER_AIM_UPPER_RIGHT]);
	std::swap(ir[ZAPPER_AIM_LOWER_LEFT], ir[ZAPPER_AIM_LOWER_RIGHT]);
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::DEGENERATE, "mirrored: status %d", (int)r.status);

	// d) top and bottom swapped
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	std::swap(ir[ZAPPER_AIM_UPPER_LEFT], ir[ZAPPER_AIM_LOWER_LEFT]);
	std::swap(ir[ZAPPER_AIM_UPPER_RIGHT], ir[ZAPPER_AIM_LOWER_RIGHT]);
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::DEGENERATE, "flipped: status %d", (int)r.status);

	// e) one axis barely moves (the remote only swept sideways): implausible anisotropy
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
	{
		ir[i] = TruthIr(T, targets[i]);
		ir[i].y = 384.0 + (ir[i].y - 384.0) * 0.05;
	}
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::DEGENERATE, "flat: status %d", (int)r.status);

	// f) NaN in a reading
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	ir[ZAPPER_AIM_LOWER_RIGHT].x = NAN;
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status != ZapperAimFitStatus::OK, "nan: status %d", (int)r.status);

	// g) one corner fired at the wrong place: a perspective map still passes through four points, so it is the
	//    centre check (or the map being implausible) that catches it
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	ir[ZAPPER_AIM_LOWER_RIGHT].x -= 150;
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status != ZapperAimFitStatus::OK, "bad corner: status %d (centre %.1f)", (int)r.status, r.centerError);
	// ...and a smaller slip of one corner too
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	ir[ZAPPER_AIM_UPPER_RIGHT].y += 40;
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status != ZapperAimFitStatus::OK, "slipped corner: status %d (centre %.1f)", (int)r.status, r.centerError);

	// g2) two corners swapped diagonally (shot out of order): a twisted map
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	std::swap(ir[ZAPPER_AIM_UPPER_LEFT], ir[ZAPPER_AIM_LOWER_RIGHT]);
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status != ZapperAimFitStatus::OK, "diagonal swap: status %d", (int)r.status);

	// h) the corners are fine, the centre shot is well off: the check rejects it, Retry is offered
	for(int i = 0; i < ZAPPER_AIM_SHOTS; i++)
		ir[i] = TruthIr(T, targets[i]);
	ir[ZAPPER_AIM_CENTER].x += 40; // 50 canvas units at this scale
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::CENTER_MISSED, "centre miss: status %d", (int)r.status);
	CHECK(fabs(r.centerError - 50.0) < 1e-6, "centre error %f", r.centerError);

	// ...and a centre shot just inside the tolerance passes
	ir[ZAPPER_AIM_CENTER] = TruthIr(T, targets[ZAPPER_AIM_CENTER]);
	ir[ZAPPER_AIM_CENTER].x += (r.tolerance * 0.9) * 0.8;
	r = ZapperAim_Calibrate(ir, targets, pw, ph);
	CHECK(r.status == ZapperAimFitStatus::OK, "near-miss centre: status %d", (int)r.status);

	// The direct fitters refuse too few, coincident or collinear points
	ZapperAimProfile p;
	CHECK(!ZapperAim_FitAffine(ir, targets, 2, &p), "two points");
	ZapperAimPoint same[4] = { {1, 1}, {1, 1}, {1, 1}, {1, 1} };
	CHECK(!ZapperAim_FitAffine(same, targets, 3, &p), "coincident");
	CHECK(!ZapperAim_FitPerspective(ir, targets, 3, &p), "perspective needs four");
	CHECK(!ZapperAim_FitPerspective(same, targets, 4, &p), "perspective, coincident");
	ZapperAimPoint line[4] = { {100, 100}, {200, 200}, {300, 300}, {400, 100} };
	CHECK(!ZapperAim_FitPerspective(line, &targets[1], 4, &p), "perspective, three in a line");
}

static void TestUsable()
{
	ZapperAimProfile p = { true, 1.14, 0.0, -100.0, 0.0, 1.14, -50.0, 0.0, 0.0, { 0, 0, 0 }, { 0, 0, 0 }, 0 };
	CHECK(ZapperAim_IsUsable(p), "plain");
	p.valid = false;
	CHECK(!ZapperAim_IsUsable(p), "not marked valid");
	ZapperAimProfile z;
	memset(&z, 0, sizeof(z));
	CHECK(!ZapperAim_IsUsable(z), "zeroed (a fresh settings file)");
	z.valid = true;
	CHECK(!ZapperAim_IsUsable(z), "valid flag but zero matrix");
	ZapperAimProfile inf = { true, INFINITY, 0, 0, 0, 1, 0, 0, 0, { 0, 0, 0 }, { 0, 0, 0 }, 0 };
	CHECK(!ZapperAim_IsUsable(inf), "infinite");
	ZapperAimProfile neg = { true, -1.1, 0, 700, 0, 1.1, 0, 0, 0, { 0, 0, 0 }, { 0, 0, 0 }, 0 };
	CHECK(!ZapperAim_IsUsable(neg), "mirrored");
	// a mild perspective is fine; one whose horizon falls inside the camera's view (the map folds there) is not,
	// nor is one that swings wildly across it
	ZapperAimProfile mild = { true, 1.14, 0.0, -100.0, 0.0, 1.14, -50.0, 1.5e-4, -0.8e-4, { 0, 0, 0 }, { 0, 0, 0 }, 0 };
	CHECK(ZapperAim_IsUsable(mild), "mild perspective");
	ZapperAimProfile horizon = mild;
	horizon.px = -1.2e-3; // w = 1 - 1.2e-3 * x reaches 0 at x = 833
	CHECK(!ZapperAim_IsUsable(horizon), "horizon inside the view");
	ZapperAimProfile wild = mild;
	wild.px = 4e-3; // w from 1 to 5 across the view
	CHECK(!ZapperAim_IsUsable(wild), "wild perspective");
	double x, y;
	CHECK(!ZapperAim_Apply(horizon, 900, 384, &x, &y), "no aim past the horizon");
	// a mild curve is fine; one that bends the aim further than the canvas is wide, or folds the map within the
	// camera's view, is not
	ZapperAimProfile curved = p;
	curved.valid = true;
	curved.kx[0] = 20; curved.ky[2] = -15; curved.kx[1] = 8;
	CHECK(ZapperAim_IsUsable(curved), "mild curve");
	ZapperAimProfile bent = curved;
	bent.kx[0] = 900;
	CHECK(!ZapperAim_IsUsable(bent), "curve bends too far");
	ZapperAimProfile folded = curved;
	folded.kx[0] = -500; // d/du of k u^2 cancels the slope (583 canvas per unit u) before the view's edge
	CHECK(!ZapperAim_IsUsable(folded), "curve folds the map within the view");
}

static void TestMedianWindow()
{
	ZapperAimSampleWindow w;
	ZapperAimPoint out;
	double spread;

	// nothing yet
	CHECK(w.capture(&out) == ZapperAimSampleWindow::Result::LOST_TRACKING, "empty window");

	// eight steady readings, with one wild outlier the median ignores, then the press frame (which is
	// left out, however far the trigger pull jerked it)
	const float xs[8] = { 400, 401, 399, 400, 402, 400, 401, 412 };
	const float ys[8] = { 300, 300, 301, 299, 300, 302, 300, 300 };
	for(int i = 0; i < 8; i++)
		w.push({ xs[i], ys[i], true });
	w.push({ 900, 900, true }); // the press frame
	CHECK(w.capture(&out, &spread) == ZapperAimSampleWindow::Result::OK, "steady");
	CHECK(fabs(out.x - 400.5) < 1e-9 && fabs(out.y - 300.0) < 1e-9, "median %f %f", out.x, out.y);
	CHECK(spread < 12.0, "spread %f", spread);

	// tracking lost for most of the window
	w.clear();
	for(int i = 0; i < 8; i++)
		w.push({ 400, 300, i < 3 });
	w.push({ 400, 300, true });
	CHECK(w.capture(&out) == ZapperAimSampleWindow::Result::LOST_TRACKING, "lost");

	// exactly the minimum valid
	w.clear();
	for(int i = 0; i < 8; i++)
		w.push({ 400.0f + i, 300, i >= 3 });
	w.push({ 0, 0, false });
	CHECK(w.capture(&out) == ZapperAimSampleWindow::Result::OK, "five of eight valid");
	CHECK(fabs(out.x - 405.0) < 1e-9, "median of 403..407 = %f", out.x);

	// sweeping across the screen while firing
	w.clear();
	for(int i = 0; i < 8; i++)
		w.push({ 300.0f + 15.0f * i, 300, true });
	w.push({ 420, 300, true });
	CHECK(w.capture(&out) == ZapperAimSampleWindow::Result::UNSTEADY, "unsteady");

	// old readings fall out of the window
	w.clear();
	for(int i = 0; i < 30; i++)
		w.push({ 100, 100, false });
	for(int i = 0; i < 8; i++)
		w.push({ 250, 260, true });
	w.push({ 0, 0, false });
	CHECK(w.capture(&out) == ZapperAimSampleWindow::Result::OK && out.x == 250 && out.y == 260, "ring wraps");
}

int main()
{
	printf("zapperaim host tests\n");
	TestTargets();
	TestSyntheticExact();
	TestSyntheticTiltNoise();
	TestPerspectiveExact();
	TestPointingModel();
	TestPrecise();
	TestDegenerate();
	TestUsable();
	TestMedianWindow();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
