#pragma once

#include <stdbool.h>
#include <stdint.h>

bool boot_jump_vectors_are_valid(uint32_t app_base);
void boot_jump_to_app(uint32_t app_base);
