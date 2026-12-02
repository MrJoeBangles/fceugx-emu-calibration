/****************************************************************************
 * Host-side checks for the Zapper's bullet holes (source/zapperholes.cpp):
 * how long a hole shows and how it fades, frame by frame at 60 and 50 Hz;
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

static const double NTSC_FRAME = 1000.0 / 60.0988;
static const double PAL_FRAME = 1000.0 / 50.007;

static void TestStrengthCurve()
{
	CHECK(ZapperHoleTracker::strength(0.0) == 1.0f, "full at the shot");
	CHECK(ZapperHoleTracker::strength(ZAPPER_HOLE_HOLD_MS) == 1.0f, "full through the hold");
	CHECK(fabsf(ZapperHoleTracker::strength(ZAPPER_HOLE_HOLD_MS + ZAPPER_HOLE_FADE_MS * 0.5) - 0.5f) < 1e-6f, "half way through the fade");
	CHECK(ZapperHoleTracker::strength(ZAPPER_HOLE_HOLD_MS + ZAPPER_HOLE_FADE_MS) == 0.0f, "gone at the end of the fade");
	CHECK(ZapperHoleTracker::strength(1e9) == 0.0f, "gone long after");
	CHECK(ZapperHoleTracker::strength(-1.0) == 0.0f && ZapperHoleTracker::strength(NAN) == 0.0f, "nonsense ages show nothing");

	double last = 2.0;
	bool falling = true;
	for(double t = 0.0; t <= ZAPPER_HOLE_HOLD_MS + ZAPPER_HOLE_FADE_MS + 5.0; t += 0.25)
	{
		const float k = ZapperHoleTracker::strength(t);
		falling = falling && k <= last && k >= 0.0f && k <= 1.0f;
		last = k;
	}
	CHECK(falling, "never comes back once it starts to fade");
}

// What each frame shows after a shot: GetJoy() reports the shot, the next frame is drawn, then each frame after it
// the holes age by one frame before being drawn again
static int FramesShown(double frameMs, float shown[16])
{
	ZapperHoleTracker t;
	t.shoot(100, 120);
	int n = 0;
	for(int frame = 0; frame < 16; frame++)
	{
		ZapperHole h[ZAPPER_HOLE_MAX];
		const int count = t.visible(h, ZAPPER_HOLE_MAX);
		shown[frame] = count ? h[0].strength : 0.0f;
		if(count)
			n = frame + 1;
		t.advance(frameMs);
	}
	return n;
}

static void TestFrameByFrame()
{
	float k[16];

	// 60 Hz: four frames at full strength (the shot's frame and the three after it, the light gun flash), two
	// fading (the 40 ms fade is just over two frames), then nothing
	int n = FramesShown(NTSC_FRAME, k);
	printf("  60 Hz frames after the shot:");
	for(int i = 0; i < n + 1; i++)
		printf(" %.2f", k[i]);
	printf("\n");
	CHECK(k[0] == 1.0f && k[1] == 1.0f && k[2] == 1.0f && k[3] == 1.0f, "60 Hz: full for the first four frames");
	CHECK(k[4] > 0.5f && k[4] < 0.65f, "60 Hz: fading on the fifth: %.3f", k[4]);
	CHECK(k[5] > 0.1f && k[5] < 0.25f, "60 Hz: fainter on the sixth: %.3f", k[5]);
	CHECK(n == 6 && k[6] == 0.0f, "60 Hz: gone from the seventh (shown on %d)", n);

	// 50 Hz: frames are 20 ms, so three full, then three quarters and a quarter, then nothing
	n = FramesShown(PAL_FRAME, k);
	printf("  50 Hz frames after the shot:");
	for(int i = 0; i < n + 1; i++)
		printf(" %.2f", k[i]);
	printf("\n");
	CHECK(k[0] == 1.0f && k[1] == 1.0f && k[2] == 1.0f, "50 Hz: full for the first three frames");
	CHECK(fabsf(k[3] - 0.75f) < 0.01f && fabsf(k[4] - 0.25f) < 0.01f, "50 Hz: 3/4 then 1/4: %.3f %.3f", k[3], k[4]);
	CHECK(n == 5, "50 Hz: gone from the sixth (shown on %d)", n);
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
	t.advance(NTSC_FRAME);
	t.shoot(30, 40);
	int n = t.visible(h, ZAPPER_HOLE_MAX);
	CHECK(n == 2 && h[0].x == 10 && h[1].x == 30, "overlapping holes, oldest first: %d", n);
	CHECK(h[0].angle != h[1].angle, "each its own angle");

	// The first one goes first
	t.advance(NTSC_FRAME * 3);
	n = t.visible(h, ZAPPER_HOLE_MAX);
	CHECK(n == 2 && h[0].strength < 1.0f && h[1].strength == 1.0f, "the older one fades first: %.2f %.2f", n > 0 ? h[0].strength : -1, n > 1 ? h[1].strength : -1);
	t.advance(NTSC_FRAME * 2);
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

int main()
{
	TestStrengthCurve();
	TestFrameByFrame();
	TestHolesAndOrder();
	TestAngles();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
