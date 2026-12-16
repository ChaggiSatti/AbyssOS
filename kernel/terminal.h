#pragma once
#include <stdint.h>

struct Window;
void terminal_key(uint8_t key);
void terminal_draw(const Window& window);
