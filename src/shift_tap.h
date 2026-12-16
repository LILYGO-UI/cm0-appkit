#ifndef LILYGO_UI_SHIFT_TAP_H
#define LILYGO_UI_SHIFT_TAP_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* evdev key codes and SDL scancodes both fit in 768 bits. Track overlapping
 * strokes even when their release order differs from their press order. */
typedef struct {
    uint8_t down[96];
    uint16_t held;
    const void *shift_target;
} lilygo_shift_tap_t;

/* value: 0 release, 1 press, 2 repeat. Only a Shift key supplies a target. */
static inline bool lilygo_shift_tap_key(lilygo_shift_tap_t *state, unsigned code,
                                        int value, const void *target)
{
    if (code >= sizeof(state->down) * 8) {
        state->shift_target = NULL;
        return false;
    }
    uint8_t *byte = &state->down[code / 8];
    const uint8_t bit = (uint8_t)(1u << (code % 8));
    if (value != 0) {
        if (!(*byte & bit)) {
            state->shift_target = (value == 1 && state->held == 0) ? target : NULL;
            *byte |= bit;
            ++state->held;
        }
        return false;
    }
    const bool tapped = (*byte & bit) && target && target == state->shift_target;
    state->shift_target = NULL;
    if (*byte & bit) {
        *byte &= (uint8_t)~bit;
        --state->held;
    }
    return tapped;
}

#endif
