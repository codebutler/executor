#pragma once

#include <cstdint>

/* The Macintosh's code of a key, by the kernel's; 0xFF: it has none. */
unsigned char macKeyOf(uint32_t key);
