#include "../types.h"
#include "../input.h"
#include "../fceu.h"
#include "../ppu.h"
#include "../x6502.h"
#include "../palette.h"

void FCEU_DrawCursor(uint8 *buf, int xc, int yc);
void FCEU_DrawGunSight(uint8 *buf, int xc, int yc);
#ifdef FCEUGX
void FCEU_DrawGunSightPlayer2(uint8 *buf, int xc, int yc); // Two Zappers: Player 2's sight
#endif
