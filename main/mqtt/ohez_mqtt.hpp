#ifndef OHEZ_MQTT_HPP
#define OHEZ_MQTT_HPP

/**
 * @file ohez_mqtt.hpp
 *
 * The MQTT client: what this panel tells a broker about itself, and the one
 * way the broker can talk back.
 *
 * Named ohez_* rather than mqtt_* because esp-mqtt's public header is
 * "mqtt_client.h" and main/ is on this component's own include path -- an
 * ohez_mqtt.hpp cannot be mistaken for it, in either direction.
 *
 * The topic layout, and why it is what it is, is in ohez_mqtt.cpp.
 */

#include "config/config.hpp"

#include "sdkconfig.h"

/* Home Assistant discovery and the firmware update entity: in a Home
 * Assistant build only. An openHAB build compiles neither the setting nor the
 * code (main/CMakeLists.txt), so nothing can switch them on there. */
#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
#define OHEZ_MQTT_DISCOVERY 1
#else
#define OHEZ_MQTT_DISCOVERY 0
#endif

/** Record the settings. Does not connect: that happens on the first
 * ohez_mqtt_loop() after the link is up, which is why main.cpp calls the loop
 * from inside its online guard. */
void ohez_mqtt_setup(Config *config);

/**
 * Connect if the settings say to, publish what is due, and apply whatever the
 * broker asked for since the last call.
 *
 * Everything that touches Config, LVGL or the display happens here, on the
 * caller's task. The client's own task only ever records what arrived.
 */
void ohez_mqtt_loop(Config &config);

/**
 * The settings changed. Only records the request.
 *
 * Called from settings_apply_live(), so from the web server's task as well as
 * the panel's: reconnecting to a broker and republishing three dozen retained
 * topics is not something to do from a POST handler. The next
 * ohez_mqtt_loop() restarts the client if the broker moved, and republishes
 * the settings either way.
 */
void ohez_mqtt_request_reconfigure(void);

#if CONFIG_MQTT_TRANSPORT_SSL
/** The stored blob the broker's certificate is checked against: one or more
 * CA certificates in PEM. Written through POST /api/mqtt_ca. */
#define OHEZ_MQTT_CA_FILE "mqtt_ca.pem"

/** What the web server's body limit leaves for it. */
#define OHEZ_MQTT_CA_MAX 4096

/**
 * The stored certificate changed. Only records the request, like
 * ohez_mqtt_request_reconfigure(); the next ohez_mqtt_loop() reconnects with
 * it, if the client uses TLS.
 */
void ohez_mqtt_request_ca_reload(void);
#endif

/**
 * One fresh BME280 reading.
 *
 * Pushed rather than polled: a reading exists for as long as it takes to
 * publish it, and peripherals/sensor_main.cpp is the one place that knows a new
 * one was just taken. Silently does nothing when there is no connection.
 */
void ohez_mqtt_publish_bme280(float temperature_c, float humidity_pct, float pressure_hpa);

/**
 * One fresh reading of the DS18B20 with ROM code `id` (sixteen hex digits),
 * to `sensor/ds18b20/<id>`. Silently does nothing without a connection.
 */
void ohez_mqtt_publish_ds18b20(const char *id, float temperature_c);

/** Whether there is a broker connection right now.
 *
 * For a caller that keeps state about what it has already published and has to
 * throw that away when a new session begins: a reconnected broker holds none of
 * the last session's retained messages. ble/ble_scan.cpp watches the edge. */
bool ohez_mqtt_connected(void);

/**
 * Publish one value under this device's prefix, e.g. "ble/aabbccddeeff/rssi".
 *
 * The seam for a module that owns a subtree of the topic tree rather than a
 * fixed handful of topics -- the beacon scanner, whose topics are one per
 * advertiser in range and cannot be a list in this file. Retained according to
 * the setting, QoS 0, like everything else here.
 *
 * @return false when there is no connection, in which case nothing was sent.
 *   Callers that track what the broker holds need to know the difference.
 */
bool ohez_mqtt_publish_value(const char *suffix, const char *value);

/**
 * Remove a retained topic: a zero-length payload, published retained, which is
 * how MQTT deletes a broker's stored message.
 *
 * Retained whatever the setting says -- a clear that is not retained deletes
 * nothing -- and harmless on a topic that was never retained.
 */
bool ohez_mqtt_clear_value(const char *suffix);

/**
 * A command that arrived on a subscribed topic.
 *
 * @param topic the part after this device's prefix, e.g. "relay/2/set", so a
 *   handler that registered a wildcard can tell which topic it matched.
 * @param value the payload, NUL-terminated and truncated to fit.
 *
 * Called from ohez_mqtt_loop(), so on the task that owns Config, LVGL and the
 * display -- never on the client's own task. A handler may therefore do
 * whatever the main loop may do.
 */
typedef void (*ohez_mqtt_command_fn)(const char *topic, const char *value);

/**
 * Take ownership of a subtree of the command tree: the counterpart to
 * ohez_mqtt_publish_value() for the direction the broker talks in.
 *
 * @param filter relative to this device's prefix and in MQTT's own filter
 *   syntax, e.g. "relay/+/set". Not copied -- pass a literal or something
 *   that outlives the client.
 * @param handler called once per matching message, in registration order if
 *   two filters overlap.
 *
 * Register during setup, before the first ohez_mqtt_loop(): the client
 * subscribes on connect, and a subscription belongs to a session rather than
 * to the client, so registering late is legal but does not reach the broker
 * until the next reconnect. That case is handled anyway -- a registration
 * made while connected subscribes immediately -- because the alternative is a
 * silence with no cause to find.
 *
 * @return false when the table is full, in which case nothing was registered
 *   and that subtree will never be delivered.
 */
bool ohez_mqtt_subscribe(const char *filter, ohez_mqtt_command_fn handler);

/**
 * The same, for a subtree whose messages are events rather than states.
 *
 * Identical in every way but one: a message the broker delivers because it was
 * *retained* is not passed on. MQTT sets the retain flag on delivery only when
 * the message comes out of the broker's store in answer to a fresh
 * subscription -- a live publish to an established subscription arrives with it
 * clear -- so this is exactly "somebody asked for this just now" against
 * "somebody asked for this at some point in the past".
 *
 * That distinction is a feature for a relay, which wants its retained `set`
 * replayed after a reboot so the panel comes back in the state the installation
 * thinks it is in. It is a defect for anything that makes a noise or shows a
 * banner: a panel that chirps every time the broker restarts is a panel
 * somebody unplugs. ui/ui_beep.cpp is the caller, and the reasoning is written
 * out at greater length there.
 */
bool ohez_mqtt_subscribe_live(const char *filter, ohez_mqtt_command_fn handler);

/** What a filter given to ohez_mqtt_subscribe_at() is relative to. */
enum ohez_mqtt_root_e
{
    OHEZ_MQTT_ROOT_DEVICE = 0, /**< `<base topic>/<hostname>`, like everything above */
    OHEZ_MQTT_ROOT_BASE,       /**< `<base topic>`: what all panels share */
    OHEZ_MQTT_ROOT_DISCOVERY,  /**< the Home Assistant discovery prefix */
};

/** Skip the broker's retained replays -- see ohez_mqtt_subscribe_live(). */
#define OHEZ_MQTT_SUB_LIVE 0x01u

/** The payload may be up to OHEZ_MQTT_WIDE_MAX - 1 bytes instead of 79. Such
 * messages wait in a slot of their own, one per subscription and one message
 * at a time: a second one that arrives before the loop has taken the first
 * replaces it. For a document, not for a stream. Two subscriptions at most,
 * and in a Home Assistant build only. */
#define OHEZ_MQTT_SUB_WIDE 0x02u

/** Subscribe only while Home Assistant discovery is on. */
#define OHEZ_MQTT_SUB_DISCOVERY 0x04u

/** The payload limit of an OHEZ_MQTT_SUB_WIDE subscription, with the NUL. */
#define OHEZ_MQTT_WIDE_MAX 512

/**
 * ohez_mqtt_subscribe(), relative to another root and with OHEZ_MQTT_SUB_*
 * flags. The handler gets the topic relative to that root.
 */
bool ohez_mqtt_subscribe_at(enum ohez_mqtt_root_e root, const char *filter,
                            ohez_mqtt_command_fn handler, unsigned flags);

/**
 * Publish to a whole topic, not one under the device prefix.
 *
 * For the discovery configs, which live under the discovery prefix. Retained
 * when `retain` says so, whatever the setting says: a discovery config must
 * be retained, or Home Assistant forgets the panel when it restarts.
 * Also for the ESPresense output, whose topics are fixed by that project
 * (`espresense/...`).
 *
 * @return false when there is no connection.
 */
bool ohez_mqtt_publish_topic(const char *topic, const char *value, bool retain);

/** The device prefix of the running client, `<base topic>/<hostname>`. */
const char *ohez_mqtt_prefix(void);

/** The hostname the running client was started with. */
const char *ohez_mqtt_hostname(void);

#if OHEZ_MQTT_DISCOVERY
/** Whether Home Assistant discovery is on for the running client. */
bool ohez_mqtt_discovery_enabled(void);

/** The discovery prefix the running client was started with, sanitised. */
const char *ohez_mqtt_discovery_prefix(void);
#endif

/**
 * Say goodbye and disconnect, before a restart.
 *
 * Publishes `offline` on the status topic the way switching MQTT off does,
 * so the panel's entities go unavailable at once rather than when the broker
 * times the connection out. Call from the loop's task.
 */
void ohez_mqtt_stop(void);

#endif // OHEZ_MQTT_HPP
