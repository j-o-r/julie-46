/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "julie-46"
#define APP_SPLASH_RGB RGB(80, 220, 120)   /* the name on the splash: green, as the panel */
/*  gfx.c PALETTES: 0 GREEN, 1 AMBER, 2 CYAN, 3 RED, 4 MONO. Green is the
 *  highlight colour. The five steps are neutral greys for rules, labels and
 *  inactive text, and only the two brightest carry the hue: the value and the
 *  box round it, which is what the player is turning. */
#define APP_PALETTE 0u
#define APP_BLOCK 128u
/*  A 128-sample block is 2.9 ms, and the USB record ring only holds 2.4 ms
 *  ahead of the render. The reverb uses more than that. The ring then
 *  repeats the last sample into the recording, and the tank rings the
 *  repeat. One extra half (FM1B_UAC_DEEP) keeps the ring fed for a render
 *  that takes the whole block. The 4 KB ring sits in the pool. */
#define FM1B_UAC_DEEP 1
#define APP_TOUCH

/*  Bluetooth MIDI (fm1.toml ble = true, ble_stack = "own", ble_central): the
 *  FM-1 connects to a BLE-MIDI keyboard as the central, and answers a computer
 *  or tablet as a peripheral. APP_BTDEV brings lib/btdev (the scan list, the
 *  pick, connect and let go, in words); the BLE group page in GLO drives it.
 *  Bluetooth starts at power-on unless the player switched it off on that
 *  page: APP_BLE_AT_BOOT below. */
#define APP_BTDEV
#define APP_BLE_AT_BOOT (!app_ble_off())
int app_ble_off(void);

/*  The watchdog probe (probe.c): a SysEx readout of what the audio interrupt
 *  and the main loop were doing when the FM-1 reset itself, and the clear.
 *  APP_SYSEX gives the platform the app_sysex hook to hand it over. */
#define APP_SYSEX

/*  The radio's link layer, kept small: 27 octets a PDU (data length
 *  extension off, as M-VAVE's stock firmware runs it) and an ATT MTU that
 *  fits one of them. With the 251-octet default every packet was a 35-block
 *  software AES-CCM and the BLE interrupt starved the main loop (isr_max_us
 *  319 ms in the radio log, then a watchdog reset). One PDU a connection
 *  event either way: a MIDI message is a few octets, and a notification
 *  larger than 27 would take ten events to arrive. Define before the radio's
 *  headers (bt/ble/ble_cfg.h keeps what it is given). */
#define BLE_LL_MAX_OCTETS 27u
#define BLE_ATT_MTU_MAX 23u

/* Banks hold the 128 patches, sixteen slots each. The eight kit ids
 * stay in the map, ahead of the panel calibration at 0xDC000, so those
 * addresses do not move. Nothing writes a kit. */
enum {
    OBJ_SETTINGS,
    OBJ_PANEL,
    OBJ_BLE,
    OBJ_BANK0,
    OBJ_BANK1,
    OBJ_BANK2,
    OBJ_BANK3,
    OBJ_BANK4,
    OBJ_BANK5,
    OBJ_BANK6,
    OBJ_BANK7,
    OBJ_KIT0,
    OBJ_KIT1,
    OBJ_KIT2,
    OBJ_KIT3,
    OBJ_KIT4,
    OBJ_KIT5,
    OBJ_KIT6,
    OBJ_KIT7,
    OBJ_BLESET,  /* the Bluetooth on/off setting: one byte, at the free pair above the kits */
    OBJ_NOBJ
};
#define APP_STORE_MAP                                                                                \
    {                                                                                                \
        0xFC000u, 0xDC000u, 0xDE000u, 0x97000u, 0x99000u, 0x9B000u, 0x9D000u, 0x9F000u, 0xA1000u,   \
            0xA3000u, 0xA5000u, 0xA7000u, 0xA9000u, 0xAB000u, 0xAD000u, 0xAF000u, 0xB1000u,         \
            0xB3000u, 0xB5000u, 0xB7000u                                                             \
    }

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_HOST_EXPECT
#ifdef PLAT_HOST
int app_expect(const char *what, int *got);
#endif
