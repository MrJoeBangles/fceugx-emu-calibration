/****************************************************************************
 * Host-side checks for the Zapper's bullet holes (source/zapperholes.cpp):
 * how long a mark shows and how it fades, frame by frame;
 * holes that overlap; more shots than slots; the random angles.
 *
 *   tests/run_host_tests.sh
 ***************************************************************************/
#include <math.h>
#include <stdio.h>

#include "../source/zapperholes.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond, ...) do { checks++; if(!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static void TestStrengthCurve()
{
	// Full for the shot's frame and the next, then six steps down, then gone
	const float want[] = { 1.0f, 1.0f, 6.0f/7, 5.0f/7, 4.0f/7, 3.0f/7, 2.0f/7, 1.0f/7, 0.0f, 0.0f };
	printf("  frames after the shot:");
	for(int a = 0; a < 10; a++)
	{
		const float k = ZapperHoleTracker::strength(a);
		printf(" %.2f", k);
		CHECK(fabsf(k - want[a]) < 1e-6f, "frame %d: %.4f, want %.4f", a, k, want[a]);
	}
	printf("\n");
	CHECK(ZapperHoleTracker::strength(-1) == 0.0f && ZapperHoleTracker::strength(1000000) == 0.0f, "nonsense ages show nothing");
}

// What each frame shows after a shot: GetJoy() reports the shot, the next frame is drawn, then each frame after it
// the marks age by one frame before being drawn again
static void TestFrameByFrame()
{
	ZapperHoleTracker t;
	t.shoot(100, 120);
	int shown = 0;
	bool matches = true;
	for(int frame = 0; frame < 16; frame++)
	{
		ZapperHole h[ZAPPER_HOLE_MAX];
		const int count = t.visible(h, ZAPPER_HOLE_MAX);
		if(count)
		{
			shown++;
			matches = matches && h[0].strength == ZapperHoleTracker::strength(frame);
		}
		t.advance();
	}
	CHECK(shown == ZAPPER_HOLE_HOLD_FRAMES + ZAPPER_HOLE_FADE_FRAMES && shown == 8, "drawn on %d frames", shown);
	CHECK(matches, "each frame at its strength");
}

static void TestHolesAndOrder()
{
	ZapperHoleTracker t;
	ZapperHole h[ZAPPER_HOLE_MAX];
	CHECK(t.visible(h, ZAPPER_HOLE_MAX) == 0, "none to start with");

	t.shoot(10, 20);
	CHECK(t.visible(h, ZAPPER_HOLE_MAX) == 1 && h[0].x == 10 && h[0].y == 20, "the shot's pixel");
	CHECK(h[0].angle >= 0.0f && h[0].angle < 6.2831855f, "an angle within a turn: %f", h[0].angle);

	// A second shot a frame later, while the first still shows: both, the newer on top (last)
	t.advance();
	t.shoot(30, 40);
	int n = t.visible(h, ZAPPER_HOLE_MAX);
	CHECK(n == 2 && h[0].x == 10 && h[1].x == 30, "overlapping holes, oldest first: %d", n);
	CHECK(h[0].angle != h[1].angle, "each its own angle");

	// The first one goes first
	t.advance();
	n = t.visible(h, ZAPPER_HOLE_MAX);
	CHECK(n == 2 && h[0].strength < 1.0f && h[1].strength == 1.0f, "the older one fades first: %.2f %.2f", n > 0 ? h[0].strength : -1, n > 1 ? h[1].strength : -1);
	for(int i = 0; i < 6; i++)
		t.advance();
	n = t.visible(h, ZAPPER_HOLE_MAX);
	CHECK(n == 1 && h[0].x == 30, "then only the newer one: %d", n);

	// Room for fewer than there are: the newest
	t.clear();
	for(int i = 0; i < 5; i++)
		t.shoot(i, 0);
	n = t.visible(h, 3);
	CHECK(n == 3 && h[0].x == 2 && h[1].x == 3 && h[2].x == 4, "with room for 3 of 5, the newest 3, in order");

	// More shots than slots: the oldest makes way
	t.clear();
	for(int i = 0; i < ZAPPER_HOLE_MAX + 3; i++)
		t.shoot(i, 0);
	n = t.visible(h, ZAPPER_HOLE_MAX);
	bool newest = n == ZAPPER_HOLE_MAX;
	for(int i = 0; i < n; i++)
		newest = newest && h[i].x == i + 3;
	CHECK(newest, "%d shots in one frame keep the newest %d", ZAPPER_HOLE_MAX + 3, ZAPPER_HOLE_MAX);

	t.clear();
	CHECK(t.visible(h, ZAPPER_HOLE_MAX) == 0, "clear() empties it");
}

static void TestAngles()
{
	// Spread over the whole turn, and a different sequence for a different seed
	ZapperHoleTracker t, u;
	t.seed(12345);
	u.seed(67890);
	int bins[8] = { 0 };
	int same = 0;
	const int shots = 8000;
	for(int i = 0; i < shots; i++)
	{
		ZapperHole a[ZAPPER_HOLE_MAX], b[ZAPPER_HOLE_MAX];
		t.clear();
		u.clear();
		t.shoot(0, 0);
		u.shoot(0, 0);
		t.visible(a, ZAPPER_HOLE_MAX);
		u.visible(b, ZAPPER_HOLE_MAX);
		const int bin = (int)(a[0].angle / 6.2831855f * 8.0f);
		if(bin >= 0 && bin < 8)
			bins[bin]++;
		same += a[0].angle == b[0].angle;
	}
	int lo = shots, hi = 0;
	for(int i = 0; i < 8; i++)
	{
		lo = bins[i] < lo ? bins[i] : lo;
		hi = bins[i] > hi ? bins[i] : hi;
	}
	CHECK(lo > shots / 8 * 0.85 && hi < shots / 8 * 1.15, "angles cover the turn evenly: eighths from %d to %d", lo, hi);
	CHECK(same < 5, "seeds give different angles (%d the same)", same);

	ZapperHoleTracker z;
	z.seed(0); // xorshift would stick at 0
	ZapperHole h[2];
	z.shoot(0, 0);
	z.shoot(0, 0);
	CHECK(z.visible(h, 2) == 2 && h[0].angle != h[1].angle, "seed 0 still turns them");
}

// Two Zappers: each mark remembers whose shot it was
static void TestPlayers()
{
	ZapperHoleTracker t;
	ZapperHole h[ZAPPER_HOLE_MAX];
	t.shoot(10, 10);			// one Zapper: Player 1's
	t.shoot(20, 20, 1);			// Player 2, the same frame
	t.advance();
	t.shoot(30, 30, 0);
	const int n = t.visible(h, ZAPPER_HOLE_MAX);
	CHECK(n == 3, "three marks: %d", n);
	CHECK(h[0].player == 0 && h[1].player == 1 && h[2].player == 0, "players %d %d %d", h[0].player, h[1].player, h[2].player);
	CHECK(h[1].x == 20 && h[1].y == 20, "Player 2's at its own pixel");
}

int main()
{
	TestStrengthCurve();
	TestFrameByFrame();
	TestHolesAndOrder();
	TestAngles();
	TestPlayers();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
