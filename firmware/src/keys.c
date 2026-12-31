#include <stddef.h>
#include "keys.h"

static bool is_effective(const key_state_t *k) {
    return k->pressed && k->fault == FAULT_NONE;
}

static void emit(keys_t *ks, int i, bool pressed, uint64_t t) {
    if (ks->on_event) ks->on_event(i, pressed, t, ks->ctx);
}

void keys_init(keys_t *ks, uint32_t levels, uint64_t now_us) {
    ks->debounce_us = KEYS_DEFAULT_DEBOUNCE_US;
    ks->stuck_us = KEYS_DEFAULT_STUCK_US;
    ks->on_event = NULL;
    ks->ctx = NULL;
    for (int i = 0; i < NUM_KEYS; i++) {
        key_state_t *k = &ks->k[i];
        bool high = (levels >> i) & 1u;
        k->raw = high;
        k->pressed = high;
        k->last_edge = now_us;
        k->fault = high ? FAULT_BOOT : FAULT_NONE;
        k->press_count = 0;
    }
}

void keys_update(keys_t *ks, uint32_t levels, uint64_t now_us) {
    for (int i = 0; i < NUM_KEYS; i++) {
        key_state_t *k = &ks->k[i];
        k->raw = (levels >> i) & 1u;

        // Eager debounce: accept the first edge immediately, then hold off.
        if (k->raw != k->pressed && (now_us - k->last_edge) >= ks->debounce_us) {
            bool was = is_effective(k);
            k->pressed = k->raw;
            k->last_edge = now_us;
            if (k->pressed) {
                k->press_count++;
            } else {
                k->fault = FAULT_NONE; // reads "released" -> sensor works again
            }
            bool now_eff = is_effective(k);
            if (was != now_eff) emit(ks, i, now_eff, now_us);
        }

        if (is_effective(k) && (now_us - k->last_edge) >= ks->stuck_us) {
            k->fault = FAULT_STUCK;
            emit(ks, i, false, now_us);
        }
    }
}

uint8_t keys_effective_mask(const keys_t *ks) {
    uint8_t m = 0;
    for (int i = 0; i < NUM_KEYS; i++) {
        if (is_effective(&ks->k[i])) m |= (uint8_t)(1u << i);
    }
    return m;
}

int keys_first_fault(const keys_t *ks) {
    for (int i = 0; i < NUM_KEYS; i++) {
        if (ks->k[i].fault != FAULT_NONE) return i;
    }
    return -1;
}

const char *keys_fault_name(fault_t f) {
    switch (f) {
        case FAULT_BOOT:  return "BOOT";
        case FAULT_STUCK: return "STUCK";
        default:          return "OK";
    }
}
