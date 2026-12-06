#include "config_fields.hpp"

#include "ui/ui_theme.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The target has to be an offset rather than a pointer or a lambda: a table of
 * pointers into a global would need dynamic initialisation and would land in
 * RAM, where this one stays in flash. Same reasoning as the uint32_t colours in
 * ui_style.hpp. */
#define OFF(path) ((uint16_t)offsetof(config_item_t, path))
#define SZ(path) ((uint16_t)sizeof(((config_item_t *)0)->path))

/* Shorthand, so that a row fits on one line and the table can be read against
 * the settings tables in README.md. Only SEC() names a tab; the rows under it
 * inherit it.
 *
 * Every value row now also carries where it lives in config.json (`jp`/`jk`)
 * and what it is worth when the file does not say (`dv`). Those two used to
 * be a second and third hand-written copy of this list, in Config::loadConfig()
 * and Config::saveConfig(); they are read straight off these rows instead, so
 * a setting added here is stored and restored without touching config.cpp.
 *
 *   nm   POST argument name        lbl  label shown in both front ends
 *   fld  the member of Config::item jp   containing JSON object, '/' nests
 *   jk   key inside that object     dv   the built-in default
 *   lo/hi  accepted range, clamped  fl   SETTINGS_F_* flags
 */
#define SEC(lbl, tb) \
    {NULL, (lbl), NULL, NULL, NULL, NULL, NULL, 0, 0, 0, 0, SETTINGS_SECTION, 0, 0, 0, (tb)}
#define TXT(nm, lbl, fld, jp, jk, dv, fl) \
    {(nm), (lbl), NULL, NULL, (jp), (jk), (dv), 0, OFF(fld), 0, 0, SETTINGS_TEXT, SZ(fld), 0, (fl), 0}
#define SINT(nm, lbl, un, fld, jp, jk, dv, lo, hi) \
    {(nm), (lbl), (un), NULL, (jp), (jk), NULL, (dv), OFF(fld), (lo), (hi), SETTINGS_INT, 0, 0, 0, 0}
/* SINT with flags, for the one number that is read at boot. */
#define SINTF(nm, lbl, un, fld, jp, jk, dv, lo, hi, fl) \
    {(nm), (lbl), (un), NULL, (jp), (jk), NULL, (dv), OFF(fld), (lo), (hi), SETTINGS_INT, 0, 0, (fl), 0}
#define UINT(nm, lbl, un, fld, jp, jk, dv, lo, hi) \
    {(nm), (lbl), (un), NULL, (jp), (jk), NULL, (dv), OFF(fld), (lo), (hi), SETTINGS_UINT, 0, 0, 0, 0}
#define ULNG(nm, lbl, un, fld, jp, jk, dv, lo, hi) \
    {(nm), (lbl), (un), NULL, (jp), (jk), NULL, (dv), OFF(fld), (lo), (hi), SETTINGS_ULONG, 0, 0, 0, 0}
#define CHK(nm, lbl, fld, jp, jk, dv, fl) \
    {(nm), (lbl), NULL, NULL, (jp), (jk), NULL, (dv), OFF(fld), 0, 1, SETTINGS_BOOL, 0, 0, (fl), 0}
#define SEL(nm, lbl, fld, jp, jk, dv, tbl, n, fl) \
    {(nm), (lbl), NULL, (tbl), (jp), (jk), (dv), 0, OFF(fld), 0, (n) - 1, SETTINGS_ENUM, 0, (n), (fl), 0}
/* The default is a number, 0xRRGGBB, like the theme table's colours. */
#define COLOR(nm, lbl, fld, jp, jk, dv) \
    {(nm), (lbl), NULL, NULL, (jp), (jk), NULL, (dv), OFF(fld), 0, 0xFFFFFF, SETTINGS_COLOR, 0, 0, 0, 0}

/* The SETTINGS_F_RESTART flags say what the code actually does, which is not
 * what they used to say. settings_apply_live() re-applies the openHAB endpoint,
 * the backlight timings, the beeper, the theme and the MQTT client; the NTP
 * host, offset and DST are live already, because openhab_ui_loop() re-issues
 * configTime() off the live Config every NTP_TIME_UPDATE_INTERVAL. That leaves
 * two:
 *
 *   hostname -- WiFi.setHostname() runs before WiFi.mode() in wlan_setup(),
 *               and the name doubles as the setup access point's SSID.
 *   bme_use  -- honoured only in sensor_main_setup().
 *   ble_use  -- honoured only in ble_scan_setup(), and for a harder reason
 *               than the other two: bringing the Bluetooth controller up
 *               claims tens of kilobytes of RAM that stopping it does not
 *               give back, so a panel that is not scanning must never have
 *               started it.
 *
 * Getting this right matters more than it used to: the touch screen offers a
 * restart when a flagged field changes, and a flag on a field that is in fact
 * live would ask for a reboot on nearly every save. */
const struct config_field_s config_fields[] = {

    SEC("Device", SETTINGS_TAB_DEVICE),
    TXT("hostname", "Hostname", general.hostname, "general", "hostname", "oheztouch-new",
        SETTINGS_F_HOSTCHARS | SETTINGS_F_RESTART),

    /* Raw ADC counts, and editable by hand on purpose. The procedure on the
     * panel is the way to set these, but it needs a pointer that lands close
     * enough to start it -- and the state these numbers can get into is exactly
     * the one where it does not. Being ordinary rows puts them in the web form,
     * /api/config and the MQTT config topic as well, so a panel that cannot be
     * tapped is still a panel that can be fixed.
     *
     * 0 is the default and means "the constants this board was built with", so
     * clearing all four is how a bad calibration is undone. See config.hpp. */
    SEC("Touch panel", SETTINGS_TAB_TOUCH),
    UINT("touch_x_org", "X origin (raw)", NULL, touch.x_origin, "touch", "x_origin", 0, 0, 4095),
    UINT("touch_x_span", "X span (raw)", NULL, touch.x_span, "touch", "x_span", 0, 0, 4095),
    UINT("touch_y_org", "Y origin (raw)", NULL, touch.y_origin, "touch", "y_origin", 0, 0, 4095),
    UINT("touch_y_span", "Y span (raw)", NULL, touch.y_span, "touch", "y_span", 0, 0, 4095),

    SEC("NTP Time", SETTINGS_TAB_TIME),
    TXT("ntp_host", "Host", ntp.hostname, "ntp", "hostname", "pool.ntp.org",
        SETTINGS_F_HOSTCHARS),
    SINT("ntp_gmt", "GMT offset", "h", ntp.gmt_offset, "ntp", "gmt_offset", 1, -12, 14),
    /* Not the "+1h" it used to be: the flag now asks for the EU rule, which
     * switches by itself and is the correct clock for the default CET offset
     * -- a panel that boots on the defaults lands on the right time all year
     * rather than one hour ahead from October to March. Zones without a
     * saving of their own leave it off, as before. */
    CHK("ntp_dst", "Daylight saving (EU rule)", ntp.daylightsaving, "ntp", "daylightsaving", 1, 0),

    SEC("Appearance", SETTINGS_TAB_THEME),
    /* The option names come straight from ui_theme.hpp, so the dropdown, the
     * config file and the simulator's environment variables cannot drift
     * apart. Unlike the AutoConnect version this needs no 1-based index
     * arithmetic: the POST carries the name, and the lookup owns the
     * fallback.
     *
     * Stored by name for the same reason: a file written by one firmware and
     * read by another that has since gained a theme must not silently select
     * a different one because the numbering moved. */
    SEL("theme", "Theme", ui.theme, "ui", "theme", UI_THEME_NAME_MATERIAL,
        ui_theme_names, UI_THEME_FAMILY_COUNT, 0),
    SEL("night_mode", "Night mode", ui.night_mode, "ui", "night_mode", UI_NIGHT_NAME_OFF,
        ui_night_mode_names, UI_NIGHT_MODE_COUNT, 0),
    /* Boot-only: the panel's MADCTL is set while the display is initialised,
     * so a change takes effect after a restart. The touch calibration used to
     * be named here too and is not any more -- see the Touch panel rows below,
     * which the pointer picks up without one. Stored by name, like the theme,
     * for the same reason. */
    SEL("orientation", "Orientation", ui.orientation, "ui", "orientation",
        UI_ORIENTATION_NAME_LANDSCAPE, ui_orientation_names, UI_ORIENTATION_COUNT,
        SETTINGS_F_RESTART),
    UINT("night_from", "Night from", "h", ui.night_from, "ui", "night_from", 22, 0, 23),
    UINT("night_to", "Night to", "h", ui.night_to, "ui", "night_to", 6, 0, 23),

    SEC("LCD Backlight Dimming", SETTINGS_TAB_THEME),
    ULNG("bl_timeout", "Activity timeout (0=off)", "s", backlight.activity_timeout,
         "backlight", "activity_timeout", 60, 0, 86400),
    UINT("bl_normal", "Normal brightness", "%", backlight.normal_brightness,
         "backlight", "normal_brightness", 100, 0, 100),
    UINT("bl_dim", "Dim brightness", "%", backlight.dim_brightness,
         "backlight", "dim_brightness", 40, 0, 100),
    /* No SETTINGS_F_RESTART: the dim state is a runtime question, and the
     * screen this asks for appears (or disappears) at the next dim or wake.
     * Off by default, because a panel that dims to 40 % has always shown its
     * page underneath and that is what an upgrading user expects to see. */
    CHK("bl_clock", "Show time and date when dimmed", backlight.clock_dimmed,
        "backlight", "clock_dimmed", 0, 0),
    /* The defaults are the white on black this screen has always had, for
     * both variants: a day/night difference is something to choose, not
     * something an upgrade should spring on anybody. */
    COLOR("clock_day_fg", "Clock text (day)", backlight.clock_day_fg,
          "backlight", "clock_day_fg", 0xFFFFFF),
    COLOR("clock_day_bg", "Clock background (day)", backlight.clock_day_bg,
          "backlight", "clock_day_bg", 0x000000),
    COLOR("clock_night_fg", "Clock text (night)", backlight.clock_night_fg,
          "backlight", "clock_night_fg", 0xFFFFFF),
    COLOR("clock_night_bg", "Clock background (night)", backlight.clock_night_bg,
          "backlight", "clock_night_bg", 0x000000),
    /* Live: openhab_ui re-reads it at every page parse, and a save
     * reconnects, which reloads the root page. */
    TXT("clock_frame", "Clock items frame", backlight.clock_frame, "backlight",
        "clock_frame", "Clock", 0),
    /* Live: the clock screen rebuilds its row when this changes. Off by
     * default: at 32 px on the clock's background an icon is hard to
     * recognize from across the room, and the item's name is not. */
    CHK("clock_icons", "Show icons of clock items", backlight.clock_icons,
        "backlight", "clock_icons", 0, 0),

    SEC("Beeper", SETTINGS_TAB_AUDIO),
    CHK("beeper", "Enable beeper", beeper.enabled, "beeper", "enabled", 1, 0),
    /* Duty cycle, not decibels: a piezo's loudness goes as sin(pi*duty)
     * and peaks at 50 %, which is what 100 here means. No
     * SETTINGS_F_RESTART -- the task reads it per note. */
    UINT("beeper_vol", "Volume", "%", beeper.volume, "beeper", "volume", 25, 0, 100),

#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
    SEC("Home Assistant", SETTINGS_TAB_OPENHAB),
    /* The settings tab keeps its enum name: it is the server's tab, and in a
     * Home Assistant build that server is Home Assistant. SETTINGS_FIELD_HOST
     * and _PORT name the same two rows in both builds. */
    TXT(SETTINGS_FIELD_HOST, "Host", homeassistant.hostname, "homeassistant", "hostname",
        "homeassistant", SETTINGS_F_HOSTCHARS),
    SINT(SETTINGS_FIELD_PORT, "Port", NULL, homeassistant.port, "homeassistant", "port", 8123,
         1, 65535),
    /* Secret: the web form shows it as a password field and the REST API does
     * not echo it, the same as the MQTT password. */
    TXT("ha_token", "Access token", homeassistant.token, "homeassistant", "token", "",
        SETTINGS_F_SECRET),
    TXT("ha_dashboard", "Dashboard (empty: default)", homeassistant.dashboard,
        "homeassistant", "dashboard", "", SETTINGS_F_HOSTCHARS),

    SEC("Doorbell", SETTINGS_TAB_OPENHAB),
    /* The same three rows and field ids as the openHAB build's, with entity
     * ids for item names. Live: the connector follows a changed ring entity
     * on its next turn, and the ids are read again on every ring. */
    TXT("bell_ring", "Ring entity (empty: off)", homeassistant.doorbell_ring,
        "homeassistant", "doorbell_ring", "", SETTINGS_F_HOSTCHARS),
    TXT("bell_image", "Camera entity", homeassistant.doorbell_image, "homeassistant",
        "doorbell_image", "", SETTINGS_F_HOSTCHARS),
    UINT("bell_show", "Show picture for", "s", homeassistant.doorbell_show, "homeassistant",
         "doorbell_show", 30, 0, 600),

#else
    SEC("OpenHAB Server", SETTINGS_TAB_OPENHAB),
    /* The two an mDNS scan fills in. SETTINGS_FIELD_HOST and _PORT are how
     * both front ends find these rows to hang that list off. */
    TXT(SETTINGS_FIELD_HOST, "Host", openhab.hostname, "openhab", "hostname", "openhabian",
        SETTINGS_F_HOSTCHARS),
    SINT(SETTINGS_FIELD_PORT, "Port", NULL, openhab.port, "openhab", "port", 8080, 1, 65535),
    /* Still a text field, and deliberately: the panel offers what
     * /rest/sitemaps says the server has, and a server that cannot be reached
     * at the moment the settings are opened must not stop anyone naming a
     * sitemap they know is there. SETTINGS_FIELD_SITEMAP is how both front ends
     * find this row to hang that list off. */
    TXT(SETTINGS_FIELD_SITEMAP, "Sitemap", openhab.sitemap, "openhab", "sitemap",
        "setme_sitemap", SETTINGS_F_HOSTCHARS),

    SEC("Doorbell", SETTINGS_TAB_OPENHAB),
    /* Live: the event stream is told about the ring item on its next
     * subscription, and the names are read again on every ring. Empty by
     * default, which is off. */
    TXT("bell_ring", "Ring item (empty: off)", openhab.doorbell_ring, "openhab",
        "doorbell_ring", "", SETTINGS_F_HOSTCHARS),
    TXT("bell_image", "Picture item", openhab.doorbell_image, "openhab",
        "doorbell_image", "", SETTINGS_F_HOSTCHARS),
    UINT("bell_show", "Show picture for", "s", openhab.doorbell_show, "openhab",
         "doorbell_show", 30, 0, 600),
#endif

    SEC("MQTT Broker", SETTINGS_TAB_MQTT),
    /* Off by default: a device that has never been told about a broker must
     * not spend every boot resolving "mosquitto" and logging the failure. */
    CHK("mqtt_use", "Enable MQTT", mqtt.enabled, "mqtt", "enabled", 0, 0),
    TXT("mqtt_host", "Host", mqtt.hostname, "mqtt", "hostname", "mosquitto",
        SETTINGS_F_HOSTCHARS),
    SINT("mqtt_port", "Port", NULL, mqtt.port, "mqtt", "port", 1883, 1, 65535),
    TXT("mqtt_user", "User (empty: none)", mqtt.user, "mqtt", "user", "", 0),
    TXT("mqtt_pass", "Password", mqtt.password, "mqtt", "password", "", SETTINGS_F_SECRET),
#if CONFIG_MQTT_TRANSPORT_SSL
    /* Only in a build with esp-mqtt's SSL transport (sdkconfig.defaults.mqtt_tls).
     * Off by default, so such a build behaves like any other until somebody
     * asks; the port stays what it is set to, 8883 is not implied. Verifying
     * is on by default: switching TLS on without a certificate stored must
     * fail rather than connect to whoever answers. */
    CHK("mqtt_tls", "Use TLS", mqtt.tls, "mqtt", "tls", 0, 0),
    CHK("mqtt_tls_verify", "Verify the broker's certificate", mqtt.tls_verify, "mqtt",
        "tls_verify", 1, 0),
#endif

    SEC("MQTT Publishing", SETTINGS_TAB_MQTT),
    /* No SETTINGS_F_HOSTCHARS: a base topic of "home/panels" is a reasonable
     * thing to want, and '/' is what makes it one. The client rejects the two
     * characters that would actually break a topic -- '+' and '#', the
     * subscription wildcards -- when it assembles the prefix. */
    TXT("mqtt_topic", "Base topic", mqtt.topic, "mqtt", "topic", "oheztouch", 0),
    SINT("mqtt_interval", "Publish interval", "s", mqtt.interval, "mqtt", "interval",
         60, 5, 86400),
    CHK("mqtt_retain", "Retain published values", mqtt.retain, "mqtt", "retain", 1, 0),

#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
    /* A Home Assistant build only, and on by default there: it is what puts
     * the panel's sensors and its firmware update into Home Assistant without
     * any YAML. An openHAB build has neither the rows nor the code, so
     * nothing -- not the web form, not config/mqtt_ha/set -- can switch it
     * on there. MQTT itself is off until somebody turns it on. */
    SEC("Home Assistant Discovery", SETTINGS_TAB_MQTT),
    CHK("mqtt_ha", "Publish discovery and updates", mqtt.ha_discovery, "mqtt", "ha_discovery",
        1, 0),
    TXT("mqtt_ha_prefix", "Discovery prefix", mqtt.ha_prefix, "mqtt", "ha_prefix",
        "homeassistant", 0),
#endif

    SEC("Sensors", SETTINGS_TAB_SENSORS),
    /* The one two-level path in the table: the file has always nested the
     * BME280 under "sensors", against the day a second chip joins it. */
    CHK("bme_use", "Use BME280 sensor", sensors.bme280.use, "sensors/bme280", "use", 0,
        SETTINGS_F_RESTART),
    SINT("bme_interval", "Update interval", "s", sensors.bme280.interval,
         "sensors/bme280", "interval", 180, 1, 86400),
    /* The pin has no default worth the name: which GPIO is free depends on
     * the board and on what else is wired to it, so it starts at 0, which
     * the port refuses, and the sensor stays off until somebody names one.
     * Both read at boot, when the bus is searched. */
    CHK("ds_use", "Use DS18B20 sensors", sensors.ds18b20.use, "sensors/ds18b20", "use", 0,
        SETTINGS_F_RESTART),
    SINTF("ds_pin", "Data pin (GPIO)", NULL, sensors.ds18b20.pin, "sensors/ds18b20", "pin", 0,
          0, 33, SETTINGS_F_RESTART),
    SINT("ds_interval", "Update interval", "s", sensors.ds18b20.interval,
         "sensors/ds18b20", "interval", 60, 5, 86400),

    /* On the Sensors page rather than one of its own: a beacon scanner is a
     * presence sensor, which is what that page is for. */
    SEC("Bluetooth LE Beacons", SETTINGS_TAB_SENSORS),
    CHK("ble_use", "Scan for BLE beacons", ble.enabled, "ble", "enabled", 0,
        SETTINGS_F_RESTART),
    SINT("ble_interval", "Scan every", "s", ble.interval, "ble", "interval", 30, 5, 3600),
    SINT("ble_window", "Scan for", "s", ble.window, "ble", "window", 5, 1, 60),
    /* A passive scan hears only the advertise packet, which for most devices
     * is flags and little else: their name is in the scan response, and so is
     * whatever else they have to say. Asking for it is one extra transmit per
     * scannable advertiser per window. No SETTINGS_F_RESTART: ble_scan.cpp
     * reads this at the start of each window. */
    CHK("ble_active", "Active scan (request scan responses)", ble.active, "ble", "active", 0, 0),
    SINT("ble_rssi", "Ignore weaker than", "dBm", ble.rssi_min, "ble", "rssi_min",
         -90, -100, 0),
    SINT("ble_expire", "Forget after", "s", ble.expire, "ble", "expire", 120, 10, 86400),
    CHK("ble_all", "Publish non-beacon devices", ble.publish_all, "ble", "publish_all", 0, 0),
    /* Beacons only: a plain device has no identity a solver could key it by.
     * No SETTINGS_F_RESTART: ble_scan.cpp reads it at the end of each window. */
    CHK("ble_espresense", "Publish ESPresense topics", ble.espresense, "ble", "espresense", 0, 0),
#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
    /* The presence sensor: `ble/near` and its binary_sensor in Home
     * Assistant. All three live: ble_scan.cpp reads them at the end of each
     * window. No SETTINGS_F_HOSTCHARS on the list -- an address has colons. */
    TXT("ble_near", "Presence beacons (address or id)", ble.near_list, "ble", "near_list", "", 0),
    SINT("ble_near_rssi", "Near at or above", "dBm", ble.near_rssi, "ble", "near_rssi", -70,
         -100, 0),
    CHK("ble_near_wake", "Wake display when one comes near", ble.near_wake, "ble", "near_wake",
        0, 0),
#endif
};

const size_t config_field_count = sizeof(config_fields) / sizeof(config_fields[0]);

/* The generic accessors below reach into Config by offset, so a field whose C
 * type stops matching its kind would corrupt its neighbours rather than fail
 * to compile. These are the checks that keep the table honest. */
static_assert(sizeof(int) == sizeof(int32_t), "SETTINGS_INT width");
static_assert(sizeof(enum ui_theme_family_e) == sizeof(unsigned int), "SETTINGS_ENUM width");
static_assert(sizeof(enum ui_night_mode_e) == sizeof(unsigned int), "SETTINGS_ENUM width");
static_assert(sizeof(enum ui_orientation_e) == sizeof(unsigned int), "SETTINGS_ENUM width");

static_assert(sizeof(config_fields) / sizeof(config_fields[0]) <= SETTINGS_MAX_FIELDS,
              "more settings rows than the settings screen and the web form are sized for");

uint8_t config_field_tab(size_t index)
{
    /* Walk back to the nearest section rather than storing the tab on every
     * row: a section and its fields cannot then disagree. */
    for (size_t i = index + 1; i > 0; i--)
        if (config_fields[i - 1].kind == SETTINGS_SECTION)
            return config_fields[i - 1].tab;

    return SETTINGS_TAB_COUNT;
}

int32_t config_field_read(const struct config_field_s *f, const config_item_t *item)
{
    const void *p = (const uint8_t *)item + f->offset;

    switch (f->kind)
    {
    case SETTINGS_INT:
        return (int32_t) * (const int *)p;
    case SETTINGS_UINT:
    case SETTINGS_ENUM:
    case SETTINGS_COLOR:
        return (int32_t) * (const unsigned int *)p;
    case SETTINGS_ULONG:
        return (int32_t) * (const unsigned long *)p;
    case SETTINGS_BOOL:
        return *(const bool *)p ? 1 : 0;
    default:
        return 0;
    }
}

void config_field_write(const struct config_field_s *f, config_item_t *item, int32_t value)
{
    void *p = (uint8_t *)item + f->offset;

    switch (f->kind)
    {
    case SETTINGS_INT:
        *(int *)p = (int)value;
        break;
    case SETTINGS_UINT:
    case SETTINGS_ENUM:
    case SETTINGS_COLOR:
        *(unsigned int *)p = (unsigned int)value;
        break;
    case SETTINGS_ULONG:
        *(unsigned long *)p = (unsigned long)value;
        break;
    case SETTINGS_BOOL:
        *(bool *)p = (value != 0);
        break;
    default:
        break;
    }
}

const char *config_field_text(const struct config_field_s *f, const config_item_t *item)
{
    if (f->kind != SETTINGS_TEXT)
        return "";

    return (const char *)((const uint8_t *)item + f->offset);
}

void config_field_value_text(const struct config_field_s *f, const config_item_t *item,
                             char *buffer, size_t size)
{
    switch (f->kind)
    {
    case SETTINGS_TEXT:
        snprintf(buffer, size, "%s", config_field_text(f, item));
        break;

    /* ON and OFF rather than 1 and 0: they are what the panel's rows have
     * always shown, and what an openHAB Switch item takes. */
    case SETTINGS_BOOL:
        snprintf(buffer, size, "%s", config_field_read(f, item) ? "ON" : "OFF");
        break;

    case SETTINGS_ENUM:
    {
        int32_t index = config_field_read(f, item);

        if (index < 0 || index >= (int32_t)f->count)
            index = 0;

        snprintf(buffer, size, "%s", f->names[index]);
        break;
    }

    case SETTINGS_COLOR:
        config_color_format((uint32_t)config_field_read(f, item), buffer, size);
        break;

    case SETTINGS_SECTION:
        snprintf(buffer, size, "%s", "");
        break;

    default:
        snprintf(buffer, size, "%ld", (long)config_field_read(f, item));
        break;
    }
}

bool config_color_parse(const char *text, uint32_t *out)
{
    if (text == NULL)
        return false;

    if (text[0] == '#')
        text += 1;
    else if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
        text += 2;

    /* Exactly six digits, checked by hand: strtoul() would take a sign, white
     * space and a short "#FFF" -- which in CSS means white and here would
     * read as a dark blue. */
    uint32_t rgb = 0;

    for (int i = 0; i < 6; i++)
    {
        char c = text[i];
        uint32_t digit;

        if (c >= '0' && c <= '9')
            digit = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            digit = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            digit = (uint32_t)(c - 'A' + 10);
        else
            return false;

        rgb = (rgb << 4) | digit;
    }

    if (text[6] != '\0')
        return false;

    *out = rgb;
    return true;
}

void config_color_format(uint32_t rgb, char *buffer, size_t size)
{
    /* Lower case, because that is what <input type=color> reports and the
     * form is the place a value is most often seen next to its own echo. */
    snprintf(buffer, size, "#%06lx", (unsigned long)(rgb & 0xFFFFFFu));
}

bool config_field_set_text(const struct config_field_s *f, config_item_t *item, const char *value)
{
    if (f->kind == SETTINGS_COLOR)
    {
        uint32_t rgb;

        if (config_color_parse(value, &rgb) == false)
            return false;

        config_field_write(f, item, (int32_t)rgb);
        return true;
    }

    if (f->kind != SETTINGS_TEXT)
        return false;

    if ((f->flags & SETTINGS_F_HOSTCHARS) && strpbrk(value, "/:") != NULL)
        return false;

    strlcpy((char *)((uint8_t *)item + f->offset), value, f->size);
    return true;
}

void config_field_set_number(const struct config_field_s *f, config_item_t *item, long value)
{
    if (value < f->min)
        value = f->min;
    if (value > f->max)
        value = f->max;

    config_field_write(f, item, (int32_t)value);
}

const struct config_field_s *config_field_by_name(const char *name)
{
    if (name == NULL)
        return NULL;

    for (size_t i = 0; i < config_field_count; i++)
    {
        /* A section row has no name at all, so the comparison has to be
         * skipped and not merely fail. */
        if (config_fields[i].kind == SETTINGS_SECTION)
            continue;

        if (strcmp(config_fields[i].name, name) == 0)
            return &config_fields[i];
    }

    return NULL;
}

void config_fields_set_defaults(config_item_t *item)
{
    for (size_t i = 0; i < config_field_count; i++)
    {
        const struct config_field_s *f = &config_fields[i];

        switch (f->kind)
        {
        case SETTINGS_SECTION:
            break;

        case SETTINGS_TEXT:
            /* Straight in, not through config_field_set_text(): a default is
             * ours and does not need the character check a submitted value
             * gets. */
            strlcpy((char *)((uint8_t *)item + f->offset), f->def_text, f->size);
            break;

        case SETTINGS_ENUM:
            /* By name, like everything else that names a theme. An unknown
             * one resolves to the first option. */
            config_field_write(f, item, config_field_enum_from_name(f, f->def_text));
            break;

        default:
            config_field_write(f, item, f->def_num);
            break;
        }
    }
}

int32_t config_field_enum_from_name(const struct config_field_s *f, const char *name)
{
    if (f->kind != SETTINGS_ENUM || name == NULL)
        return 0;

    for (uint8_t n = 0; n < f->count; n++)
        if (strcasecmp(name, f->names[n]) == 0)
            return (int32_t)n;

    return 0;
}

bool settings_restart_needed(const config_item_t *before, const config_item_t *after,
                             const char **label_out)
{
    for (size_t i = 0; i < config_field_count; i++)
    {
        const struct config_field_s *f = &config_fields[i];

        if (f->kind == SETTINGS_SECTION || (f->flags & SETTINGS_F_RESTART) == 0)
            continue;

        bool changed;

        if (f->kind == SETTINGS_TEXT)
            changed = strcmp(config_field_text(f, before), config_field_text(f, after)) != 0;
        else
            changed = config_field_read(f, before) != config_field_read(f, after);

        if (changed == true)
        {
            if (label_out != NULL)
                *label_out = f->label;

            return true;
        }
    }

    return false;
}
