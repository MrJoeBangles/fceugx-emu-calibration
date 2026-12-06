/****************************************************************************
 * FCE Ultra GX
 *
 * zapperholes.cpp
 *
 * Bullet holes for the Zapper Crosshair setting's Bullet Hole option (see
 * zapperholes.h).
 ***************************************************************************/
#include <math.h>

#include "zapperholes.h"

ZapperHoleTracker zapperHoles;

ZapperHoleTracker::ZapperHoleTracker() : rng(0x9E3779B9u), shots(0)
{
	clear();
}

void ZapperHoleTracker::clear()
{
	for(Slot & s : slots)
		s.live = false;
}

void ZapperHoleTracker::seed(uint32_t s)
{
	rng = s ? s : 0x9E3779B9u; // xorshift never leaves 0
}

// xorshift32: plenty for which way round a bullet hole goes
uint32_t ZapperHoleTracker::nextRandom()
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

float ZapperHoleTracker::strength(int ageFrames)
{
	if(ageFrames < 0 || ageFrames >= ZAPPER_HOLE_HOLD_FRAMES + ZAPPER_HOLE_FADE_FRAMES)
		return 0.0f;
	if(ageFrames < ZAPPER_HOLE_HOLD_FRAMES)
		return 1.0f;
	// The fade's frames, 1 to ZAPPER_HOLE_FADE_FRAMES: 6/7, 5/7 ... 1/7 of full for a six-frame fade
	const int step = ageFrames - ZAPPER_HOLE_HOLD_FRAMES + 1;
	return 1.0f - (float)step / (float)(ZAPPER_HOLE_FADE_FRAMES + 1);
}

void ZapperHoleTracker::advance()
{
	for(Slot & s : slots)
	{
		if(!s.live)
			continue;
		s.age++;
		if(strength(s.age) <= 0.0f)
			s.live = false;
	}
}

void ZapperHoleTracker::shoot(int x, int y, int player)
{
	Slot * slot = nullptr;
	for(Slot & s : slots)
	{
		if(!s.live)
		{
			slot = &s;
			break;
		}
		if(!slot || s.order < slot->order)
			slot = &s; // the oldest, in case every slot is in use
	}

	slot->live = true;
	slot->x = x;
	slot->y = y;
	slot->player = player;
	slot->angle = (float)((nextRandom() >> 8) * (6.283185307179586 / 16777216.0)); // 24 bits of a turn
	slot->age = 0;
	slot->order = shots++;
}

int ZapperHoleTracker::visible(ZapperHole * out, int max) const
{
	// The live holes in shot order, oldest first
	const Slot * live[ZAPPER_HOLE_MAX];
	int n = 0;
	for(const Slot & s : slots)
	{
		if(!s.live || strength(s.age) <= 0.0f)
			continue;
		int i = n++;
		for(; i > 0 && live[i - 1]->order > s.order; i--)
			live[i] = live[i - 1];
		live[i] = &s;
	}

	// With room for fewer than all of them, the newest
	const int skip = n > max ? n - max : 0;
	int count = 0;
	for(int i = skip; i < n; i++, count++)
	{
		out[count].x = live[i]->x;
		out[count].y = live[i]->y;
		out[count].angle = live[i]->angle;
		out[count].strength = strength(live[i]->age);
		out[count].player = live[i]->player;
	}
	return count;
}
