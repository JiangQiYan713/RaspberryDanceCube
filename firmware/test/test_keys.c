// Host-side tests for the key state machine: cc -I../src test_keys.c ../src/keys.c
#include <stdio.h>
#include <stdlib.h>
#include "keys.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

typedef struct { int key; int pressed; uint64_t t; } ev_t;
static ev_t evs[64];
static int nev;
static void on_ev(int key, bool pressed, uint64_t t, void *ctx) { (void)ctx; evs[nev++] = (ev_t){key, pressed, t}; }

static void setup(keys_t *ks, uint32_t levels) {
    keys_init(ks, levels, 0);
    ks->on_event = on_ev;
    nev = 0;
}

#define MS 1000ull
#define S  1000000ull

static void test_normal_boot_and_press(void) {
    keys_t ks; setup(&ks, 0);
    CHECK(keys_first_fault(&ks) == -1);
    CHECK(keys_effective_mask(&ks) == 0);
    keys_update(&ks, 1u << 2, 100 * MS);           // key3 pressed
    CHECK(nev == 1 && evs[0].key == 2 && evs[0].pressed && evs[0].t == 100 * MS); // reported immediately
    CHECK(keys_effective_mask(&ks) == (1u << 2));
    keys_update(&ks, 0, 200 * MS);
    CHECK(nev == 2 && !evs[1].pressed);
    CHECK(ks.k[2].press_count == 1);
}

static void test_debounce(void) {
    keys_t ks; setup(&ks, 0);
    keys_update(&ks, 1, 10 * MS);                   // press
    keys_update(&ks, 0, 11 * MS);                   // chatter 1 ms later: ignored
    keys_update(&ks, 1, 12 * MS);
    keys_update(&ks, 0, 13 * MS);
    CHECK(nev == 1);
    CHECK(keys_effective_mask(&ks) == 1);
    keys_update(&ks, 0, 15 * MS);                   // 5 ms after edge: accepted
    CHECK(nev == 2 && !evs[1].pressed);
    CHECK(ks.k[0].press_count == 1);
}

static void test_boot_fault(void) {
    keys_t ks; setup(&ks, 0x3F);                    // nothing plugged in: all HIGH
    CHECK(keys_first_fault(&ks) == 0);
    for (int i = 0; i < NUM_KEYS; i++) CHECK(ks.k[i].fault == FAULT_BOOT);
    keys_update(&ks, 0x3F, 20 * S);                 // never reported, never STUCK events
    CHECK(keys_effective_mask(&ks) == 0);
    CHECK(nev == 0);
    keys_update(&ks, 0x3E, 21 * S);                 // key1 plugged in -> reads released
    CHECK(ks.k[0].fault == FAULT_NONE);
    CHECK(nev == 0);                                // no release event for a key never reported
    CHECK(keys_first_fault(&ks) == 1);
    keys_update(&ks, 0x3F, 22 * S);                 // key1 pressed: works now
    CHECK(nev == 1 && evs[0].key == 0 && evs[0].pressed);
    CHECK(keys_effective_mask(&ks) == 1);
}

static void test_stuck(void) {
    keys_t ks; setup(&ks, 0);
    keys_update(&ks, 1u << 5, 1 * S);
    keys_update(&ks, 1u << 5, 15 * S);              // 14 s: still a long hold
    CHECK(keys_effective_mask(&ks) == (1u << 5));
    keys_update(&ks, 1u << 5, 16 * S);              // 15 s: stuck
    CHECK(ks.k[5].fault == FAULT_STUCK);
    CHECK(keys_effective_mask(&ks) == 0);
    CHECK(nev == 2 && evs[1].key == 5 && !evs[1].pressed);
    keys_update(&ks, 1u << 5, 30 * S);              // no repeated events
    CHECK(nev == 2);
    keys_update(&ks, 0, 31 * S);                    // sensor recovers
    CHECK(ks.k[5].fault == FAULT_NONE && nev == 2);
    keys_update(&ks, 1u << 5, 32 * S);
    CHECK(nev == 3 && evs[2].pressed);
}

static void test_independent_keys(void) {
    keys_t ks; setup(&ks, 0);
    keys_update(&ks, 0x01, 10 * MS);
    keys_update(&ks, 0x03, 11 * MS);                // key2 1 ms later, not blocked by key1's debounce
    CHECK(nev == 2 && evs[1].key == 1);
    CHECK(keys_effective_mask(&ks) == 0x03);
}

int main(void) {
    test_normal_boot_and_press();
    test_debounce();
    test_boot_fault();
    test_stuck();
    test_independent_keys();
    if (failures) { printf("%d check(s) failed\n", failures); return 1; }
    printf("all key tests passed\n");
    return 0;
}
