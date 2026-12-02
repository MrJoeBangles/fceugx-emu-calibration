/****************************************************************************
 * FCE Ultra GX
 *
 * zapperaim.h
 *
 * Zapper sight calibration: a 2D map from the Wii Remote's IR camera position
 * (libogc's smoothed ir.sx/ir.sy, before the stock pointer's aspect scaling
 * and bounds check) to the UI canvas - the space mapPointerToFrame() takes -
 * fitted from shots at known targets, so horizontal and vertical scale,
 * offset, a small tilt, and the way the aim stretches toward the picture's
 * edges (the camera sees the aim move as the tangent of the angle turned, and
 * the player may sit off to one side) are all corrected.
 *
 *   Quick:   five targets, a perspective map (a homography)
 *   Precise: nine targets (3x3), a curved map (a quadratic in each axis),
 *            which follows the stretch more closely; the extra shots are
 *            what let it be fitted reliably
 *
 * Platform-agnostic: no libogc, no GUI. The menu builds the wizard on top.
 ***************************************************************************/
#pragma once

//! The saved calibration:
//!   canvasX = (xx * irX + xy * irY + x0) / w  +  kx[0] u^2 + kx[1] u v + kx[2] v^2
//!   canvasY = (yx * irX + yy * irY + y0) / w  +  ky[0] u^2 + ky[1] u v + ky[2] v^2
//!   w = px * irX + py * irY + 1,   u = (irX - 512) / 512,   v = (irY - 384) / 512
//! Quick fits the perspective part (kx = ky = 0); Precise the curved one (px = py = 0). With all of px, py, kx, ky 0
//! it is an affine map, which is what an earlier version saved.
struct ZapperAimProfile
{
	bool	valid;
	double	xx, xy, x0;
	double	yx, yy, y0;
	double	px, py;
	double	kx[3], ky[3];
	int		shots;	//!< targets shot for it (5 Quick, 9 Precise); 0 when not known
};

enum class ZapperAimMode { QUICK, PRECISE };

struct ZapperAimPoint
{
	double x, y;
};

//! Quick's five shots, in the order they are taken
enum
{
	ZAPPER_AIM_CENTER = 0,
	ZAPPER_AIM_UPPER_LEFT,
	ZAPPER_AIM_UPPER_RIGHT,
	ZAPPER_AIM_LOWER_LEFT,
	ZAPPER_AIM_LOWER_RIGHT,
	ZAPPER_AIM_SHOTS
};

//! Precise shoots the centre first too, then the edges clockwise from the upper left: upper left, top, upper right,
//! right, lower right, bottom, lower left, left
#define ZAPPER_AIM_PRECISE_SHOTS 9
#define ZAPPER_AIM_MAX_SHOTS 9

//! Corner targets sit this far in from the edges of the visible picture
#define ZAPPER_AIM_CORNER_INSET 0.10

//! The IR camera's picture, in the units of ir.sx/ir.sy
#define ZAPPER_AIM_IR_WIDTH 1024.0
#define ZAPPER_AIM_IR_HEIGHT 768.0

enum class ZapperAimFitStatus
{
	OK,
	DEGENERATE,		//!< the shots do not span the picture, or give an implausible map (folded, mirrored, wild scale)
	INCONSISTENT,	//!< the shots together do not agree with any map of the mode's kind
	CENTER_MISSED	//!< the other shots give a map, but the center shot (the independent check) is too far off it
};

struct ZapperAimFitResult
{
	ZapperAimFitStatus status;
	ZapperAimProfile profile;	//!< the final fit (every shot) - valid only when status is OK
	double centerErrX;			//!< center shot against the fit of the others, canvas units
	double centerErrY;
	double centerError;			//!< length of (centerErrX, centerErrY)
	double rms;					//!< residual of the final fit, canvas units
	double tolerance;			//!< what centerError and rms were held to, canvas units
	double scaleX, scaleY;		//!< canvas units per IR unit along each axis, at the center shot (final fit)
	double tiltDegrees;			//!< rotation part of the final fit, at the center shot
};

/**
 * Where the five targets go: the centre of the visible picture, then its corners ZAPPER_AIM_CORNER_INSET in from
 * each edge. (x, y, w, h) is the visible picture's rect on the canvas.
 */
void ZapperAim_TargetPositions(double x, double y, double w, double h, ZapperAimPoint out[ZAPPER_AIM_SHOTS]);

/** A mode's targets, in the order they are shot (the centre always first): Quick's as above, Precise's a 3x3 grid with
 *  the same corners. Returns how many. */
int ZapperAim_TargetLayout(ZapperAimMode mode, double x, double y, double w, double h, ZapperAimPoint out[ZAPPER_AIM_MAX_SHOTS]);

/** Least-squares affine fit of canvas = A * ir + t over count (>= 3) pairs. False if the IR points are collinear. */
bool ZapperAim_FitAffine(const ZapperAimPoint * ir, const ZapperAimPoint * canvas, int count, ZapperAimProfile * out);

/**
 * Perspective fit over count (>= 4) pairs: exact through four, the least-squares fit of the on-screen error
 * through more. False if no map fits (three of the IR points in a line, for one).
 */
bool ZapperAim_FitPerspective(const ZapperAimPoint * ir, const ZapperAimPoint * canvas, int count, ZapperAimProfile * out);

/** Curved fit (a quadratic in u and v for each axis) over count (>= 6) pairs, by least squares. False if the IR points
 *  don't pin it down (too few, or all along a line or a conic). */
bool ZapperAim_FitCurved(const ZapperAimPoint * ir, const ZapperAimPoint * canvas, int count, ZapperAimProfile * out);

/** Maps an IR camera position through the profile. False where the map is undefined (it never is inside the camera's view for a usable profile). */
bool ZapperAim_Apply(const ZapperAimProfile & p, double irX, double irY, double * canvasX, double * canvasY);

/** The profile is marked valid, finite, and a plausible pointer map (see zapperaim.cpp). Stock aiming otherwise. */
bool ZapperAim_IsUsable(const ZapperAimProfile & p);

/**
 * The whole calibration: fits every shot but the centre, checks the centre shot against that fit, then fits them all.
 * ir[] and targets[] are in the mode's order (ZapperAim_TargetLayout()). pictureW/H is the visible picture's size on
 * the canvas, which the tolerances scale with.
 */
ZapperAimFitResult ZapperAim_Calibrate(ZapperAimMode mode, const ZapperAimPoint * ir, const ZapperAimPoint * targets,
	double pictureW, double pictureH);

//! Quick, the five shots
inline ZapperAimFitResult ZapperAim_Calibrate(const ZapperAimPoint * ir, const ZapperAimPoint * targets, double pictureW, double pictureH)
{
	return ZapperAim_Calibrate(ZapperAimMode::QUICK, ir, targets, pictureW, pictureH);
}

/****************************************************************************
 * Capture: one reading per frame, the median of the readings just before the
 * trigger is pulled (the pull itself can jerk the remote).
 ***************************************************************************/
struct ZapperAimSample
{
	float	x, y;
	bool	valid;	//!< the sensor bar was tracked in a report that arrived this frame
};

class ZapperAimSampleWindow
{
	public:
		static const int SIZE = 8;		//!< frames looked at before the press (~0.13 s)
		static const int MIN_VALID = 5;	//!< of which at least this many must be valid
		static constexpr double MAX_SPREAD = 16.0; //!< IR units any valid reading may stray from the median

		enum class Result { OK, LOST_TRACKING, UNSTEADY };

		ZapperAimSampleWindow() { clear(); }
		void clear();
		//! Call once per frame, before checking for the press: the newest reading
		void push(const ZapperAimSample & s);
		//! The median of the readings pushed before the latest one (that one is the press frame)
		Result capture(ZapperAimPoint * out, double * spread = nullptr) const;

	private:
		ZapperAimSample ring[SIZE + 1];
		int head;	//!< next slot to write
		int count;
};

/** Component-wise median of the valid samples. False if fewer than minValid are valid. */
bool ZapperAim_Median(const ZapperAimSample * samples, int count, int minValid, ZapperAimPoint * out, double * spread);
