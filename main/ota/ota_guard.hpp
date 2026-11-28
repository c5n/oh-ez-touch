/**
 * @file ota_guard.hpp
 *
 * A way back from a firmware that installs but keeps crashing, without a new
 * bootloader.
 *
 * ESP-IDF's own rollback (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) lives in the
 * bootloader, and an update over the air never replaces the bootloader: the
 * panels in the field would need a serial flash to get it. So the application
 * does what it can by itself:
 *
 * - Before the restart into a new image, ota_fetch.cpp calls ota_guard_arm().
 *   It records in NVS which partition the panel ran from.
 * - Early in every boot, ota_guard_boot() counts the boots that follow a
 *   crash (panic or watchdog). After OTA_GUARD_CRASHES of them it sets the
 *   recorded partition to boot again and restarts.
 * - ota_guard_loop() disarms once the new image has run for
 *   OTA_GUARD_HEALTHY_S seconds.
 *
 * What it cannot catch: a crash before ota_guard_boot() runs (it runs right
 * after the NVS store comes up), and an image that runs but does not work
 * (no WLAN, no MQTT) without crashing. An image the bootloader refuses
 * outright is not booted at all; the bootloader falls back by itself.
 *
 * The web upload (POST /update) does not arm it: it is the recovery path.
 */
#ifndef OTA_GUARD_HPP
#define OTA_GUARD_HPP

/** Crashes in a row, each before OTA_GUARD_HEALTHY_S, that send the panel back. */
#define OTA_GUARD_CRASHES 3

/** Seconds a new image has to run to be kept. */
#define OTA_GUARD_HEALTHY_S 120

/** Record the running partition as the way back. Call after the new image is
 * set to boot and before the restart. */
void ota_guard_arm(void);

/** Count a crash of an armed image, and go back after OTA_GUARD_CRASHES.
 * Call early in setup, right after port_kv_init(). Does not return when it
 * goes back. */
void ota_guard_boot(void);

/** Disarm once the image has run OTA_GUARD_HEALTHY_S seconds. Call from the
 * loop. */
void ota_guard_loop(void);

#endif /* OTA_GUARD_HPP */
