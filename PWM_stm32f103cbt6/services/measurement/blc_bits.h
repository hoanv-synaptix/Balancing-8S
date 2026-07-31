#ifndef BLC_BITS_H
#define BLC_BITS_H

#include <stdint.h>

#define BLC_BIT(n)                 ((uint16_t)(1u << (n)))

#define BLC_BIT_CELL0              BLC_BIT(0)
#define BLC_BIT_CELL1              BLC_BIT(1)
#define BLC_BIT_CELL2              BLC_BIT(2)
#define BLC_BIT_CELL3              BLC_BIT(3)
#define BLC_BIT_CELL4              BLC_BIT(4)
#define BLC_BIT_CELL5              BLC_BIT(5)
#define BLC_BIT_CELL6              BLC_BIT(6)
#define BLC_BIT_CELL7              BLC_BIT(7)
#define BLC_BIT_CELL8              BLC_BIT(8)
#define BLC_BIT_CELL_L_EVEN        BLC_BIT(9)
#define BLC_BIT_CELL_L_ODD         BLC_BIT(10)
#define BLC_BIT_CELL_H_EVEN        BLC_BIT(11)
#define BLC_BIT_CELL_H_ODD         BLC_BIT(12)
#define BLC_BIT_EN                 BLC_BIT(13)

#define BLC_RESERVED_MASK          ((uint16_t)(BLC_BIT(14) | BLC_BIT(15)))
#define BLC_CELL_MASK              ((uint16_t)0x01FFu)
#define BLC_LOW_SELECTOR_MASK      ((uint16_t)(BLC_BIT_CELL_L_EVEN | BLC_BIT_CELL_L_ODD))
#define BLC_HIGH_SELECTOR_MASK     ((uint16_t)(BLC_BIT_CELL_H_EVEN | BLC_BIT_CELL_H_ODD))
#define BLC_SELECTOR_MASK          ((uint16_t)(BLC_LOW_SELECTOR_MASK | BLC_HIGH_SELECTOR_MASK))
#define BLC_LOGICAL_IDLE           ((uint16_t)0x0000u)

static inline uint16_t BLC_CellTapBit(uint8_t tap_index)
{
    return (tap_index <= 8u) ? BLC_BIT(tap_index) : 0u;
}

#endif /* BLC_BITS_H */
