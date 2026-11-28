#ifndef UI_NOTIFY_HPP
#define UI_NOTIFY_HPP

/**
 * @file ui_notify.hpp
 *
 * Messages from Home Assistant on the screen, and the display wake it can ask
 * for. A Home Assistant build only (main/CMakeLists.txt).
 *
 * Topics, under the device prefix:
 *
 *   message/set     in   the message: plain text or JSON (mqtt/ha_notify.hpp)
 *   message/clear   in   remove the message with this id; "" or "all": all
 *   message/shown   out  ON while a message is on the screen
 *   message/event   out  {"event_type":"dismissed","id":"..."}, not retained,
 *                        when somebody closes a message on the panel
 *   display/wake    in   wake the display, as a touch would, without a sound
 *
 * The inputs are events, so retained copies are ignored (OHEZ_MQTT_SUB_LIVE):
 * a panel must not show yesterday's message again after every reconnect.
 */

/** Claim the topics. Before ohez_mqtt_setup(), like ui_beep_mqtt_setup(). */
void ui_notify_setup(void);

/** Expire messages, take down a closed one, bring up the next one, and
 * publish the state. Every loop, online or not. */
void ui_notify_loop(void);

/** How many messages are in the queue now, for the status page. */
unsigned ui_notify_count(void);

#endif /* UI_NOTIFY_HPP */
