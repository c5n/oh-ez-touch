/**
 * @file ha_visibility.hpp
 *
 * The visibility conditions of Lovelace cards, with no socket in it: the host
 * tests cover all of this.
 *
 * Where conditions come from (ha_view_build() reads them):
 * - the `visibility` list of a card, of a stack (for all cards in it) and of
 *   a section;
 * - the `conditions` of a `conditional` card and of a `conditional` row of
 *   an `entities` card.
 *
 * How they are evaluated follows the Home Assistant frontend
 * (src/panels/lovelace/common/validate-condition.ts):
 *
 * | Condition       | Holds when                                              |
 * |-----------------|---------------------------------------------------------|
 * | `state`         | the state is one of `state` (a value that is an entity  |
 * |                 | id also matches that entity's state); with `state_not`, |
 * |                 | it is none of them. Neither given: never.               |
 * | `numeric_state` | the state is a number, above `above` and below `below`; |
 * |                 | a bound can name an entity; a bound that is no number   |
 * |                 | is left out                                             |
 * | `screen`        | the `media_query` matches the panel's screen            |
 * | `user`          | the access token's user is in `users`                   |
 * | `and`, `or`     | all, one of its `conditions` (`or` of none: never)      |
 * | `not`           | not all of its `conditions` hold                        |
 * | `time`, `location`, `view_columns` | always (not evaluated on the panel)  |
 * | any other type  | as `state`                                              |
 *
 * An entity Home Assistant does not have has the state "unknown".
 * Conditions without `condition` (the old format of a conditional card) are
 * `numeric_state` with `above` or `below`, else `state`.
 *
 * Memory is fixed: struct ha_vis_s, about 1.3 KB, which the connector
 * allocates when the first view with a condition loads. A condition that
 * does not fit (too many nodes, too much text, too many entities, nested
 * deeper than HA_VIS_DEPTH_MAX) holds, so that its card is shown; the
 * `overflow` counter says how often that happened.
 *
 * The evaluation is three-valued: an entity whose state the panel has not
 * seen yet makes a condition "unknown" (HA_VIS_UNKNOWN). A card whose
 * condition is unknown is built; the connector removes it when the states
 * arrive (ha_page_apply_visibility()).
 */
#ifndef HA_VISIBILITY_HPP
#define HA_VISIBILITY_HPP

#include <ArduinoJson.h>

#include "connector/connector_types.h"
#include "model/page_model.hpp"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Condition nodes of one page. */
#define HA_VIS_NODE_MAX 24
/* Child links of the and, or and not nodes of one page. */
#define HA_VIS_KID_MAX 32
/* Entity ids, values and bounds of one page's conditions, NUL-terminated. */
#define HA_VIS_TEXT_LEN 384
/* Tiles and left-out cards whose conditions are followed, per page. */
#define HA_VIS_CARD_MAX 16
/* Entities the conditions read. Kept across pages: their last state picks
 * the cards of the next load of the same view. */
#define HA_VIS_ENTITY_MAX 6
/* and, or, not nested deeper than this hold. */
#define HA_VIS_DEPTH_MAX 4
/* Kids of one and, or, not; the rest are left out. */
#define HA_VIS_LIST_MAX 8

/* No condition: the card is always shown. */
#define HA_VIS_NONE 0xFFu
/* A tracked card that has no tile. */
#define HA_VIS_NO_TILE 0xFFu

/* The result of an evaluation. */
#define HA_VIS_HIDDEN  0
#define HA_VIS_SHOWN   1
#define HA_VIS_UNKNOWN (-1)

enum ha_vis_kind_e
{
    HA_VIS_TRUE,
    HA_VIS_FALSE,
    HA_VIS_STATE,   /* `first`: `count` NUL-separated values in text */
    HA_VIS_NUMERIC, /* `first`, `second`: text of above, below; 0xFFFF none */
    HA_VIS_AND,     /* `first`: index of the first of `count` kids */
    HA_VIS_OR,
    HA_VIS_NOT,
};

struct ha_vis_node_s
{
    uint8_t  kind;    /* enum ha_vis_kind_e */
    uint8_t  negate;  /* HA_VIS_STATE from state_not */
    uint8_t  entity;  /* index into entities; HA_VIS_NONE for none */
    uint8_t  count;
    uint16_t first;
    uint16_t second;
};

/* An entity a condition reads, with its state. */
struct ha_vis_entity_s
{
    char    id[CONNECTOR_EVENT_NAME_LEN];
    char    state[STR_STATE_TEXT_LEN];
    uint8_t flags; /* HA_VIS_F_* */
};

#define HA_VIS_F_USED    0x01 /* read by a condition of the current page   */
#define HA_VIS_F_KNOWN   0x02 /* `state` is the entity's state             */
#define HA_VIS_F_MISSING 0x04 /* Home Assistant does not have the entity   */

/* A tile, or a card that was left out, under a condition. */
struct ha_vis_card_s
{
    uint8_t node; /* its condition */
    uint8_t tile; /* index in the page's tiles; HA_VIS_NO_TILE if left out */
};

struct ha_vis_s
{
    /* The panel's screen, for `screen` conditions, and the access token's
     * user, for `user` conditions ("" while unknown). */
    uint16_t screen_w;
    uint16_t screen_h;
    char     user_id[40];

    /* One page's conditions. */
    uint8_t  node_count;
    uint8_t  kid_count;
    uint8_t  card_count;
    uint16_t text_used;
    uint16_t overflow;
    struct ha_vis_node_s nodes[HA_VIS_NODE_MAX];
    uint8_t              kids[HA_VIS_KID_MAX];
    struct ha_vis_card_s cards[HA_VIS_CARD_MAX];
    char                 text[HA_VIS_TEXT_LEN];

    /* Kept across pages. */
    struct ha_vis_entity_s entities[HA_VIS_ENTITY_MAX];
};

/** Clear everything and set the screen size. */
void ha_vis_init(struct ha_vis_s *v, uint16_t screen_w, uint16_t screen_h);

/** Forget the conditions of the last page. The entity states stay, but no
 * entity is used any more. */
void ha_vis_page_begin(struct ha_vis_s *v);

/**
 * The condition of a list of conditions, all of which must hold, joined with
 * the condition `outer` of the container around it: the `visibility` of a
 * card or section, or the `conditions` of a conditional card or row.
 *
 * @return the node, or HA_VIS_NONE when it holds always
 */
uint8_t ha_vis_parse(struct ha_vis_s *v, JsonVariantConst list, uint8_t outer);

/** HA_VIS_SHOWN, HA_VIS_HIDDEN or HA_VIS_UNKNOWN for condition `node`. */
int ha_vis_eval(const struct ha_vis_s *v, uint8_t node);

/**
 * Follow a tile (`tile` its index) or a card left out (`tile`
 * HA_VIS_NO_TILE) under condition `node`.
 *
 * @return false when the table is full; the tile is then not followed
 */
bool ha_vis_track(struct ha_vis_s *v, uint8_t node, uint8_t tile);

/**
 * Record the state of entity `id`.
 *
 * @param state the state, or NULL: Home Assistant does not have the entity
 * @return true when `id` is used by the page's conditions and its state
 *         changed
 */
bool ha_vis_set_state(struct ha_vis_s *v, const char *id, const char *state);

/** Mark every used entity whose state did not come as missing: the first
 * message of the subscription had every state Home Assistant has. */
void ha_vis_states_complete(struct ha_vis_s *v);

/** Whether a followed card's condition now gives another result than what
 * the page shows: a card comes or goes, and the page has to be loaded
 * again. */
bool ha_vis_changed(const struct ha_vis_s *v);

/** Whether `id` is an entity id, as far as the conditions care: "domain.object",
 * lower case letters, digits and '_', the domain starting with a letter. */
bool ha_vis_is_entity_id(const char *id);

/** Whether `query` (a CSS media query list) matches a screen of w x h. */
bool ha_vis_media_matches(const char *query, uint16_t w, uint16_t h);

/** Whether a card (as ha_card_filter() keeps it) has any condition, also in
 * the cards inside it. */
bool ha_vis_card_has_conditions(JsonVariantConst card);

/** Whether a view (as ha_view_filter() keeps it) has any condition. */
bool ha_vis_view_has_conditions(JsonVariantConst view);

#endif /* HA_VISIBILITY_HPP */
