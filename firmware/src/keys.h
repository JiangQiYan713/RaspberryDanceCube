// Key state machine: debounce + fault detection. No hardware access, so it
// can be unit-tested on a PC (see firmware/test).
#ifndef KEYS_H
#define KEYS_H

#include <stdbool.h>
#include <stdint.h>

#define NUM_KEYS 6

#define KEYS_DEFAULT_DEBOUNCE_US 5000u     // ignore chatter for 5 ms after an edge
#define KEYS_DEFAULT_STUCK_US    15000000u // a key held 15 s is treated as broken

typedef enum {
    FAULT_NONE = 0,
    FAULT_BOOT,  // already "pressed" at power-up (unplugged / broken / blocked)
    FAULT_STUCK, // held longer than stuck_us
} fault_t;

typedef struct {
    bool raw;            // last electrical reading (true = HIGH = pressed)
    bool pressed;        // debounced state
    uint64_t last_edge;  // time of last accepted edge (us)
    fault_t fault;
    uint32_t press_count;
} key_state_t;

// Called for every change of a key's *effective* state (pressed and not faulted).
typedef void (*key_event_fn)(int key, bool pressed, uint64_t t_us, void *ctx);

typedef struct {
    key_state_t k[NUM_KEYS];
    uint32_t debounce_us;
    uint32_t stuck_us;
    key_event_fn on_event;
    void *ctx;
} keys_t;

// levels: bit i set = key i reads HIGH (pressed)
void keys_init(keys_t *ks, uint32_t levels, uint64_t now_us);
void keys_update(keys_t *ks, uint32_t levels, uint64_t now_us);

// bit i set = key i should be reported to the computer as held
uint8_t keys_effective_mask(const keys_t *ks);
// index of the first faulted key, or -1
int keys_first_fault(const keys_t *ks);
const char *keys_fault_name(fault_t f);

#endif
