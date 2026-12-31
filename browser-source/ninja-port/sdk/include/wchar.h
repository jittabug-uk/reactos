#ifndef NINJA_SDK_WCHAR_H
#define NINJA_SDK_WCHAR_H
/* Native restartable conversion state storage. Wide-character conversion
 * operations are not available yet; no conversion functions are declared. */
#include <stddef.h>
#include <stdint.h>
typedef struct { uint32_t codepoint; uint8_t remaining, expected, reserved[2]; } mbstate_t;
#endif
