/****************************************************************************
 * FCE Ultra GX
 *
 * zappercalibration.h
 *
 * The Zapper sight calibration, opened from the game menu (Wii): five shots at
 * targets placed in the visible game picture, a fitted correction, a live
 * preview of the corrected aim, then Save, Retry or Cancel.
 ***************************************************************************/
#pragma once

/**
 * Whether the calibration can run here: a Wii, where the Wiimote's IR camera reading is available. The game menu
 * shows its Calibrate button only then, and only while the Zapper is the controller.
 */
bool ZapperCalibrationAvailable();

/**
 * Runs `player`'s calibration (0 Player 1, 1 Player 2; shot with that player's Wii Remote) over the paused game until
 * it is closed. EmuSettings.zapperAim[player] changes only through Save
 * (the new fit) or Reset Aim (back to the stock pointer); either one saves the settings.
 * False if the application is exiting.
 */
bool ZapperCalibrationScreen(int player);
