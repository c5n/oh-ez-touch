/**
 * @file ha_discovery.hpp
 *
 * The text of Home Assistant MQTT discovery: the config payloads, the topics
 * they go to, the release announcement a release step publishes, and the
 * state of the firmware `update` entity.
 *
 * Pure -- libc and ArduinoJson only -- so that test/host reaches all of it.
 * Which entities a panel has, and when they are published, is decided in
 * mqtt/ohez_discovery.cpp; the install itself is ota/ota_fetch.cpp.
 *
 * The payloads use Home Assistant's abbreviated keys ("stat_t" for
 * "state_topic", "~" for the topic prefix) to keep each one under
 * HA_CONFIG_MAX. Home Assistant expands them when it reads the config.
 */
#ifndef HA_DISCOVERY_HPP
#define HA_DISCOVERY_HPP

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** The largest config payload. The longest one, the update entity with a
 * 31 character hostname and base topic, needs about 560 bytes. */
#define HA_CONFIG_MAX 768

/** A node id: the hostname with every character Home Assistant does not
 * accept in a discovery topic replaced. The hostname is char[32]. */
#define HA_NODE_MAX 32

/** What the panel's device looks like in Home Assistant. Every string is
 * copied into the payload, none is kept. */
struct ha_device_s
{
    const char *node;   /**< ha_node_from_mac(): the device identifier */
    const char *prefix; /**< the device's topic prefix, `<base>/<hostname>` */
    const char *name;   /**< the hostname */
    const char *model;  /**< TARGET_NAME, e.g. "ArduiTouch-HA" */
    const char *sw;     /**< ha_version_label() of this firmware */
    const char *url;    /**< the web interface, "http://<ip>/"; NULL: none */
};

/** One entity. NULL leaves a key out. The topics are relative to the
 * device prefix: "sensor/temperature" becomes "~/sensor/temperature". */
struct ha_entity_s
{
    const char *component;    /**< "sensor", "switch", "light", ... */
    const char *object;       /**< unique within the node, [a-z0-9_] */
    const char *name;         /**< shown after the device's name */
    const char *state;        /**< state topic suffix */
    const char *command;      /**< command topic suffix */
    const char *device_class; /**< "temperature", "firmware", ... */
    const char *unit;         /**< unit of measurement */
    const char *state_class;  /**< "measurement", ... */
    const char *category;     /**< "diagnostic", "config" */
    const char *icon;         /**< "mdi:..." */
    const char *extra;        /**< further members as raw JSON, no leading
                               * comma, e.g. "\"pl_prs\":\"door_chime\"" */
};

/** The release a release step announced for this panel's target, parsed
 * from `<base>/release/<target>/latest`. */
struct ha_release_s
{
    unsigned major;
    unsigned minor;
    char     version[16];  /**< as announced, e.g. "0.97" */
    char     git[41];      /**< the commit, full or abbreviated; "" unknown */
    char     target[32];   /**< TARGET_NAME the image was built for */
    char     url[192];     /**< http:// only */
    uint8_t  sha256[32];
    uint32_t size;         /**< bytes; 0: unknown */
};

/** What ha_release_compare() found. */
enum ha_release_cmp_e
{
    HA_RELEASE_SAME,  /**< the panel runs this build */
    HA_RELEASE_NEWER, /**< a higher version, or the same one from another commit */
    HA_RELEASE_OLDER, /**< a lower version: never offered */
};

/**
 * The node id for a hostname: [A-Za-z0-9_-] kept, anything else becomes '_'.
 * An empty hostname gives "oheztouch".
 */
void ha_node_id(const char *hostname, char *out, size_t size);

/**
 * The node id of a panel: "oheztouch_" and the twelve hex digits of its MAC,
 * e.g. "oheztouch_246f28a1b2c3". It names the discovery topics and is the
 * device's identifier and the prefix of every unique_id, so a new hostname
 * keeps every entity. Without a usable MAC ("aa:bb:cc:dd:ee:ff"), the
 * hostname as ha_node_id() makes it.
 */
void ha_node_from_mac(const char *mac, const char *hostname, char *out, size_t size);

/**
 * `<disc_prefix>/<component>/<node>/<object>/config`.
 *
 * @return false when it does not fit, in which case out is unusable.
 */
bool ha_config_topic(char *out, size_t size, const char *disc_prefix,
                     const char *component, const char *node, const char *object);

/**
 * The config payload of one entity.
 *
 * Every entity names `~/status` as its availability topic, so it goes
 * unavailable with the panel's last will.
 *
 * @return false when it does not fit, in which case out is unusable.
 */
bool ha_config_payload(char *out, size_t size, const struct ha_device_s *dev,
                       const struct ha_entity_s *ent);

/**
 * The version as the update entity shows it: "0.96 (23e865d)", the release
 * number and the first seven characters of the commit. "0.96" alone when
 * the commit is empty or "unknown".
 *
 * The commit is part of it because a release number is not bumped for every
 * build: two images of 0.96 from different commits are different firmware.
 */
void ha_version_label(char *out, size_t size, unsigned major, unsigned minor,
                      const char *git);

/**
 * Parse "M.mm" (or "M.m"). Anything after the minor number is ignored.
 *
 * @return false when s does not start with two dot-separated numbers.
 */
bool ha_version_parse(const char *s, unsigned *major, unsigned *minor);

/**
 * Parse a release announcement.
 *
 * Expects a JSON object with "version", "target", "url" and "sha256" (64 hex
 * digits), and optionally "git" and "size". The url must be http://: the
 * client has no certificate store.
 *
 * @return false when a required member is missing or malformed.
 */
bool ha_release_parse(const char *json, size_t len, struct ha_release_s *out);

/**
 * Is the release newer than the running firmware?
 *
 * The version decides first. With equal versions a known, different commit
 * counts as newer: a release replaces a development build of the same number.
 * Commits are compared over the length of the shorter one, so an abbreviated
 * hash matches the full one.
 */
enum ha_release_cmp_e ha_release_compare(const struct ha_release_s *rel, unsigned major,
                                         unsigned minor, const char *git);

/** The state of the update entity, the JSON its state topic carries. */
struct ha_update_state_s
{
    const char *installed; /**< ha_version_label() of this firmware */
    const char *latest;    /**< of the offered release; = installed: none */
    const char *title;     /**< NULL: none */
    const char *summary;   /**< release_summary; NULL: none */
    const char *url;       /**< release_url, http(s) only; NULL: none */
    bool        in_progress;
    int         percent;   /**< 0..100; < 0 sends null */
};

/** @return false when it does not fit, in which case out is unusable. */
bool ha_update_state_json(char *out, size_t size, const struct ha_update_state_s *st);

/** 64 hex digits to 32 bytes. @return false on anything else. */
bool ha_sha256_from_hex(const char *hex, uint8_t out[32]);

#endif /* HA_DISCOVERY_HPP */
