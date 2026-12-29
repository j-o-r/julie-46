/* SPDX-License-Identifier: MPL-2.0 */
#include "ble.h"

#include "app.h"
#include "plat.h"

/*  The BLE page of the GLO bus: see ble.h. fm1-base's lib/btdev does the scan
 *  and the connecting; this keeps the on/off setting and the words.
 *
 *  APP_BLE_AT_BOOT (!app_ble_off()) is a platform macro, read at power-on:
 *  app_init runs ble_page_init, and app_ble_off loads the setting itself if the
 *  platform gets there first. A build without Bluetooth (FM1B_BLE 0) gives the
 *  same calls with nothing behind them, so the page is the same everywhere. */

#if FM1B_BLE
#include "btdev.h"
#endif

#define BLE_SET_MAGIC 0x424C0001u  /* "BL\1": the setting record */

static struct {
    uint32_t magic;
    uint8_t off;                   /* 1: the player switched Bluetooth off */
} ble_set;
static int ble_set_loaded;
#if FM1B_BLE
static uint8_t ble_seen;           /* the link and the list, as the last frame saw them */
static uint16_t ble_seen_n;
#endif

static void ble_set_load(void)
{
    if (ble_set_loaded)
        return;
    ble_set_loaded = 1;
    ble_set.magic = BLE_SET_MAGIC;
    ble_set.off = 0;
#if FM1B_BLE
    /*  Anything but this app's record (a foreign one, a bad length) leaves the
     *  default: Bluetooth on. */
    if (plat_store_load(OBJ_BLESET, &ble_set, sizeof ble_set) == (int)sizeof ble_set &&
        ble_set.magic == BLE_SET_MAGIC && ble_set.off <= 1u)
        return;
    ble_set.magic = BLE_SET_MAGIC;
    ble_set.off = 0;
#endif
}

int app_ble_off(void)
{
    ble_set_load();
    return (int)ble_set.off;
}

void ble_page_init(void)
{
    ble_set_loaded = 0;
    ble_set_load();
}

void ble_page_nudge(int slot, int detents)
{
    if (!detents)
        return;
    if (slot == BLE_K_SWITCH) {
#if FM1B_BLE
        int off = !ble_set.off;
        if (off == (int)ble_set.off)
            return;
        ble_set.off = (uint8_t)off;
        plat_ble_enable(!off);     /* off: the radio quiet; on: advertises (and scans) again */
        /*  A failed save (the flash busy or full) is not fatal: the setting
         *  holds until power-off and the next change tries again. */
        (void)plat_store_save(OBJ_BLESET, &ble_set, sizeof ble_set);
#else
        (void)ble_set;
#endif
    }
#if FM1B_BLE
    else if (slot == BLE_K_DEVICE) {
        int n = btdev_count();
        if (n > 0)
            btdev_choose(btdev_pick() + (detents > 0 ? 1 : -1));
    } else if (slot == BLE_K_LINK) {
        if (detents > 0)           /* (one turn, one press: no repeat while it connects) */
            (void)btdev_save();
    }
#endif
}

static void put(char *out, int cap, const char *s)
{
    int n = 0;
    if (!s)
        s = "";
    while (s[n] && n < cap - 1) {
        out[n] = s[n];
        n++;
    }
    out[n] = 0;
}

int ble_page_passkey(char *out, int cap)
{
    int k = -1, i;
#if FM1B_BLE
    k = plat_ble_passkey();
#endif
    if (k < 0 || k > 999999 || !out || cap < 7)
        return 0;
    out[6] = 0;
    for (i = 5; i >= 0; i--) {
        out[i] = (char)('0' + k % 10);
        k /= 10;
    }
    return 1;
}

/*  The value boxes are 67 px of FONT_B; a longer word grows its box (the draw
 *  does that), so nothing here is cut on purpose. */
void ble_page_text(int slot, char *out, int cap)
{
    if (!out || cap < 1)
        return;
    out[0] = 0;
    if (slot == BLE_K_SWITCH) {
        put(out, cap, ble_set.off ? "OFF" : "ON");
        return;
    }
#if FM1B_BLE
    if (slot == BLE_K_DEVICE) {
        char name[21];
        if (ble_set.off)
            put(out, cap, "-");
        else if (btdev_found(btdev_pick(), name, 0))
            put(out, cap, name);
        else if (btdev_busy())
            put(out, cap, btdev_name());
        else
            put(out, cap, "scan");
        return;
    }
    if (slot == BLE_K_LINK) {
        put(out, cap, btdev_busy() ? "let go" : "connect");
        return;
    }
    if (slot == BLE_K_STATUS) {
        const char *s;
        if (ble_set.off)
            s = "OFF";
        else if (btdev_ready())
            s = "CONNECTED";
        else if (btdev_busy())
            s = "LINKING";
        else if (plat_ble_connected())   /* a computer is on the FM-1 as a BLE-MIDI device */
            s = "USB DEV";
        else
            s = "IDLE";
        put(out, cap, s);
        return;
    }
#else
    if (slot == BLE_K_DEVICE || slot == BLE_K_LINK) {
        put(out, cap, "-");
        return;
    }
    if (slot == BLE_K_STATUS)
        put(out, cap, "NO BLE");
#endif
}

int ble_page_changed(void)
{
#if FM1B_BLE
    int n = btdev_count();
    uint8_t now = (uint8_t)(plat_ble_device() | (plat_ble_connected() << 3) | (plat_ble_state() << 4));
    if (now != ble_seen || (uint16_t)n != ble_seen_n) {
        ble_seen = now;
        ble_seen_n = (uint16_t)n;
        return 1;
    }
#endif
    return 0;
}
