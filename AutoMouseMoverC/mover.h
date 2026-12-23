/* Mouse moving logic (port of AutomaticMouseMover.cs and CursorHelper.cs). MIT license, see LICENSE. */
#ifndef MOVER_H
#define MOVER_H
#include <windows.h>

void MoverInitialize(int pixels, BOOL leftClick);
void MoverMoveMouse(void);

#endif
