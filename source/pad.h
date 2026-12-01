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

//! A usable Zapper sight calibration is saved (EmuSettings.zapperAim): the Wiimote aims through it
bool ZapperAimActive();
//! The calibrated aim on the UI canvas for this pad's Wiimote IR reading. False (and nothing written) when
//! there is no usable calibration or no IR reading: the stock pointer applies.
bool ZapperAimCanvasPoint(const InputPadData& pad, float* canvasX, float* canvasY);

void SetControllers();
void ResetControls(int cc = -1, int wc = -1);
void GetJoy();
bool isMenuRequested();

#endif
