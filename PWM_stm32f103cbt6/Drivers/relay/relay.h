#ifndef RELAY_H
#define RELAY_H

#include <stdbool.h>

/* The relay opens the NC load path when PB8 is driven HIGH. */
#define RELAY_LOAD_DISCONNECTED_LEVEL GPIO_PIN_SET
#define RELAY_LOAD_CONNECTED_LEVEL    GPIO_PIN_RESET

void Relay_Init(void);
void Relay_SetLoadEnabled(bool enabled);
void Relay_DisconnectForCellOvertemperature(void);
bool Relay_IsLoadEnabled(void);

#endif /* RELAY_H */
