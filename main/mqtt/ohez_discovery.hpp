/**
 * @file ohez_discovery.hpp
 *
 * Home Assistant MQTT discovery: one retained config per entity the panel
 * has, under `<discovery prefix>/<component>/<node>/<object>/config`.
 *
 * The configs name the topics ohez_mqtt.cpp, the peripherals and the beeper
 * already publish and subscribe to. Nothing here adds a state topic, with
 * one exception: the firmware update entity, which is mqtt/ohez_update.cpp.
 *
 * Off unless the setting "Publish discovery and updates" is on: on by
 * default in a Home Assistant build, off in an openHAB build.
 */
#ifndef OHEZ_DISCOVERY_HPP
#define OHEZ_DISCOVERY_HPP

#include "config/config.hpp"

/** Record the settings, and register the update entity's subscriptions.
 * Called from ohez_mqtt_setup(). */
void ohez_discovery_setup(Config *config);

/**
 * Publish every config, and the update entity's state.
 *
 * An entity the panel does not have now -- the BME280 or the beacon scanner
 * switched off -- gets an empty config, which is how Home Assistant is told
 * to remove it. Called from ohez_mqtt_loop() on every new session and on
 * Home Assistant's birth message with `force`, and after every save of the
 * settings without: then the configs go out only if something in them
 * changed, and a save on another tab costs no burst of ten retained
 * messages.
 */
void ohez_discovery_announce(bool force);

/** The node id for this panel: ha_node_from_mac() of its MAC, or of the
 * hostname without one. */
void ohez_discovery_node(const char *hostname, char *out, size_t size);

/**
 * Remove every config: discovery switched off, or the configs move to other
 * topics (another hostname or another discovery prefix). Called from
 * ohez_mqtt.cpp while the old connection is still up.
 */
void ohez_discovery_remove(void);

/** Publish what changed: the progress of an install. Called from
 * ohez_mqtt_loop() while connected. */
void ohez_discovery_loop(void);

#endif /* OHEZ_DISCOVERY_HPP */
