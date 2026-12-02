/****************************************************************************
 * FCE Ultra GX
 *
 * zapperholes.h
 *
 * The Zapper Crosshair setting's Bullet Hole option: a bullet hole where each
 * shot went, over the game picture for a moment - long enough to see it
 * against the game's light gun flash - so you can tell how far off the aim
 * was without a crosshair on screen all the time.
 *
 * This keeps track of the holes: where they are, which way round, how
 * strongly they show. pad.cpp reports the shots and the frames going by; the
 * video driver draws what visible() returns. Platform-agnostic.
 ***************************************************************************/
#pragma once

#include <stdint.h>

//! A hole shows at full strength for this long after the shot: the game's light gun flash comes in the frames just
//! after the trigger is pulled. Then it fades out over ZAPPER_HOLE_FADE_MS.
#define ZAPPER_HOLE_HOLD_MS 50.0
#define ZAPPER_HOLE_FADE_MS 20.0

//! The video drivers that draw the holes: Wii's and GameCube's. The Wii U's doesn't, so there the setting is only
//! On or Off.
#if defined(__WIIU__)
#define ZAPPER_HOLES_SUPPORTED 0
#else
#define ZAPPER_HOLES_SUPPORTED 1
#endif

//! Holes on screen at once (more would need shots closer together than the hold)
#define ZAPPER_HOLE_MAX 8

//! The bullet hole art (data/images/bullet_hole.png) is ZAPPER_HOLE_ART_SIZE pixels square, drawn at that size on a
//! 640x480 picture, and its pixel (ZAPPER_HOLE_ART_CENTER, ZAPPER_HOLE_ART_CENTER) - the middle one - goes on the
//! hit point
#define ZAPPER_HOLE_ART_SIZE 39
#define ZAPPER_HOLE_ART_CENTER 19

struct ZapperHole
{
	int x, y;		//!< the framebuffer pixel the Zapper was aimed at for the shot
	float angle;	//!< radians, clockwise on screen; picked at random for each shot
	float strength;	//!< 1 = fully shown, down to 0 as it fades
};

class ZapperHoleTracker
{
	public:
		ZapperHoleTracker();

		//! No holes (a new game, the setting turned off)
		void clear();
		//! Where the random angles start from
		void seed(uint32_t s);
		//! A frame of the game has gone by: every hole is that much older, and gone once it has faded
		void advance(double ms);
		//! A shot this frame, aimed at framebuffer pixel (x, y). With every slot in use, the oldest hole makes way.
		void shoot(int x, int y);
		//! The holes to draw now, oldest first (so the newest is on top). Returns how many.
		int visible(ZapperHole * out, int max) const;

		//! How strongly a hole shows at that age: 1 through the hold, then down to 0 over the fade
		static float strength(double ageMs);

	private:
		struct Slot
		{
			bool live;
			int x, y;
			float angle;
			double age;		//!< ms
			uint32_t order;	//!< which shot it was
		};

		uint32_t nextRandom();

		Slot slots[ZAPPER_HOLE_MAX];
		uint32_t rng;
		uint32_t shots;
};

//! The holes of the game being played: pad.cpp updates them, the video driver draws them
extern ZapperHoleTracker zapperHoles;
