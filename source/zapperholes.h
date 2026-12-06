/****************************************************************************
 * FCE Ultra GX
 *
 * zapperholes.h
 *
 * The Zapper Crosshair setting's Bullet Hole and Red Dot options: a mark
 * where each shot went, over the game picture for a moment - through the
 * game's light gun flash - so you can tell how far off the aim was without a
 * crosshair on screen all the time. (The two differ only in the art.)
 *
 * This keeps track of the holes: where they are, which way round, how
 * strongly they show. pad.cpp reports the shots and the frames going by; the
 * video driver draws what visible() returns. Platform-agnostic.
 ***************************************************************************/
#pragma once

#include <stdint.h>

//! A mark shows at full strength for the shot's frame and the next (ZAPPER_HOLE_HOLD_FRAMES in all), then fades
//! down over ZAPPER_HOLE_FADE_FRAMES more, each a step fainter, and is gone after that. Game frames: the light gun
//! flash comes in the frames just after the trigger is pulled, whatever the frame rate.
#define ZAPPER_HOLE_HOLD_FRAMES 2
#define ZAPPER_HOLE_FADE_FRAMES 6

//! The video drivers that draw the holes: Wii's and GameCube's. The Wii U's doesn't, so there the setting is only
//! On or Off.
#if defined(__WIIU__)
#define ZAPPER_HOLES_SUPPORTED 0
#else
#define ZAPPER_HOLES_SUPPORTED 1
#endif

//! Holes on screen at once, both players' together (more would need shots closer together than the hold)
#define ZAPPER_HOLE_MAX 8

//! The art (data/images/bullet_hole.png, 85x84; data/images/red_dot.png, 34x34) is drawn at its own size on a 640x480
//! picture, with its middle on the hit point

struct ZapperHole
{
	int x, y;		//!< the framebuffer pixel the Zapper was aimed at for the shot
	float angle;	//!< radians, clockwise on screen; picked at random for each shot
	float strength;	//!< 1 = fully shown, down to 0 as it fades
	int player;		//!< whose shot (0 Player 1, 1 Player 2): Player 2's marks are drawn in other colors
};

class ZapperHoleTracker
{
	public:
		ZapperHoleTracker();

		//! No holes (a new game, the setting turned off)
		void clear();
		//! Where the random angles start from
		void seed(uint32_t s);
		//! A frame of the game has gone by: every hole is a frame older, and gone once it has faded
		void advance();
		//! A shot this frame by `player` (0 or 1), aimed at framebuffer pixel (x, y). With every slot in use, the oldest
		//! hole makes way.
		void shoot(int x, int y, int player = 0);
		//! The holes to draw now, oldest first (so the newest is on top). Returns how many.
		int visible(ZapperHole * out, int max) const;

		//! How strongly a hole shows that many frames after its shot: 1 through the hold, then a step fainter each frame
		//! of the fade, then 0
		static float strength(int ageFrames);

	private:
		struct Slot
		{
			bool live;
			int x, y;
			int player;
			float angle;
			int age;		//!< frames since the shot's frame
			uint32_t order;	//!< which shot it was
		};

		uint32_t nextRandom();

		Slot slots[ZAPPER_HOLE_MAX];
		uint32_t rng;
		uint32_t shots;
};

//! The holes of the game being played: pad.cpp updates them, the video driver draws them
extern ZapperHoleTracker zapperHoles;
