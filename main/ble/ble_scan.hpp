#ifndef BLE_SCAN_HPP
#define BLE_SCAN_HPP

/**
 * @file ble_scan.hpp
 *
 * The beacon scanner: a duty cycle, a table of what is in range, and the
 * `ble/` half of the MQTT topic tree.
 *
 * The topic layout, the averaging and the eviction policy are all in
 * ble_scan.cpp.
 */

#include "ble_beacon.hpp"
#include "config/config.hpp"

/**
 * Bring up the radio if the settings ask for it.
 *
 * Reads ble.enabled once and never again, which is why that setting carries
 * SETTINGS_F_RESTART: the Bluetooth controller costs tens of kilobytes of RAM
 * that cannot be handed back, so a panel that is not scanning must never have
 * started it.
 */
void ble_scan_setup(Config &config);

/**
 * Run the duty cycle: start a window when one is due, drain what the last one
 * heard, and publish.
 *
 * Everything here happens on the caller's task. The stack's own task only
 * queues advertisements; see port_ble.h.
 */
void ble_scan_loop(Config &config);

/** Whether the scanner is actually running: the setting on, and a radio that
 * answered. False on a host, which has no Bluetooth no matter what the
 * configuration says -- the status row's glyph asks this rather than the
 * setting so it never claims a radio that is not there. */
bool ble_scan_active(void);

/** One advertiser in range, for the Systeminfo page. */
struct ble_scan_seen_s
{
    enum ble_beacon_kind_e kind;
    char   label[BLE_BEACON_LABEL_SIZE]; /* see ble_beacon_label() */
    int8_t rssi;                         /* the last window's average, dBm */
    float  distance_m;                   /* negative: no calibrated power, so none */
};

/**
 * The advertisers in the table that a whole window has heard, the most
 * interesting first: beacons before plain devices, the stronger signal
 * before the weaker -- the order the table itself evicts by, reversed.
 *
 * All of them, whatever "publish all devices" says: the setting decides what
 * goes to the broker, and this is the panel's own answer to "what can you
 * hear". Call it on the task that runs ble_scan_loop().
 *
 * @param total receives how many there are, which may be more than `max`.
 * @return how many were written to `out`.
 */
unsigned ble_scan_seen(struct ble_scan_seen_s *out, unsigned max, unsigned *total);

#endif // BLE_SCAN_HPP
