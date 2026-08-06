#ifndef __FACTORY_TEST_H
#define __FACTORY_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/**
 * @brief Checks if the user wants to enter factory test mode and blocks execution if so.
 * Call this in app_main_init() before starting the main firmware.
 */
void factory_test_start(void);

#ifdef __cplusplus
}
#endif

#endif /* __FACTORY_TEST_H */
