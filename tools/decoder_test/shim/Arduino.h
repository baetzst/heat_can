// Minimal host shim so src/decoder.cpp can be compiled and tested on a PC.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#define PROGMEM
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define memcpy_P memcpy
#define strlen_P strlen
#define strlcpy_P strlcpy
