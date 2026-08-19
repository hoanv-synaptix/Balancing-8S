#ifndef DWIN_H
#define DWIN_H

#include <stdbool.h>
#include <stdint.h>

void DWIN_Init(void);
void DWIN_Process(uint32_t now_ms);
void DWIN_WriteWords(uint16_t vp, const uint16_t *data, uint8_t count);
void DWIN_RequestRead(uint16_t vp);
bool DWIN_IsConfigApplied(void);
bool DWIN_RequestSoftReset(void);
bool DWIN_IsResyncActive(void);

#endif
