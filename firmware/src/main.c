// RaspberryDanceCube controller firmware (Raspberry Pi Pico / Pico H, RP2040)
//
// Reads 6 LG-JT02 photointerrupters and presents them to the computer as a
// USB keyboard (S D F J K L), plus a USB serial port for diagnostics and
// firmware updates.
//
// Signal logic (LG-JT02 is open-collector, pulled up to 3.3 V):
//   light path clear   -> output LOW  -> key released
//   light path blocked -> output HIGH -> key pressed
//   sensor unplugged   -> HIGH (pull-up) -> looks pressed -> detected as a fault
//
// Fault handling (so a broken sensor can never hold a key down):
//   - a key that already reads "pressed" at power-up is a BOOT fault;
//   - a key held longer than the stuck limit (default 15 s) is a STUCK fault.
//   A faulted key is reported to the computer as released, and the fault
//   clears by itself as soon as the sensor reads "released" again.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "tusb.h"
#include "keys.h"

static const uint KEY_GPIO[NUM_KEYS] = {2, 3, 4, 5, 6, 7};
static const uint8_t KEY_CODE[NUM_KEYS] = {
    HID_KEY_S, HID_KEY_D, HID_KEY_F, HID_KEY_J, HID_KEY_K, HID_KEY_L,
};
static const char KEY_NAME[NUM_KEYS] = {'S', 'D', 'F', 'J', 'K', 'L'};

#define LED_GPIO PICO_DEFAULT_LED_PIN // GPIO25 on Pico / Pico H

#define BOOT_SETTLE_US       20000u     // wait for sensors to power up
#define EVENT_QUEUE_LEN      64

typedef struct {
    uint8_t key;
    bool pressed;
    uint64_t t_us;
} key_event_t;

static keys_t keys;

static key_event_t event_queue[EVENT_QUEUE_LEN];
static uint8_t eq_head, eq_tail;
static bool events_enabled;
static uint32_t cdc_dropped;

static uint8_t last_sent_mask = 0xFF;

static uint64_t bootsel_at_us; // 0 = not scheduled

// ---------------------------------------------------------------------------
// Serial helpers (never block the input loop)

static void cdc_printf(const char *fmt, ...) {
    if (!tud_cdc_connected()) return;
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
    if (tud_cdc_write_available() < (uint32_t)n) {
        cdc_dropped++;
        return;
    }
    tud_cdc_write(buf, (uint32_t)n);
}

// ---------------------------------------------------------------------------
// Keys

static void push_event(uint8_t key, bool pressed, uint64_t t) {
    uint8_t next = (uint8_t)((eq_head + 1) % EVENT_QUEUE_LEN);
    if (next == eq_tail) return; // full: drop (serial stream is best-effort)
    event_queue[eq_head] = (key_event_t){key, pressed, t};
    eq_head = next;
}

static void on_key_event(int key, bool pressed, uint64_t t_us, void *ctx) {
    (void)ctx;
    push_event((uint8_t)key, pressed, t_us);
}

static uint32_t read_levels(void) {
    uint32_t all = gpio_get_all();
    uint32_t levels = 0;
    for (int i = 0; i < NUM_KEYS; i++) {
        if ((all >> KEY_GPIO[i]) & 1u) levels |= 1u << i;
    }
    return levels;
}

static void keys_hw_init(void) {
    for (int i = 0; i < NUM_KEYS; i++) {
        gpio_init(KEY_GPIO[i]);
        gpio_set_dir(KEY_GPIO[i], GPIO_IN);
        // Internal pull-up as a backup; the external 4.7k pull-up does the real work.
        gpio_pull_up(KEY_GPIO[i]);
    }
    sleep_us(BOOT_SETTLE_US);
    keys_init(&keys, read_levels(), time_us_64());
}

// ---------------------------------------------------------------------------
// USB HID keyboard

static void hid_task(void) {
    uint8_t mask = keys_effective_mask(&keys);
    if (mask == last_sent_mask) return;
    if (!tud_mounted()) return;

    if (tud_suspended()) {
        if (mask) tud_remote_wakeup();
        return;
    }
    if (!tud_hid_ready()) return; // try again on the next loop

    uint8_t codes[6] = {0};
    int n = 0;
    for (int i = 0; i < NUM_KEYS && n < 6; i++) {
        if (mask & (1u << i)) codes[n++] = KEY_CODE[i];
    }
    if (tud_hid_keyboard_report(0, 0, codes)) {
        last_sent_mask = mask;
    }
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen) {
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize) {
    // Keyboard LED output report (Caps Lock etc.) - ignored.
}

void tud_mount_cb(void) { last_sent_mask = 0xFF; } // resend state after (re)connect

// ---------------------------------------------------------------------------
// Serial command line

static void print_status(void) {
    cdc_printf("fw %s  debounce %lums  stuck %lus  events %s  dropped %lu\r\n", FW_VERSION,
               (unsigned long)(keys.debounce_us / 1000), (unsigned long)(keys.stuck_us / 1000000),
               events_enabled ? "on" : "off", (unsigned long)cdc_dropped);
    for (int i = 0; i < NUM_KEYS; i++) {
        const key_state_t *k = &keys.k[i];
        cdc_printf("key%d %c GP%u level=%s state=%s fault=%s presses=%lu\r\n", i + 1, KEY_NAME[i],
                   KEY_GPIO[i], k->raw ? "HIGH" : "LOW", k->pressed ? "pressed" : "released",
                   keys_fault_name(k->fault), (unsigned long)k->press_count);
    }
}

static void print_help(void) {
    cdc_printf("commands:\r\n"
               "  status          key levels, states and faults\r\n"
               "  version         firmware version\r\n"
               "  events on|off   stream key events with us timestamps\r\n"
               "  debounce <ms>   0-20 (default 5, not saved)\r\n"
               "  stuck <s>       5-120 (default 15, not saved)\r\n"
               "  bootsel         reboot into USB drive mode for flashing\r\n"
               "  reboot          restart the controller\r\n");
}

static void handle_command(char *line) {
    char *cmd = strtok(line, " \t");
    char *arg = strtok(NULL, " \t");
    if (!cmd) return;

    if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) {
        print_help();
    } else if (!strcmp(cmd, "status")) {
        print_status();
    } else if (!strcmp(cmd, "version")) {
        cdc_printf("RaspberryDanceCube Controller %s\r\n", FW_VERSION);
    } else if (!strcmp(cmd, "events")) {
        if (arg && !strcmp(arg, "on")) events_enabled = true;
        else if (arg && !strcmp(arg, "off")) events_enabled = false;
        cdc_printf("events %s\r\n", events_enabled ? "on" : "off");
    } else if (!strcmp(cmd, "debounce")) {
        if (arg) {
            long v = strtol(arg, NULL, 10);
            if (v >= 0 && v <= 20) keys.debounce_us = (uint32_t)v * 1000u;
        }
        cdc_printf("debounce %lums\r\n", (unsigned long)(keys.debounce_us / 1000));
    } else if (!strcmp(cmd, "stuck")) {
        if (arg) {
            long v = strtol(arg, NULL, 10);
            if (v >= 5 && v <= 120) keys.stuck_us = (uint32_t)v * 1000000u;
        }
        cdc_printf("stuck %lus\r\n", (unsigned long)(keys.stuck_us / 1000000));
    } else if (!strcmp(cmd, "bootsel")) {
        cdc_printf("rebooting into BOOTSEL...\r\n");
        bootsel_at_us = time_us_64() + 100000;
    } else if (!strcmp(cmd, "reboot")) {
        cdc_printf("rebooting...\r\n");
        tud_cdc_write_flush();
        watchdog_reboot(0, 0, 100);
    } else {
        cdc_printf("unknown command '%s', type help\r\n", cmd);
    }
}

static void cdc_task(void) {
    static char line[64];
    static uint8_t len;

    while (tud_cdc_available()) {
        int c = tud_cdc_read_char();
        if (c < 0) break;
        if (c == '\r' || c == '\n') {
            if (len) {
                line[len] = '\0';
                cdc_printf("\r\n");
                handle_command(line);
                len = 0;
            }
        } else if (c == 0x08 || c == 0x7F) {
            if (len) len--;
        } else if (len < sizeof(line) - 1 && c >= 0x20 && c < 0x7F) {
            line[len++] = (char)c;
            if (tud_cdc_connected()) tud_cdc_write_char((char)c); // echo
        }
    }

    while (eq_tail != eq_head) {
        key_event_t e = event_queue[eq_tail];
        eq_tail = (uint8_t)((eq_tail + 1) % EVENT_QUEUE_LEN);
        if (events_enabled) {
            cdc_printf("E %d %c %llu\r\n", e.key + 1, e.pressed ? 'D' : 'U',
                       (unsigned long long)e.t_us);
        }
    }

    tud_cdc_write_flush();
}

// "1200 baud touch": opening the port at 1200 baud reboots into BOOTSEL,
// so the computer can update the firmware without anyone pressing a button.
void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *coding) {
    if (coding->bit_rate == 1200) bootsel_at_us = time_us_64() + 100000;
}

// ---------------------------------------------------------------------------
// Status LED
//   3 quick blinks at power-up      firmware is running
//   on while any key is pressed     normal
//   N blinks, pause, repeat         key N has a fault (first faulted key)

static void led_task(void) {
    uint32_t ms = (uint32_t)(time_us_64() / 1000);
    bool on;

    if (ms < 600) {
        on = (ms / 100) % 2 == 0;
    } else if (keys_effective_mask(&keys)) {
        on = true;
    } else {
        int f = keys_first_fault(&keys);
        if (f < 0) {
            on = false;
        } else {
            uint32_t blinks = (uint32_t)f + 1;
            uint32_t period = blinks * 300 + 1000;
            uint32_t p = ms % period;
            on = p < blinks * 300 && (p % 300) < 150;
        }
    }
    gpio_put(LED_GPIO, on);
}

// ---------------------------------------------------------------------------

int main(void) {
    gpio_init(LED_GPIO);
    gpio_set_dir(LED_GPIO, GPIO_OUT);

    keys_hw_init();
    keys.on_event = on_key_event;
    tud_init(0);

    while (true) {
        tud_task();
        keys_update(&keys, read_levels(), time_us_64());
        hid_task();
        cdc_task();
        led_task();

        if (bootsel_at_us && time_us_64() >= bootsel_at_us) {
            gpio_put(LED_GPIO, false);
            reset_usb_boot(0, 0);
        }
    }
}
