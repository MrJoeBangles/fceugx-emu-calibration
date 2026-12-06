/****************************************************************************
 * FCE Ultra GX
 *
 * zappercalibration.cpp
 *
 * The Zapper sight calibration screen (see zappercalibration.h)
 *
 * It runs over the paused game, on a black screen showing where the game
 * picture will be (the renderer's own geometry: aspect correction, zoom,
 * position and cropping). Five targets come up one at a time; each shot
 * records the median of the Wiimote's IR camera readings just before the
 * trigger was pulled. The corners give an affine fit, the centre shot checks
 * it, and the preview then moves FCE Ultra's own Zapper sight with the
 * corrected aim exactly as the game will, until Save, Retry or Cancel.
 ***************************************************************************/
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <functional>
#include <vector>

#include "libgui/Gui.h"
#include "drivers/InputController.h"
#include "drivers/EmulatorVideoDriver.h"
#include "zappercalibration.h"
#include "menuart.h"
#include "menu.h"
#include "fceugx.h"
#include "pad.h"
#include "preferences.h"
#include "videosupport.h"
#include "zapperaim.h"

#ifdef HW_RVL

#include "calibration_target_png.h"

namespace {

enum class Phase { INTRO, CAPTURE, PREVIEW, FAILED, SAVED };

// The target art is drawn this big (canvas pixels); its centre is the exact centre of the image
const float kTargetSize = 48.0f;

// FCE Ultra's own Zapper sight (fceultra/input/cursor.cpp, drawn by FCEU_DrawGunSight): 1 and 2 are the NES
// colors $00 and $01, 3 inverts the color under it. Centred on the aimed pixel, (6, 6).
const uint8_t kGunSight[13 * 13] = {
	0,0,0,0,0,0,1,0,0,0,0,0,0,
	0,0,0,0,0,0,2,0,0,0,0,0,0,
	0,0,0,0,0,0,1,0,0,0,0,0,0,
	0,0,0,0,0,0,2,0,0,0,0,0,0,
	0,0,0,0,0,0,0,0,0,0,0,0,0,
	0,0,0,0,0,0,3,0,0,0,0,0,0,
	1,2,1,2,0,3,3,3,0,2,1,2,1,
	0,0,0,0,0,0,3,0,0,0,0,0,0,
	0,0,0,0,0,0,0,0,0,0,0,0,0,
	0,0,0,0,0,0,2,0,0,0,0,0,0,
	0,0,0,0,0,0,1,0,0,0,0,0,0,
	0,0,0,0,0,0,2,0,0,0,0,0,0,
	0,0,0,0,0,0,1,0,0,0,0,0,0,
};

// Two Zappers: Player 2's sight (cursor.cpp's GunSight2, FCEU_DrawGunSightPlayer2), an X in $16 (4) and $30 (5)
const uint8_t kGunSight2[13 * 13] = {
	4,0,0,0,0,0,0,0,0,0,0,0,4,
	0,5,0,0,0,0,0,0,0,0,0,5,0,
	0,0,4,0,0,0,0,0,0,0,4,0,0,
	0,0,0,5,0,0,0,0,0,5,0,0,0,
	0,0,0,0,0,0,0,0,0,0,0,0,0,
	0,0,0,0,0,3,0,3,0,0,0,0,0,
	0,0,0,0,0,0,3,0,0,0,0,0,0,
	0,0,0,0,0,3,0,3,0,0,0,0,0,
	0,0,0,0,0,0,0,0,0,0,0,0,0,
	0,0,0,5,0,0,0,0,0,5,0,0,0,
	0,0,4,0,0,0,0,0,0,0,4,0,0,
	0,5,0,0,0,0,0,0,0,0,0,5,0,
	4,0,0,0,0,0,0,0,0,0,0,0,4,
};

// The picture is shown in NES black ($0F), so the sight's inverted centre comes out as it would over black in a game
const int kFieldNesColor = 0x0F;

PixelColor Rgb(int r, int g, int b, int a = 255) { return (PixelColor){ (uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a }; }

PixelColor Nes(int index)
{
	// The game's palette, once a game has set it ($30 is white in every NES palette, never black)
	const pcpal & white = pcpalette[0x30];
	if(white.r || white.g || white.b)
	{
		const pcpal & c = pcpalette[index & 0x3F];
		return Rgb(c.r, c.g, c.b);
	}
	// Not set yet: the few colors used here, from the NES's own palette
	switch(index & 0x3F)
	{
		case 0x00: return Rgb(84, 84, 84);
		case 0x01: return Rgb(0, 30, 116);
		case 0x16: return Rgb(176, 30, 18);
		case 0x30: return Rgb(236, 238, 236);
		default: return Rgb(0, 0, 0);
	}
}

struct Picture
{
	float x, y, w, h;		// the visible picture on the canvas
	int fx, fy, fw, fh;		// ...and in framebuffer pixels
};

//! The black screen, the picture's frame, the targets, the preview grid
class CalibrationView : public GuiElement
{
	public:
		CalibrationView(GuiImageData & targetArt, const Picture & pic, const ZapperAimPoint * targets) :
			art(targetArt), pic(pic), targets(targets)
		{
			width = platform->getVideo()->getScreenWidth();
			height = platform->getVideo()->getScreenHeight();
		}

		Phase phase = Phase::INTRO;
		int count = ZAPPER_AIM_SHOTS;	// targets in the layout being shot
		int current = 0;			// the target being shot at
		bool markerShown = false;	// where the centre shot landed (by the corners' fit), when the check failed
		float markerX = 0, markerY = 0;

		void draw() override
		{
			if(!isVisible())
				return;
			ImageRenderer * r = platform->getVideo()->getImageRenderer();

			r->drawRectangle(0, 0, width, height, Rgb(0, 0, 0));
			r->drawRectangle(pic.x, pic.y, pic.w, pic.h, Nes(kFieldNesColor));

			// the frame sits just outside the picture, which stays exactly the size the game draws it
			const PixelColor edge = Rgb(120, 120, 132);
			const float t = 2.0f;
			r->drawRectangle(pic.x - t, pic.y - t, pic.w + 2 * t, t, edge);
			r->drawRectangle(pic.x - t, pic.y + pic.h, pic.w + 2 * t, t, edge);
			r->drawRectangle(pic.x - t, pic.y, t, pic.h, edge);
			r->drawRectangle(pic.x + pic.w, pic.y, t, pic.h, edge);

			if(phase == Phase::PREVIEW)
			{
				// eighths, to aim at between the targets (two lines thick, so they hold steady interlaced)
				const PixelColor grid = Rgb(46, 46, 54);
				for(int i = 1; i < 8; i++)
				{
					r->drawRectangle(pic.x + pic.w * i / 8.0f - 1.0f, pic.y, 2.0f, pic.h, grid);
					r->drawRectangle(pic.x, pic.y + pic.h * i / 8.0f - 1.0f, pic.w, 2.0f, grid);
				}
				for(int i = 0; i < count; i++)
					drawTarget(r, targets[i], 70);
			}
			else if(phase == Phase::CAPTURE)
			{
				drawTarget(r, targets[current], 255);
			}
			else if(phase == Phase::FAILED && markerShown)
			{
				drawTarget(r, targets[ZAPPER_AIM_CENTER], 110);
				const PixelColor m = Rgb(255, 210, 90);
				r->drawRectangle(markerX - 7.0f, markerY - 1.0f, 14.0f, 2.0f, m);
				r->drawRectangle(markerX - 1.0f, markerY - 7.0f, 2.0f, 14.0f, m);
			}

			updateEffects();
		}

	private:
		void drawTarget(ImageRenderer * r, const ZapperAimPoint & at, int alpha)
		{
			if(!art.getTexture())
				return;
			// drawTexture() scales about the image's centre, which lands on (x + w/2, y + h/2)
			const int w = art.getWidth(), h = art.getHeight();
			r->drawTexture(art.getTexture(), (float)at.x - w * 0.5f, (float)at.y - h * 0.5f, w, h, 0.0f,
				kTargetSize / w, kTargetSize / h, (uint8_t)alpha);
		}

		GuiImageData & art;
		const Picture & pic;
		const ZapperAimPoint * targets;
};

//! The preview's Zapper sight, on top of everything (the buttons included), on the framebuffer pixel the game will aim at
class SightOverlay : public GuiElement
{
	public:
		SightOverlay(const Picture & pic, int player) : pic(pic), player(player)
		{
			width = platform->getVideo()->getScreenWidth();
			height = platform->getVideo()->getScreenHeight();
		}

		bool shown = false;
		int frameX = 0, frameY = 0;

		void draw() override
		{
			if(!isVisible() || !shown)
				return;
			EmulatorVideoDriver * emu = platform->getVideo()->getEmulatorVideo();
			ImageRenderer * r = platform->getVideo()->getImageRenderer();
			// Player 1's sight is the game's own +, Player 2's the X the game draws for them
			const uint8_t * shape = player == 1 ? kGunSight2 : kGunSight;
			const PixelColor c1 = Nes(0x00), c2 = Nes(0x01), c4 = Nes(0x16), c5 = Nes(0x30);
			const PixelColor inverted = Nes(0xBF - (kFieldNesColor & 0x3F));

			for(int y = 0; y < 13; y++)
			{
				for(int x = 0; x < 13; x++)
				{
					const uint8_t a = shape[y * 13 + x];
					if(!a)
						continue;
					const int px = frameX + x - 6;
					const int py = frameY + y - 6;
					// the game draws it into the frame, whose hidden overscan is never shown
					if(px < pic.fx || py < pic.fy || px >= pic.fx + pic.fw || py >= pic.fy + pic.fh)
						continue;
					float x0, y0, x1, y1;
					if(!emu->mapFrameToCanvas(px, py, &x0, &y0) || !emu->mapFrameToCanvas(px + 1, py + 1, &x1, &y1))
						continue;
					const PixelColor & c = a == 1 ? c1 : a == 2 ? c2 : a == 4 ? c4 : a == 5 ? c5 : inverted;
					r->drawRectangle(x0, y0, x1 - x0, y1 - y0, c);
				}
			}
		}

	private:
		const Picture & pic;
		const int player;
};

//! The Wiimote's Zapper fire button as mapped (Button Mappings), B if it has been unmapped
uint32_t FireButton()
{
	const uint32_t mapped = btnmap[CTRL_ZAPPER][INPUT_HW_WIIMOTE][0];
	return mapped ? mapped : (uint32_t)INPUT_BTN_B;
}

//! Restores the menu pointers however the screen is left
struct PointerFilterScope
{
	PointerFilterScope(std::function<bool(int, const InputPadData&)> f) { MenuSetPointerFilter(f); }
	~PointerFilterScope() { MenuSetPointerFilter(nullptr); }
};

//! While the screen is up it is the only thing on the main window: the paused game menu, its bars and the logo come
//! off, and go back as they were afterwards. Covering them is not enough - a plain rectangle does not reliably cover
//! the shapes drawn before it in the same frame - and off the window, none of it can take input either.
struct AloneOnMainWindow
{
	GuiWindow & mine;
	std::vector<GuiElement *> others;

	AloneOnMainWindow(GuiWindow & w) : mine(w)
	{
		GuiWindow & main = MenuMainWindow();
		for(uint32_t i = 0; i < main.getSize(); i++)
			others.push_back(main.getGuiElementAt(i));
		for(GuiElement * e : others)
			main.remove(e);
		main.append(&mine);
	}
	~AloneOnMainWindow()
	{
		GuiWindow & main = MenuMainWindow();
		main.remove(&mine);
		for(GuiElement * e : others)
			main.append(e);
	}
};

} // namespace

bool ZapperCalibrationAvailable()
{
	return true;
}

bool ZapperCalibrationScreen(int player)
{
	if(player < 0 || player >= ZAPPER_PLAYERS)
		player = 0;
	// Each player calibrates with their own Wii Remote (Player 1 Wii Remote 1, Player 2 Wii Remote 2): the one their
	// Zapper aims with, and whose calibration it is
	const int playerChan = player;
	ZapperAimProfile & savedAim = EmuSettings.zapperAim[player];
	// Which player it is goes in the title whenever there are two, or it's Player 2's
	const bool namePlayer = ZapperPlayerCount() > 1 || player > 0;
	char introTitle[64], savedTitle[64];
	if(namePlayer)
	{
		// With Two Zappers, Player N is Wii Remote N and Zapper N (NES port N): all three are named, so it is clear
		if(ZapperPlayerCount() > 1)
			snprintf(introTitle, sizeof(introTitle), Tr("Calibration: Player %d (Zapper %d)"), player + 1, player + 1);
		else
			snprintf(introTitle, sizeof(introTitle), Tr("Zapper Calibration: Player %d"), player + 1);
		snprintf(savedTitle, sizeof(savedTitle), Tr("Player %d's calibration saved"), player + 1);
	}
	else
	{
		snprintf(introTitle, sizeof(introTitle), "%s", Tr("Zapper Calibration"));
		snprintf(savedTitle, sizeof(savedTitle), "%s", Tr("Calibration saved"));
	}

	EmulatorVideoDriver * emu = platform->getVideo()->getEmulatorVideo();
	const int screenW = platform->getVideo()->getScreenWidth();
	const int screenH = platform->getVideo()->getScreenHeight();

	// Where the game will put its picture once it resumes, with the settings as they are now
	Picture pic;
	if(!emu || !emu->updatePointerGeometry(&pic.x, &pic.y, &pic.w, &pic.h) || !emu->getVisibleFrameRect(&pic.fx, &pic.fy, &pic.fw, &pic.fh)
		|| pic.w < 64.0f || pic.h < 64.0f)
	{
		ErrorPrompt("The game picture is not set up yet. Play the game for a moment, then try again.");
		return true;
	}

	// Quick's five targets or Precise's nine; both have the centre first and the same corners
	ZapperAimMode mode = ZapperAimMode::QUICK;
	ZapperAimPoint targets[ZAPPER_AIM_MAX_SHOTS];
	int shotCount = ZapperAim_TargetLayout(mode, pic.x, pic.y, pic.w, pic.h, targets);
	const float centerX = (float)targets[ZAPPER_AIM_CENTER].x;
	const float centerY = (float)targets[ZAPPER_AIM_CENTER].y;
	const float upperY = (float)targets[ZAPPER_AIM_UPPER_LEFT].y;
	const float lowerY = (float)targets[ZAPPER_AIM_LOWER_LEFT].y;

	GuiImageData targetArt(calibration_target_png);
	CalibrationView view(targetArt, pic, targets);
	SightOverlay sight(pic, player);

	// Text: a title, a line or two under it, a status line and a hint, centred on the picture. Each phase sets how wide
	// it wraps, by what it has to stay clear of.
	// Bold, light on black: the case an interlaced picture (480i) is hardest on. A stroke one pixel high sits on one
	// line of one field, and the deflicker filter thins it further; bold glyphs give every stroke two.
	GuiText title(nullptr, 26, Rgb(255, 255, 255));
	GuiText body(nullptr, 22, Rgb(236, 236, 240));
	GuiText status(nullptr, 22, Rgb(255, 210, 90));
	GuiText hint(nullptr, 20, Rgb(192, 192, 204));
	GuiText * texts[] = { &title, &body, &status, &hint };
	for(GuiText * t : texts)
	{
		t->setAlignment(ALIGN_H::CENTRE, ALIGN_V::TOP);
		t->setBold(true);
	}
	auto setWrapWidth = [&](float w)
	{
		const int width = (int)std::max(240.0f, std::min(560.0f, w));
		for(GuiText * t : texts)
			t->setWrap(true, width);
	};
	setWrapWidth(pic.w - 48.0f);

	MenuButton quickBtn(MenuButtonShape::LONG, "Quick: 5 targets", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	MenuButton preciseBtn(MenuButtonShape::LONG, "Precise: 9 targets", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	MenuButton resetAimBtn(MenuButtonShape::SHORT, "Reset Aim", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	MenuButton closeBtn(MenuButtonShape::SHORT, "Close", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	MenuButton saveBtn(MenuButtonShape::SHORT, "Save", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	MenuButton retryBtn(MenuButtonShape::SHORT, "Retry", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	MenuButton cancelBtn(MenuButtonShape::SHORT, "Cancel", ALIGN_H::CENTRE, ALIGN_V::TOP, 0, 0);
	GuiButton * allButtons[] = { &quickBtn, &preciseBtn, &resetAimBtn, &closeBtn, &saveBtn, &retryBtn, &cancelBtn };

	GuiWindow w(screenW, screenH);
	w.append(&view);
	for(GuiText * t : texts)
		w.append(t);

	// The buttons of the phase on screen, in a row; its rect is where the menu pointer shows during the preview
	float rowX = 0, rowY = 0, rowW = 0, rowH = 0;
	// (another row under the first: addRow)
	auto placeRow = [&](std::initializer_list<GuiButton *> row, float rowCenterY, GuiButton * selected, bool addRow = false)
	{
		if(!addRow)
		{
			for(GuiButton * b : allButtons)
			{
				w.remove(b);
				b->resetState();
			}
		}
		w.append(&sight); // stays on top of the buttons (appended again below if there are any)
		rowX = rowY = rowW = rowH = 0;
		if(row.size() == 0)
			return;
		const float gap = 16.0f;
		rowW = (row.size() - 1) * gap;
		rowH = 0;
		for(GuiButton * b : row)
		{
			rowW += b->getWidth();
			rowH = std::max(rowH, (float)b->getHeight());
		}
		rowX = centerX - rowW * 0.5f;
		rowY = rowCenterY - rowH * 0.5f;
		float left = rowX;
		for(GuiButton * b : row)
		{
			b->setPosition((int)lroundf(left + b->getWidth() * 0.5f - screenW * 0.5f), (int)lroundf(rowY));
			w.append(b);
			left += b->getWidth() + gap;
		}
		w.append(&sight); // stays on top of the buttons
		if(selected)
		{
			MenuMainWindow().changeFocus(&w);
			w.resetState();
			selected->setState(STATE::SELECTED);
		}
	};

	// The height a wrapped text takes: its lines, each the font size plus the line spacing
	auto textHeight = [&](GuiText * t) -> float
	{
		return (float)(t->getLineCount() * (t->getFontSize() + t->getLineSpacing()));
	};

	// Stacks the text from `top` down; returns where it ends
	auto placeText = [&](float top) -> float
	{
		float y = top;
		for(GuiText * t : texts)
		{
			t->setPosition((int)lroundf(centerX - screenW * 0.5f), (int)lroundf(y));
			const float h = textHeight(t);
			if(h > 0)
				y += h + 8.0f;
		}
		return y;
	};

	Phase phase = Phase::INTRO;
	ZapperAimPoint shots[ZAPPER_AIM_MAX_SHOTS];
	ZapperAimSampleWindow windows[4];
	bool armed[4] = { false, false, false, false };
	int lockChan = -1;
	int current = 0;
	int noTrackingFrames = 0;
	bool shotMessage = false; // the status line explains the last shot; kept until the next one
	ZapperAimFitResult fit;
	memset(&fit, 0, sizeof(fit));
	const uint32_t fire = FireButton();

	auto showIntroStatus = [&]()
	{
		status.setColor(Rgb(170, 220, 170));
		if(ZapperAimActive(player))
		{
			if(savedAim.shots == ZAPPER_AIM_PRECISE_SHOTS)
				status.setText("In use now: your saved Precise calibration.");
			else if(savedAim.shots == ZAPPER_AIM_SHOTS)
				status.setText("In use now: your saved Quick calibration.");
			else
				status.setText("In use now: your saved calibration.");
		}
		else if(ZapperAimSavedButUnusable(player))
		{
			status.setColor(Rgb(255, 140, 120));
			status.setText("Your saved calibration was damaged, so the stock aim is in use. Please calibrate again.");
		}
		else
			status.setText("In use now: the stock aim (not calibrated).");
	};

	// Settings are written now, on this thread, and the result said: a calibration is never lost without a word
	auto saveFailed = [&](const char * what)
	{
		char msg[640];
		const char * path = PrefsFilePath();
		snprintf(msg, sizeof(msg), Tr("The %s couldn't be written to %s. It stays in use until FCE Ultra GX closes, which tries to save it again."),
			Tr(what), path[0] ? path : Tr("the SD card or USB drive"));
		ErrorPrompt(msg);
	};
	int savedFrames = 0;

	auto enterPhase = [&](Phase p)
	{
		phase = p;
		view.phase = p;
		view.markerShown = false;
		sight.shown = false;
		status.setColor(Rgb(255, 210, 90));
		status.setText(nullptr);
		hint.setText(nullptr);
		title.setFontSize(p == Phase::CAPTURE ? 22 : 26); // the capture instruction fits one line

		switch(p)
		{
			case Phase::INTRO:
				setWrapWidth(pic.w - 48.0f);
				title.setText(introTitle);
				if(namePlayer)
					body.setFormat("Player %d: carefully shoot at the targets with Wii Remote %d, standing where you play.", player + 1, playerChan + 1);
				else
					body.setText("Carefully shoot at the targets using the sights.");
				showIntroStatus();
				hint.setText("Hold the Wii Remote the way you play and pull the trigger at each target. Precise takes nine shots and aims best at the edges. HOME cancels.");
				{
					// Two rows of buttons along the bottom of the picture - the two kinds of calibration, then Reset Aim
					// and Close - and the text above them, however many lines it takes. The kind already saved is the
					// one selected.
					const float row2 = pic.y + pic.h - 12.0f - MENU_BTN_SHORT_H * 0.5f;
					const float row1 = row2 - (MENU_BTN_SHORT_H * 0.5f + 12.0f + MENU_BTN_LONG_H * 0.5f);
					const float block = placeText(0.0f);
					placeText(std::max(pic.y + 8.0f, row1 - MENU_BTN_LONG_H * 0.5f - 12.0f - block));
					placeRow({ &quickBtn, &preciseBtn }, row1, nullptr);
					if(ZapperAimActive(player))
						placeRow({ &resetAimBtn, &closeBtn }, row2, nullptr, true);
					else
						placeRow({ &closeBtn }, row2, nullptr, true);
					MenuMainWindow().changeFocus(&w);
					w.resetState();
					(ZapperAimActive(player) && savedAim.shots == ZAPPER_AIM_PRECISE_SHOTS ? preciseBtn : quickBtn).setState(STATE::SELECTED);
				}
				break;

			case Phase::CAPTURE:
				lockChan = playerChan; // only this player's Wii Remote shoots
				current = 0;
				shotMessage = false;
				noTrackingFrames = 0;
				for(int c = 0; c < 4; c++)
				{
					windows[c].clear();
					// a trigger still held from before (say, the Start click with a remapped trigger) is not a shot
					armed[c] = !(controller[c] && (controller[c]->getPadData().hw_buttons_h[INPUT_HW_WIIMOTE] & fire));
				}
				// only one target is up at a time, and the text keeps to the other half: it can use the full width
				setWrapWidth(pic.w - 32.0f);
				title.setText("Carefully shoot at the targets using the sights.");
				placeRow({}, 0, nullptr);
				break;

			case Phase::PREVIEW:
				// below the corner targets and above the centre one: nothing beside it
				setWrapWidth(pic.w - 32.0f);
				title.setText("Check your aim");
				body.setText("The crosshair shows where the Zapper will hit.");
				placeText(upperY + kTargetSize * 0.5f + 8.0f);
				placeRow({ &saveBtn, &retryBtn, &cancelBtn }, (centerY + lowerY) * 0.5f, &saveBtn);
				break;

			case Phase::FAILED:
				setWrapWidth(pic.w - 48.0f);
				title.setText("That calibration can't be used");
				placeRow({ &retryBtn, &cancelBtn }, centerY + 110.0f, &retryBtn);
				break;

			case Phase::SAVED:
				setWrapWidth(pic.w - 48.0f);
				title.setText(savedTitle);
				body.setText("It is in use now, and loads every time FCE Ultra GX starts.");
				status.setColor(Rgb(170, 220, 170));
				status.setFormat("Saved in %s", PrefsFilePath());
				placeText(centerY - 120.0f);
				placeRow({ &closeBtn }, centerY + 110.0f, &closeBtn);
				savedFrames = 0;
				break;
		}
		view.current = current;
	};

	// The capture text sits on the other side of the centre from the target being shot at
	auto placeCaptureText = [&]()
	{
		body.setFormat("Target %d of %d  -  HOME cancels", current + 1, shotCount);
		const ZapperAimPoint & t = targets[current];
		const float gap = kTargetSize * 0.5f + 12.0f;
		if(current == ZAPPER_AIM_CENTER || t.y < centerY)
			placeText(centerY + gap);
		else
		{
			const float block = placeText(0.0f);
			placeText(centerY - gap - block);
		}
	};

	// Size of the centre check in NES pixels, for the preview's status line
	auto nesPixels = [&](double dx, double dy) -> double
	{
		const double sx = pic.fw / (double)pic.w, sy = pic.fh / (double)pic.h;
		return sqrt(dx * sx * dx * sx + dy * sy * dy * sy);
	};

	auto finishCapture = [&]()
	{
		fit = ZapperAim_Calibrate(mode, shots, targets, pic.w, pic.h);
		if(fit.status == ZapperAimFitStatus::OK)
		{
			enterPhase(Phase::PREVIEW);
			status.setColor(Rgb(170, 220, 170));
			status.setFormat("Center check: %.1f pixels off", nesPixels(fit.centerErrX, fit.centerErrY));
			placeText(upperY + kTargetSize * 0.5f + 8.0f);
			return;
		}

		enterPhase(Phase::FAILED);
		status.setColor(Rgb(255, 140, 120));
		switch(fit.status)
		{
			case ZapperAimFitStatus::CENTER_MISSED:
				body.setText("The center shot is the check on the others, and it landed too far from its target (marked).");
				status.setFormat("Center check: %.1f pixels off. Try again, firing only when the sights are on the target.",
					nesPixels(fit.centerErrX, fit.centerErrY));
				view.markerShown = true;
				view.markerX = (float)(targets[ZAPPER_AIM_CENTER].x + fit.centerErrX);
				view.markerY = (float)(targets[ZAPPER_AIM_CENTER].y + fit.centerErrY);
				break;
			case ZapperAimFitStatus::INCONSISTENT:
				body.setText("The shots don't agree with each other, so no single correction fits them.");
				status.setText("Try again, firing only when the sights are on the target.");
				break;
			default:
				body.setText("Those shots don't line up with the targets' positions (a shot at the wrong target, or the remote barely moved between them).");
				status.setText("Try again, shooting each target in turn from where you play.");
				break;
		}
		// above the centre target, which the failed check marks
		const float block = placeText(0.0f);
		placeText(std::max(pic.y + 8.0f, centerY - kTargetSize * 0.5f - 12.0f - block));
	};

	// While the screen is up it is all there is, and the menu pointer shows only where there is something to click:
	// never while shooting, and during the preview only over the buttons
	AloneOnMainWindow alone(w);
	PointerFilterScope pointerScope([&](int, const InputPadData & pad) -> bool
	{
		if(phase == Phase::CAPTURE)
			return false;
		if(phase == Phase::PREVIEW)
		{
			const float m = 24.0f;
			return pad.cursor_x >= rowX - m && pad.cursor_x <= rowX + rowW + m && pad.cursor_y >= rowY - m && pad.cursor_y <= rowY + rowH + m;
		}
		return true;
	});

	MenuUpdateGui(); // lay it out once before it takes the focus
	enterPhase(Phase::INTRO);

	while(true)
	{
		if(!MenuUpdateGui())
			return false; // the app is exiting

		bool home = false;
		for(int c = 0; c < 4; c++)
			if(controller[c] && (controller[c]->getPadData().buttons_d & INPUT_BTN_HOME))
				home = true;

		switch(phase)
		{
			case Phase::INTRO:
				if(home || closeBtn.getState() == STATE::CLICKED)
					return true;
				if(quickBtn.getState() == STATE::CLICKED || preciseBtn.getState() == STATE::CLICKED)
				{
					mode = preciseBtn.getState() == STATE::CLICKED ? ZapperAimMode::PRECISE : ZapperAimMode::QUICK;
					shotCount = ZapperAim_TargetLayout(mode, pic.x, pic.y, pic.w, pic.h, targets);
					view.count = shotCount;
					enterPhase(Phase::CAPTURE);
					placeCaptureText();
				}
				else if(resetAimBtn.getState() == STATE::CLICKED)
				{
					resetAimBtn.resetState();
					const bool reset = MenuConfirm("Reset Aim", "Go back to the stock Zapper aim? The saved calibration will be removed.", "Reset Aim", "Cancel");
					if(reset)
					{
						savedAim.valid = false;
						if(!SavePrefsAndWait())
							saveFailed("stock aim");
					}
					enterPhase(Phase::INTRO);
				}
				break;

			case Phase::CAPTURE:
			{
				if(home)
					return true;

				bool anyTracking = false;
				for(int c = 0; c < 4; c++)
				{
					if(!controller[c])
						continue;
					const InputPadData & pad = controller[c]->getPadData();
					windows[c].push({ pad.irRawX, pad.irRawY, pad.irRawTracking });
					if(pad.irRawTracking && (lockChan < 0 || lockChan == c))
						anyTracking = true;

					const bool held = (pad.hw_buttons_h[INPUT_HW_WIIMOTE] & fire) != 0;
					const bool pressed = (pad.hw_buttons_d[INPUT_HW_WIIMOTE] & fire) != 0;
					if(!held)
						armed[c] = true; // released: the next press is a shot
					if(!pressed || !armed[c])
						continue;
					armed[c] = false; // one sample per press

					if(lockChan >= 0 && c != lockChan)
					{
						status.setColor(Rgb(255, 210, 90));
						if(namePlayer)
							status.setFormat("This is Player %d's calibration: shoot with Wii Remote %d.", player + 1, lockChan + 1);
						else
							status.setFormat("Calibrate with Wii Remote %d.", lockChan + 1);
						shotMessage = true;
						continue;
					}

					ZapperAimPoint p;
					const ZapperAimSampleWindow::Result result = windows[c].capture(&p);
					if(result != ZapperAimSampleWindow::Result::OK)
					{
						status.setColor(Rgb(255, 140, 120));
						if(result == ZapperAimSampleWindow::Result::LOST_TRACKING)
							status.setText("The Wii Remote lost sight of the sensor bar. Aim at the target from where you play, and fire again.");
						else
							status.setText("The sights moved while firing. Hold them steady on the target, and fire again.");
						shotMessage = true;
						continue;
					}

					shots[current] = p;
					lockChan = c;
					windows[c].clear(); // the next shot is only the readings taken after this one
					platform->getInput()->setRumble(c, true);
					shotMessage = false;
					status.setText(nullptr);
					current++;
					if(current >= shotCount)
						break;
					view.current = current;
					placeCaptureText();
				}

				if(current >= shotCount)
				{
					finishCapture();
					break;
				}

				// Say so when nothing can see the sensor bar (after a moment, not on a blink)
				noTrackingFrames = anyTracking ? 0 : noTrackingFrames + 1;
				if(!shotMessage)
				{
					status.setColor(Rgb(255, 210, 90));
					status.setText(noTrackingFrames > 30 ? "Point the Wii Remote at the screen: it can't see the sensor bar." : nullptr);
				}
				break;
			}

			case Phase::PREVIEW:
			{
				if(home || cancelBtn.getState() == STATE::CLICKED)
					return true;
				if(saveBtn.getState() == STATE::CLICKED)
				{
					savedAim = fit.profile;
					savedAim.valid = true;
					if(!SavePrefsAndWait())
					{
						saveFailed("calibration");
						return true;
					}
					enterPhase(Phase::SAVED);
					break;
				}
				if(retryBtn.getState() == STATE::CLICKED)
				{
					enterPhase(Phase::CAPTURE);
					placeCaptureText();
					break;
				}

				// The candidate aim, from this frame's reading, through the same mapping the game uses
				sight.shown = false;
				if(lockChan >= 0 && controller[lockChan])
				{
					const InputPadData & pad = controller[lockChan]->getPadData();
					int fx, fy;
					double cx, cy;
					if(pad.irRawUsable && ZapperAim_Apply(fit.profile, pad.irRawX, pad.irRawY, &cx, &cy))
					{
						if(emu->mapPointerToFrame((float)cx, (float)cy, false, &fx, &fy))
						{
							sight.frameX = fx;
							sight.frameY = fy;
							sight.shown = true;
						}
					}
				}
				break;
			}

			case Phase::FAILED:
				if(home || cancelBtn.getState() == STATE::CLICKED)
					return true;
				if(retryBtn.getState() == STATE::CLICKED)
				{
					enterPhase(Phase::CAPTURE);
					placeCaptureText();
				}
				break;

			case Phase::SAVED:
				// back to the menu after a few seconds, or at once with Close / HOME
				if(home || closeBtn.getState() == STATE::CLICKED || ++savedFrames > 180)
					return true;
				break;
		}
	}
}

#else // no Wiimote IR camera on this platform

bool ZapperCalibrationAvailable()
{
	return false;
}

bool ZapperCalibrationScreen(int)
{
	return true;
}

#endif
