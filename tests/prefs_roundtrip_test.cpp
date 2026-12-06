/****************************************************************************
 * Host-side settings.xml round trip for the Zapper sight calibration
 *
 * Builds the real source/preferences.cpp (its XML writer and reader) against
 * the host's Mini-XML, so the profile goes through exactly the code the Wii
 * runs: EmuSettings -> settings.xml text -> EmuSettings.
 *
 *   tests/run_host_tests.sh
 ***************************************************************************/
#include "../source/preferences.cpp"

#include <math.h>

// What preferences.cpp reaches for outside the two functions under test. The round trip calls only
// preparePrefsData() and decodePrefsData(); the rest is linked away (see run_host_tests.sh).
unsigned char * savebuffer = nullptr;
uint32_t btnmap[CTRL_BTN_MAPPINGS][INPUT_HW_MAX][MAXJP];

static int failures = 0;
static int checks = 0;
#define CHECK(cond, ...) do { checks++; if(!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static bool SameBits(double a, double b) { return memcmp(&a, &b, sizeof(double)) == 0; }

// Writes the settings, clears them, reads them back
static int RoundTrip(std::string * xmlOut = nullptr)
{
	memset(savebuffer, 0, SAVEBUFFERSIZE);
	const int size = preparePrefsData();
	if(xmlOut)
		xmlOut->assign((const char *)savebuffer, size);
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	return decodePrefsData() ? size : -1;
}

static void TestProfileRoundTrip()
{
	// A fit with awkward digits: what the five-shot calibration produces
	ZapperAimProfile p;
	p.valid = true;
	p.xx = 1.6129032258064515;		// 1 / 0.62
	p.xy = -0.013377926421404682;
	p.x0 = -512.90322580645159;
	p.yx = 0.0072621035058430718;
	p.yy = 1.0989010989010988;		// 1 / 0.91
	p.y0 = -154.94505494505495;
	p.px = 1.2345678901234567e-04;	// a perspective fit's terms are tiny, so every digit counts
	p.py = -7.0710678118654757e-05;
	p.kx[0] = 12.345678901234567; p.kx[1] = -3.3333333333333335; p.kx[2] = 0.1;	// and a Precise fit's curve
	p.ky[0] = -7.7777777777777777; p.ky[1] = 2.2204460492503131e-16; p.ky[2] = 19.999999999999996;
	p.shots = 9;
	CHECK(ZapperAim_IsUsable(p), "test profile is usable");

	memset(&EmuSettings, 0, sizeof(EmuSettings));
	EmuSettings.controller = CTRL_ZAPPER;
	EmuSettings.crosshair = ZAPPER_SIGHT_OFF;
	EmuSettings.videoZoomHor = EmuSettings.videoZoomVert = 1.0f;
	EmuSettings.zapperAim[0] = p;

	std::string xml;
	CHECK(RoundTrip(&xml) > 0, "decode");
	const ZapperAimProfile & q = EmuSettings.zapperAim[0];
	CHECK(q.valid, "still valid after the round trip");
	CHECK(SameBits(q.xx, p.xx) && SameBits(q.xy, p.xy) && SameBits(q.x0, p.x0), "X row bit-exact: %.17g %.17g %.17g", q.xx, q.xy, q.x0);
	CHECK(SameBits(q.yx, p.yx) && SameBits(q.yy, p.yy) && SameBits(q.y0, p.y0), "Y row bit-exact: %.17g %.17g %.17g", q.yx, q.yy, q.y0);
	CHECK(SameBits(q.px, p.px) && SameBits(q.py, p.py), "perspective terms bit-exact: %.17g %.17g", q.px, q.py);
	for(int k = 0; k < 3; k++)
		CHECK(SameBits(q.kx[k], p.kx[k]) && SameBits(q.ky[k], p.ky[k]), "curve term %d bit-exact: %.17g %.17g", k, q.kx[k], q.ky[k]);
	CHECK(q.shots == 9, "targets shot: %d", q.shots);
	CHECK(EmuSettings.controller == CTRL_ZAPPER && EmuSettings.crosshair == ZAPPER_SIGHT_OFF, "the neighbouring settings survive too");

	// Same aim everywhere across the IR camera's range
	double worst = 0;
	for(int y = 0; y <= 768; y += 32)
		for(int x = 0; x <= 1024; x += 32)
		{
			double ax, ay, bx, by;
			CHECK(ZapperAim_Apply(p, x, y, &ax, &ay) && ZapperAim_Apply(q, x, y, &bx, &by), "apply");
			worst = fmax(worst, fmax(fabs(ax - bx), fabs(ay - by)));
		}
	CHECK(worst == 0.0, "aim differs by %g after reload", worst);

	// The old two-decimal format would not have reproduced it (why FtoStr isn't used)
	const double rounded = atof(FtoStr((float)p.xx));
	CHECK(fabs((rounded - p.xx) * 1000) > 0.5, "two decimals would move the aim %.3f canvas units at the camera edge", (rounded - p.xx) * 1000);
	CHECK(atof(FtoStr((float)p.px)) == 0.0, "two decimals would lose the perspective terms entirely");

	// What the file holds
	CHECK(xml.find("name=\"zapperAimValid\" value=\"1\"") != std::string::npos, "valid flag written");
	CHECK(xml.find("name=\"zapperAimXX\" value=\"1.6129032258064515\"") != std::string::npos, "XX written with 17 digits");
	size_t at = xml.find("zapperAimValid");
	if(at != std::string::npos)
	{
		size_t line = xml.rfind('\n', at);
		printf("  settings.xml lines:\n");
		for(int i = 0; i < 16 && line != std::string::npos; i++)
		{
			size_t next = xml.find('\n', line + 1);
			printf("    %s\n", xml.substr(line + 1, next - line - 1).c_str());
			line = next;
		}
	}

	// A second round trip is stable
	CHECK(RoundTrip() > 0 && SameBits(EmuSettings.zapperAim[0].x0, p.x0) && EmuSettings.zapperAim[0].valid, "second round trip");
}

static void TestNoProfile()
{
	// Fresh defaults: no calibration, stock aiming, and it stays that way through a save and load
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	CHECK(RoundTrip() > 0, "decode");
	CHECK(!EmuSettings.zapperAim[0].valid && !ZapperAim_IsUsable(EmuSettings.zapperAim[0]), "no profile -> stock");

	// A settings.xml from before this feature (no zapperAim settings at all)
	const char * old =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<file app=\"FCE Ultra GX\" version=\"4.0.5\">\n"
		"<section name=\"Controller\" description=\"Controller Settings\">\n"
		"\t<setting name=\"controller\" value=\"0\" description=\"Controller\"/>\n</section>\n</file>\n";
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	strcpy((char *)savebuffer, old);
	CHECK(decodePrefsData(), "decode old file");
	CHECK(!EmuSettings.zapperAim[0].valid, "old file -> stock aiming");
	CHECK(!ZapperAimSavedButUnusable(0), "no calibration saved is not a damaged one");

	// Marked valid but with a coefficient missing or damaged: stock aiming, never a half-loaded profile
	const char * damaged[] = {
		"<setting name=\"zapperAimXX\" value=\"1.2\"/><setting name=\"zapperAimXY\" value=\"0\"/><setting name=\"zapperAimX0\" value=\"-10\"/>"
		"<setting name=\"zapperAimYX\" value=\"0\"/><setting name=\"zapperAimYY\" value=\"1.2\"/>", // Y0 missing
		"<setting name=\"zapperAimXX\" value=\"1.2\"/><setting name=\"zapperAimXY\" value=\"0\"/><setting name=\"zapperAimX0\" value=\"-10\"/>"
		"<setting name=\"zapperAimYX\" value=\"0\"/><setting name=\"zapperAimYY\" value=\"1.2x\"/><setting name=\"zapperAimY0\" value=\"5\"/>",
		"<setting name=\"zapperAimXX\" value=\"nan\"/><setting name=\"zapperAimXY\" value=\"0\"/><setting name=\"zapperAimX0\" value=\"-10\"/>"
		"<setting name=\"zapperAimYX\" value=\"0\"/><setting name=\"zapperAimYY\" value=\"1.2\"/><setting name=\"zapperAimY0\" value=\"5\"/>",
		"<setting name=\"zapperAimXX\" value=\"-1.2\"/><setting name=\"zapperAimXY\" value=\"0\"/><setting name=\"zapperAimX0\" value=\"700\"/>"
		"<setting name=\"zapperAimYX\" value=\"0\"/><setting name=\"zapperAimYY\" value=\"1.2\"/><setting name=\"zapperAimY0\" value=\"5\"/>",
	};
	for(const char * d : damaged)
	{
		std::string f = std::string("<?xml version=\"1.0\"?>\n<file><section name=\"Controller\">"
			"<setting name=\"zapperAimValid\" value=\"1\"/>") + d + "</section></file>\n";
		memset(&EmuSettings, 0, sizeof(EmuSettings));
		strcpy((char *)savebuffer, f.c_str());
		CHECK(decodePrefsData(), "decode damaged");
		CHECK(!EmuSettings.zapperAim[0].valid, "damaged profile -> stock aiming: %s", d);
		CHECK(ZapperAimSavedButUnusable(0), "and the calibration screen is told why: %s", d);
	}

	// A profile saved before the perspective terms existed (affine: no zapperAimPX/PY) loads as it was
	std::string affineOnly = "<?xml version=\"1.0\"?>\n<file><section name=\"Controller\"><setting name=\"zapperAimValid\" value=\"1\"/>"
		"<setting name=\"zapperAimXX\" value=\"1.0645748315676582\"/><setting name=\"zapperAimXY\" value=\"-0.0088582145125988537\"/>"
		"<setting name=\"zapperAimX0\" value=\"-219.92376476531439\"/><setting name=\"zapperAimYX\" value=\"-0.00030590968992164416\"/>"
		"<setting name=\"zapperAimYY\" value=\"1.0124993257592627\"/><setting name=\"zapperAimY0\" value=\"-220.10730452453325\"/>"
		"</section></file>\n";
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	EmuSettings.zapperAim[0].px = 123.0;	// left over from before: must not survive the load
	EmuSettings.zapperAim[0].py = 456.0;
	EmuSettings.zapperAim[0].kx[0] = 5.0;
	EmuSettings.zapperAim[0].shots = 7;
	strcpy((char *)savebuffer, affineOnly.c_str());
	CHECK(decodePrefsData(), "decode affine-only profile");
	CHECK(EmuSettings.zapperAim[0].valid && EmuSettings.zapperAim[0].px == 0.0 && EmuSettings.zapperAim[0].py == 0.0 &&
		EmuSettings.zapperAim[0].y0 == -220.10730452453325, "affine-only profile loads with no perspective");
	CHECK(EmuSettings.zapperAim[0].kx[0] == 0.0 && EmuSettings.zapperAim[0].ky[2] == 0.0 && EmuSettings.zapperAim[0].shots == 0,
		"...and no curve, and no count of targets"); 

	// ...and the same file with everything present loads
	std::string good = "<?xml version=\"1.0\"?>\n<file><section name=\"Controller\"><setting name=\"zapperAimValid\" value=\"1\"/>"
		"<setting name=\"zapperAimXX\" value=\"1.2\"/><setting name=\"zapperAimXY\" value=\"0\"/><setting name=\"zapperAimX0\" value=\"-10\"/>"
		"<setting name=\"zapperAimYX\" value=\"0\"/><setting name=\"zapperAimYY\" value=\"1.2\"/><setting name=\"zapperAimY0\" value=\"5\"/>"
		"</section></file>\n";
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	strcpy((char *)savebuffer, good.c_str());
	CHECK(decodePrefsData() && EmuSettings.zapperAim[0].valid && EmuSettings.zapperAim[0].y0 == 5.0, "complete profile loads");
	CHECK(!ZapperAimSavedButUnusable(0), "a good profile is not reported damaged");

	// Reset Aim (valid cleared) is written as not valid and reads back as stock
	EmuSettings.zapperAim[0].valid = false;
	CHECK(RoundTrip() > 0 && !EmuSettings.zapperAim[0].valid, "reset aim persists");
}

// Zapper Crosshair: Off, On, Bullet Hole, Red Dot through a save and load; the 1 and 0 an earlier version wrote; nonsense
static void TestZapperSight()
{
	const int sights[] = { ZAPPER_SIGHT_OFF, ZAPPER_SIGHT_CROSSHAIR, ZAPPER_SIGHT_BULLET_HOLE, ZAPPER_SIGHT_RED_DOT };
	for(int sight : sights)
	{
		memset(&EmuSettings, 0, sizeof(EmuSettings));
		EmuSettings.crosshair = sight;
		std::string xml;
		CHECK(RoundTrip(&xml) > 0 && EmuSettings.crosshair == sight, "Zapper Crosshair %d round trip: got %d", sight, EmuSettings.crosshair);
		char want[64];
		snprintf(want, sizeof(want), "name=\"crosshair\" value=\"%d\"", sight);
		CHECK(xml.find(want) != std::string::npos, "written as %s", want);
	}

	struct { const char * value; int before; int after; } files[] = {
		{ "1", ZAPPER_SIGHT_OFF, ZAPPER_SIGHT_CROSSHAIR },		// an earlier version's On
		{ "0", ZAPPER_SIGHT_CROSSHAIR, ZAPPER_SIGHT_OFF },		// and Off
		{ "true", ZAPPER_SIGHT_OFF, ZAPPER_SIGHT_CROSSHAIR },
		{ "FALSE", ZAPPER_SIGHT_CROSSHAIR, ZAPPER_SIGHT_OFF },
		{ "2", ZAPPER_SIGHT_OFF, ZAPPER_SIGHT_BULLET_HOLE },
		{ "3", ZAPPER_SIGHT_OFF, ZAPPER_SIGHT_RED_DOT },
		{ "4", ZAPPER_SIGHT_CROSSHAIR, ZAPPER_SIGHT_CROSSHAIR },	// not a setting: left as it was
		{ "-1", ZAPPER_SIGHT_BULLET_HOLE, ZAPPER_SIGHT_BULLET_HOLE },
		{ "on", ZAPPER_SIGHT_OFF, ZAPPER_SIGHT_OFF },
		{ "", ZAPPER_SIGHT_CROSSHAIR, ZAPPER_SIGHT_CROSSHAIR },
	};
	for(const auto & f : files)
	{
		std::string doc = std::string("<?xml version=\"1.0\"?>\n<file><section name=\"Controller\">"
			"<setting name=\"crosshair\" value=\"") + f.value + "\"/></section></file>\n";
		memset(&EmuSettings, 0, sizeof(EmuSettings));
		EmuSettings.crosshair = f.before;
		strcpy((char *)savebuffer, doc.c_str());
		CHECK(decodePrefsData() && EmuSettings.crosshair == f.after, "crosshair=\"%s\" over %d: got %d, want %d", f.value, f.before, EmuSettings.crosshair, f.after);
	}
}

// Minimize Latency: kept through a save and load; off when the file doesn't have it
static void TestMinimizeLatency()
{
	for(int on = 0; on < 2; on++)
	{
		memset(&EmuSettings, 0, sizeof(EmuSettings));
		EmuSettings.zapperMinimizeLatency = on;
		std::string xml;
		CHECK(RoundTrip(&xml) > 0 && EmuSettings.zapperMinimizeLatency == (bool)on, "Minimize Latency %d round trip", on);
		CHECK(xml.find(on ? "name=\"zapperMinimizeLatency\" value=\"1\"" : "name=\"zapperMinimizeLatency\" value=\"0\"") != std::string::npos, "written");
	}
	const char * old = "<?xml version=\"1.0\"?>\n<file><section name=\"Controller\"><setting name=\"controller\" value=\"2\"/></section></file>\n";
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	strcpy((char *)savebuffer, old);
	CHECK(decodePrefsData() && !EmuSettings.zapperMinimizeLatency, "a file from before it: off");
}

// Two Zappers: each player's calibration is saved and loaded separately, Player 1's under the keys a single one used
static void TestTwoPlayers()
{
	ZapperAimProfile a, b;
	memset(&a, 0, sizeof(a));
	a.valid = true; a.xx = 1.25; a.yy = 1.1; a.x0 = -100.5; a.y0 = -60.25; a.shots = 5;
	b = a;
	b.xx = 1.4000000000000001; b.x0 = -180.125; b.kx[0] = 3.5; b.px = 0.0; b.shots = 9;
	CHECK(ZapperAim_IsUsable(a) && ZapperAim_IsUsable(b), "test profiles usable");

	memset(&EmuSettings, 0, sizeof(EmuSettings));
	EmuSettings.videoZoomHor = EmuSettings.videoZoomVert = 1.0f;
	EmuSettings.zapperTwoPlayers = true;
	EmuSettings.zapperAim[0] = a;
	EmuSettings.zapperAim[1] = b;
	std::string xml;
	CHECK(RoundTrip(&xml) > 0, "decode");
	CHECK(EmuSettings.zapperTwoPlayers, "Two Zappers survives");
	CHECK(EmuSettings.zapperAim[0].valid && SameBits(EmuSettings.zapperAim[0].x0, a.x0) && EmuSettings.zapperAim[0].shots == 5, "Player 1's");
	CHECK(EmuSettings.zapperAim[1].valid && SameBits(EmuSettings.zapperAim[1].x0, b.x0) && SameBits(EmuSettings.zapperAim[1].xx, b.xx)
		&& EmuSettings.zapperAim[1].kx[0] == 3.5 && EmuSettings.zapperAim[1].shots == 9, "Player 2's, kept apart from Player 1's");
	CHECK(xml.find("name=\"zapperAimX0\" value=\"-100.5\"") != std::string::npos, "Player 1 under the old keys");
	CHECK(xml.find("name=\"zapperAimP2X0\" value=\"-180.125\"") != std::string::npos, "Player 2 under zapperAimP2...");

	// Only Player 2 calibrated
	EmuSettings.zapperAim[0].valid = false;
	CHECK(RoundTrip() > 0 && !EmuSettings.zapperAim[0].valid && EmuSettings.zapperAim[1].valid, "Player 2 alone");

	// A file from before Two Zappers: one calibration, which is Player 1's; Player 2 aims stock, one Zapper
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	EmuSettings.zapperAim[0] = a;
	CHECK(RoundTrip(&xml) > 0, "decode");
	size_t at;
	while((at = xml.find("zapperTwoPlayers")) != std::string::npos)
		xml.replace(at, 16, "zapperUnknownXX1");
	while((at = xml.find("zapperAimP2")) != std::string::npos)
		xml.replace(at, 11, "zapperOldP2");
	memset(&EmuSettings, 0, sizeof(EmuSettings));
	strcpy((char *)savebuffer, xml.c_str());
	CHECK(decodePrefsData() && EmuSettings.zapperAim[0].valid && !EmuSettings.zapperAim[1].valid && !EmuSettings.zapperTwoPlayers,
		"old file: Player 1's calibration, Player 2 stock, one Zapper");
	CHECK(!ZapperAimSavedButUnusable(1), "and Player 2's is not reported damaged");
}

int main()
{
	printf("settings.xml round trip\n");
	savebuffer = (unsigned char *)calloc(1, SAVEBUFFERSIZE);
	TestProfileRoundTrip();
	TestNoProfile();
	TestZapperSight();
	TestMinimizeLatency();
	TestTwoPlayers();
	printf("%d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
