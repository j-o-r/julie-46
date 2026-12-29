/* SPDX-License-Identifier: MPL-2.0 */
#ifndef JULIE46_BLE_H
#define JULIE46_BLE_H

/*  Bluetooth MIDI on the FM-1 (fm1.toml ble = true, ble_stack = "own",
 *  ble_central): the BLE page of the GLO bus drives it.
 *
 *    K1  Bluetooth on or off (kept in OBJ_BLESET, and at power-on)
 *    K2  the device: walks the list a scan found
 *    K3  connect the pick, or let it go
 *    K4  the link, as a word
 *
 *  fm1-base's lib/btdev keeps the scan, the pick and the words; this is the
 *  app's side of it. A build without Bluetooth (tools/build.py --no-ble) gives
 *  the same calls with nothing behind them, so the page is the same everywhere. */

enum { BLE_K_SWITCH = 0, BLE_K_DEVICE = 1, BLE_K_LINK = 2, BLE_K_STATUS = 3 };

void ble_page_init(void);                           /* app_init: the saved on/off setting */
int app_ble_off(void);                         /* 1: the player switched it off (APP_BLE_AT_BOOT) */
void ble_page_nudge(int slot, int detents);         /* one detent of K1..K4 on the BLE page */
void ble_page_text(int slot, char *out, int cap);   /* what the value box shows */
int ble_page_changed(void);                    /* 1: what the page shows has moved since the last frame */
/*  A pairing that waits for a code the device's user types (ble_stack = "own"): 1
 *  with the code written as six digits into out; 0 when none waits. */
int ble_page_passkey(char *out, int cap);

#endif
