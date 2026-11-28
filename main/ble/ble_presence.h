/**
 * @file ble_presence.h
 *
 * "Is one of my beacons near the panel?" -- the pure part: which advertiser
 * is on the list of known beacons, and when the answer changes.
 *
 * libc only, so that test/host reaches it. The scanner feeds it once per scan
 * window (ble/ble_scan.cpp). A Home Assistant build only uses it.
 */
#ifndef BLE_PRESENCE_H
#define BLE_PRESENCE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Whether an advertiser is on the list.
 *
 * The list holds tokens separated by commas, semicolons or blanks. A token
 * matches:
 *
 * - the hardware address, written with or without colons, in any case:
 *   "aa:bb:cc:dd:ee:ff" or "AABBCCDDEEFF";
 * - the beacon's identity, as `ble/<addr>/id` shows it, in any case;
 * - the start of an identity up to a '-': an iBeacon's UUID alone matches
 *   every major and minor under it, "<uuid>-1" every minor of major 1.
 *
 * @param list the setting; NULL or "" matches nothing
 * @param key  the address as 12 lower-case hex digits, as the scanner keys it
 * @param id   the identity, "" for a device without one
 */
bool ble_presence_listed(const char *list, const char *key, const char *id);

/** The near/far state with its hold time. Zero-initialised is "far". */
struct ble_presence_s
{
    bool     near;
    uint64_t last_near; /**< ms of the last window that heard one near */
};

/**
 * One scan window ended.
 *
 * Near starts with the first window that heard a listed beacon at or above the
 * threshold, and ends `hold_ms` after the last such window. The hold is what
 * keeps one weak window -- a beacon in a pocket, a body in the way -- from
 * flipping the state.
 *
 * @return true when `near` changed.
 */
bool ble_presence_update(struct ble_presence_s *p, bool heard_near, uint64_t now,
                         uint64_t hold_ms);

#ifdef __cplusplus
}
#endif

#endif /* BLE_PRESENCE_H */
