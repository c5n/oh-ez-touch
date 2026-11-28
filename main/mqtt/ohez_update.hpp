/**
 * @file ohez_update.hpp
 *
 * The firmware `update` entity: a panel's firmware, installed from Home
 * Assistant.
 *
 *   <base>/release/<TARGET_NAME>/latest   in: a release step's announcement,
 *                                          retained JSON (tools/release_announce.py)
 *   <prefix>/update/state                  out: the entity's state, JSON
 *   <prefix>/update/install                in: Home Assistant's install command
 *
 * The panel listens to the announcement of its own TARGET_NAME only, and
 * installs only an image that carries its own target marker (ota/ota_check.h)
 * and the announced SHA-256. So an install never changes the board or the
 * connector. See doc/update.md.
 */
#ifndef OHEZ_UPDATE_HPP
#define OHEZ_UPDATE_HPP

#include "mqtt/ha_discovery.hpp"

/** Register the two subscriptions. Called from ohez_discovery_setup(). */
void ohez_update_setup(void);

/** The entity's config, for ohez_discovery_announce(). */
void ohez_update_entity(struct ha_entity_s *ent);

/** Publish the entity's state. */
void ohez_update_publish_state(void);

/** Follow an install in progress: publish its progress, and restart into
 * the new firmware when it is written. */
void ohez_update_loop(void);

#endif /* OHEZ_UPDATE_HPP */
