/****************************************************************************
 * FCE Ultra GX
 *
 * Daryl Borth 2008-2026
 *
 * pad.h
 *
 * Controller input
 ****************************************************************************/

#ifndef _PAD_H_
#define _PAD_H_

#include "fceugx.h"
#include "drivers/InputData.h"

#define MAXJP 			11

extern int playerMapping[4];
extern uint32_t btnmap[CTRL_BTN_MAPPINGS][INPUT_HW_MAX][MAXJP];

//! Zappers in play while the Zapper is the controller: 2 with Two Zappers (EmuSettings.zapperTwoPlayers), else 1
int ZapperPlayerCount();
//! A usable Zapper sight calibration is saved for `player` (EmuSettings.zapperAim[player]): their Wiimote aims through it
bool ZapperAimActive(int player);
//! `player`'s calibrated aim on the UI canvas for this pad's Wiimote IR reading. False (and nothing written) when
//! there is no usable calibration or no IR reading: the stock pointer applies.
bool ZapperAimCanvasPoint(int player, const InputPadData& pad, float* canvasX, float* canvasY);

void SetControllers();
void ResetControls(int cc = -1, int wc = -1);
void GetJoy();
bool isMenuRequested();

#endif
