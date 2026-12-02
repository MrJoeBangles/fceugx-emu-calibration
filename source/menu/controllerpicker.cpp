/****************************************************************************
 * FCE Ultra GX
 * Daryl Borth 2026
 * controllerpicker.cpp
 ***************************************************************************/
#include <string>
#include <vector>

#include "libgui/Gui.h"
#include "controllerpicker.h"
#include "menupopover.h"
#include "menu.h"
#include "fceugx.h"
#include "zapperholes.h"

namespace {

// The controllers preferences.cpp accepts (CTRL_ZAPPER..CTRL_PAD4), gamepads first, then the light gun
struct Kind {
	int ctrl;
	const char * detail;
	bool divider;	// a rule after it
};

const Kind kinds[] = {
	{ CTRL_PAD2,	"Two controllers, for one or two players.",	false },
	{ CTRL_PAD4,	"Four Score: up to four players.",			true },
	{ CTRL_ZAPPER,	"NES Zapper light gun.",					false },
};

const size_t kindCount = sizeof(kinds) / sizeof(kinds[0]);

} // namespace

const char * ControllerChipValue()
{
	return Tr(ctrlName[EmuSettings.controller]);
}

namespace {

// The Zapper Crosshair choices, in the order the Emulation page steps through them
struct Sight {
	int value;
	const char * name;
	const char * detail;
};

const Sight sights[] = {
	{ ZAPPER_SIGHT_CROSSHAIR,	"On",			"A crosshair follows your aim all the time." },
	{ ZAPPER_SIGHT_OFF,			"Off",			"Nothing over the game." },
	{ ZAPPER_SIGHT_BULLET_HOLE,	"Bullet Hole",	"No crosshair. Each shot leaves a bullet hole for a moment, so you can see where it went." },
	{ ZAPPER_SIGHT_RED_DOT,		"Red Dot",		"No crosshair. Each shot leaves a red dot for a moment, so you can see where it went." },
};

const size_t sightCount = ZAPPER_HOLES_SUPPORTED ? 4 : 2;

} // namespace

const char * ZapperSightChipValue()
{
	for(size_t i = 0; i < sightCount; i++)
		if(sights[i].value == EmuSettings.crosshair)
			return Tr(sights[i].name);
	return Tr(sights[0].name);
}

bool ChooseZapperSight(const GuiPopover::Anchor& anchor)
{
	std::vector<PickerItem> items;
	for(size_t i = 0; i < sightCount; i++)
	{
		PickerItem it;
		it.name = Tr(sights[i].name);
		MenuPopover_Wrap(it.lines, Tr(sights[i].detail), 44);
		it.current = sights[i].value == EmuSettings.crosshair;
		items.push_back(it);
	}

	const int chosen = MenuPopover_Pick(Tr("What shows where you aim?"), items, anchor);
	if(chosen < 0 || (size_t)chosen >= sightCount)
		return false;

	EmuSettings.crosshair = sights[chosen].value;
	return true;
}

bool ChooseController(const GuiPopover::Anchor& anchor)
{
	std::vector<PickerItem> items;
	for(size_t i = 0; i < kindCount; i++)
	{
		PickerItem it;
		it.name = Tr(ctrlName[kinds[i].ctrl]);
		MenuPopover_Wrap(it.lines, Tr(kinds[i].detail), 44);
		it.current = kinds[i].ctrl == EmuSettings.controller;
		it.divider = kinds[i].divider;
		items.push_back(it);
	}

	const int chosen = MenuPopover_Pick(Tr("Which controller is being emulated?"), items, anchor);
	if(chosen < 0 || (size_t)chosen >= kindCount)
		return false;

	EmuSettings.controller = kinds[chosen].ctrl;
	return true;
}
