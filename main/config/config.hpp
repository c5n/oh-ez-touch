#ifndef CONFIG_HPP
#define CONFIG_HPP

#include "sdkconfig.h"

#include "ui/ui_orientation.hpp"
#include "ui/ui_theme.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* The largest config file that will be read. Sized well above what the file
 * actually needs -- the shipped data/config.json is around 1200 bytes of
 * pretty-printed JSON, and saveConfig() writes it back compacted to about half
 * that -- so that adding a setting does not silently push the file over the
 * limit and fall back to every default. It is still bounded, because the size
 * comes from the store and a corrupt SPIFFS can report anything; the buffer is
 * allocated from the real file size, not from this.
 *
 * The MQTT settings added about 130 compacted bytes, which is the scale this
 * headroom is for. The Home Assistant discovery settings took the compacted
 * file past 1 KB, half of the old 2048, and a Home Assistant build stores a
 * 183 character access token besides; hence 4096. The bound costs no memory:
 * nothing is allocated at this size. */
#ifndef CONFIG_FILE_MAX_SIZE
#define CONFIG_FILE_MAX_SIZE 4096
#endif

/* The settings, and the file they live in.
 *
 * Both targets run the same code here: the file is reached through
 * port_storage, which is SPIFFS on the device and the host's config directory
 * in the simulator. The simulator used to have a second copy of loadConfig()
 * that assigned literals instead, which duplicated the defaults from
 * data/config.json and had already drifted from them.
 *
 * The struct below is the only hand-written list of settings left. Where each
 * field lives in the file, what it defaults to, what range it accepts and what
 * the two front ends call it are all one row of config_fields[], and
 * loadConfig() and saveConfig() walk that table -- so adding a setting means
 * adding the member here and the row there, and nothing else.
 */
class Config
{
public:
    struct
    {
        struct
        {
            char hostname[32];
        } general;
        struct
        {
            char hostname[32];
            int gmt_offset;
            /* Not a fixed +1h but the EU rule -- last Sunday of March to
             * last Sunday of October -- applied by port_ntp_setup(), which
             * encodes it as the rule part of the TZ string and lets the C
             * library switch it. See port/esp32/port_ntp.c. */
            bool daylightsaving;
        } ntp;
        struct
        {
            /* Stored by name in the file, as an enum here: an unknown name
             * cannot survive loadConfig(), so every consumer -- the styles, the
             * web form's dropdown -- gets a value that is valid by
             * construction. See ui_theme.hpp. */
            enum ui_theme_family_e theme;
            enum ui_night_mode_e night_mode;
            unsigned int night_from;
            unsigned int night_to;
            /* Read once, while the display is brought up: the panel's MADCTL
             * is an init-time decision, so this carries SETTINGS_F_RESTART.
             * The touch calibration below used to be one too and is not any
             * more -- it is arithmetic in the pointer read, and the panel
             * adopts a new one without a restart. */
            enum ui_orientation_e orientation;
        } ui;
        /* The resistive panel's origin and span per axis, in raw ADC counts.
         *
         * Zero means "use the constants this board was built with". The
         * defaults differ per board -- board_pins.h has a set for the
         * ArduiTouch panels and another for the CYD -- and a config.json is
         * board-agnostic, carried across an OTA and quoted in the
         * documentation, so it cannot name either of them. A zero span is a
         * division by zero and can therefore never be a real value, which is
         * what makes it usable as the sentinel.
         *
         * Meaningless on the capacitive Lanbon, which reports the panel's own
         * pixel grid; the settings screen says so rather than hiding the rows,
         * because a config.json is read by whichever board it lands on. */
        struct
        {
            unsigned int x_origin;
            unsigned int x_span;
            unsigned int y_origin;
            unsigned int y_span;
        } touch;
        struct
        {
            unsigned long activity_timeout;
            unsigned int normal_brightness;
            unsigned int dim_brightness;
            /* The dim state is the panel's screensaver slot: when this is on,
             * a screen with nothing but the time and the date covers whatever
             * was up the moment the backlight dims, and the waking tap returns
             * to the page. See ui/ui_clock.cpp. */
            bool clock_dimmed;
            /* The clock screen's own colours, 0xRRGGBB, one pair for each of
             * the theme's two variants: whichever is in effect picks the pair,
             * so the night schedule that darkens the pages darkens this too. */
            unsigned int clock_day_fg;
            unsigned int clock_day_bg;
            unsigned int clock_night_fg;
            unsigned int clock_night_bg;
            /* The label of the Frame on the sitemap's root page whose first
             * three items the clock screen shows under the time, in place of
             * the weekday and the date. See Sitemap::parse(). */
            char clock_frame[32];
            /* Whether the clock screen shows each clock item's icon over its
             * reading. Off: the item's name stands over the reading instead,
             * and the clock items' icons are not fetched. */
            bool clock_icons;
        } backlight;
        struct
        {
            bool enabled;
            /* 0..100, the master every chime is scaled by. 25 is not an
             * arbitrary default: it reproduces the duty this panel has always
             * beeped at, to the count. See port/esp32/port_beeper.c. */
            unsigned int volume;
        } beeper;
        struct
        {
            bool enabled;
            char hostname[32];
            int  port;
            char user[32];
            /* 64 rather than 32, unlike every other string here: this one is
             * only ever compared by a broker, so there is no reason to make it
             * the shortest secret in the installation. */
            char password[64];
            /* The first segment of every topic. What follows it is
             * general.hostname, so two panels with the defaults do not publish
             * over each other -- see mqtt/ohez_mqtt.cpp. */
            char topic[32];
            /* Seconds between two rounds of system information. Slow
             * enough that the handful of retained topics it republishes cost
             * nothing; see config_fields.cpp for the value. */
            int  interval;
            bool retain;
#if CONFIG_MQTT_TRANSPORT_SSL
            /* Connect over TLS. Only in a build with the SSL transport, see
             * sdkconfig.defaults.mqtt_tls: another build has neither the
             * rows nor the code, like the discovery below. */
            bool tls;
            /* Check the broker's certificate against the one stored as
             * mqtt_ca.pem. Off is encryption without knowing who is at the
             * other end. See mqtt/ohez_mqtt.cpp. */
            bool tls_verify;
#endif
#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
            /* Publish Home Assistant MQTT discovery configs, and offer the
             * firmware update entity. See mqtt/ohez_discovery.cpp. A Home
             * Assistant build only: an openHAB build cannot switch it on. */
            bool ha_discovery;
            /* Home Assistant's discovery prefix, "homeassistant" unless
             * somebody changed it in the MQTT integration. */
            char ha_prefix[32];
#endif
        } mqtt;
        struct
        {
            /* Read once, in ble_scan_setup(): the Bluetooth controller costs
             * tens of kilobytes of RAM that cannot be handed back, so a panel
             * that is not scanning must never have started it. Hence
             * SETTINGS_F_RESTART on this one and on nothing else here. */
            bool enabled;
            /* Seconds between the starts of two scan windows, and how long
             * each one lasts. Not continuous, because the radio is shared with
             * WiFi -- see ble/ble_scan.cpp. */
            int  interval;
            int  window;
            /* Ask scannable advertisers for their scan response, which is
             * where a phone or a watch carries its name. Off by default: the
             * request costs transmit airtime, which the coexistence arbiter
             * takes out of WiFi's share. Read at the start of every window,
             * so a change takes effect on the next one and not after a
             * restart. */
            bool active;
            /* Advertisements weaker than this are dropped, which is what keeps
             * the beacon table to things in the same room. */
            int  rssi_min;
            /* Seconds of silence before an advertiser is forgotten and its
             * topics are cleared. */
            int  expire;
            /* Publish plain BLE devices as well as recognised beacons. Off by
             * default: a room's worth of phones and watches is a great many
             * topics nobody asked for. */
            bool publish_all;
            /* Also publish each beacon in the format of the ESPresense
             * project (espresense/devices/<id>/<hostname>), so that a solver
             * such as ESPresense-companion can place it on a floor plan from
             * several panels. Off by default; read at the end of every window. */
            bool espresense;
#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
            /* The beacons whose nearness makes `ble/near` ON: addresses or
             * identities, separated by commas or blanks (ble/ble_presence.h).
             * Empty: no presence sensor. A Home Assistant build only. */
            char near_list[64];
            /* Near: a window's mean RSSI at or above this, in dBm. */
            int  near_rssi;
            /* Wake the display when a listed beacon comes near. */
            bool near_wake;
#endif
        } ble;
#if CONFIG_OHEZ_CONNECTOR_HOMEASSISTANT
        /* The Home Assistant server, in a Home Assistant build only (see
         * CONFIG_OHEZ_CONNECTOR). Its own section of config.json, so a panel
         * moved from one connector to the other starts from defaults rather
         * than from the other server's host. */
        struct
        {
            char hostname[32];
            int port;
            /* A long-lived access token, created on the user's profile page
             * in Home Assistant. They are about 180 characters long. */
            char token[256];
            /* The dashboard's url_path, "" for the default dashboard. */
            char dashboard[32];
            /* The doorbell, as in the openhab section: when the ring entity
             * rings (see ha_bell_rings() in homeassistant/ha_model.hpp), the
             * picture of the camera or image entity doorbell_image is shown
             * from whatever page is up, for doorbell_show seconds. Either id
             * empty turns it off. Entity ids, so letters, digits, '_' and
             * one '.'. */
            char doorbell_ring[64];
            char doorbell_image[64];
            unsigned int doorbell_show;
        } homeassistant;
#else
        struct
        {
            char hostname[32];
            int port;
            char sitemap[32];
            /* The doorbell: when the ring item turns ON or OPEN, the image
             * item's picture is shown from whatever page is up, for
             * doorbell_show seconds. Either name empty turns it off. Item
             * names, so letters, digits and '_' -- see ui/items/item_image.cpp. */
            char doorbell_ring[48];
            char doorbell_image[48];
            unsigned int doorbell_show;
        } openhab;
#endif
        /* Not under openhab: a reading is published to the MQTT broker and
         * nowhere else, so the sensors owe openHAB nothing. An installation
         * that wants the values as items subscribes to the topics through its
         * own MQTT binding -- see peripherals/sensor_main.cpp. */
        struct
        {
            struct
            {
                bool use;
                int interval;
            } bme280;
            struct
            {
                bool use;
                /* The GPIO the 1-Wire bus is on. A setting rather than a
                 * board constant: the sensor is something somebody wires to
                 * whichever pin the board has left. 0 is "not chosen". */
                int pin;
                int interval;
            } ds18b20;
        } sensors;
    } item;

    /** Mount the config store. Must succeed before loadConfig() is worth
     * calling; a false return means the settings will be the built-in defaults
     * and saveConfig() will fail. */
    bool setup();

    /**
     * Read `name` from the store into item.
     *
     * `name` is a bare file name -- "config.json", no leading slash: the store
     * owns the directory. Every field is assigned either way, so a missing,
     * oversized or unparseable file leaves a complete set of defaults rather
     * than whatever was in memory. The return value says whether the file was
     * actually read, which is what the caller needs to decide whether to offer
     * a first-run wizard, not whether item is usable.
     */
    bool loadConfig(const char *name);

    /** Write item back to the file loadConfig() was given. */
    bool saveConfig();

    /**
     * Hold this across a group of writes to item.
     *
     * There are two writers -- the web form's POST handler and the settings
     * screen's Save -- and since the web server got a task of its own they can
     * genuinely run at the same time. The handler writes item field by field
     * over twenty-odd fields, so without this a save from the panel during a
     * save from the browser could interleave them.
     *
     * Recursive, because settings_apply_live() is called with it held and
     * reads config through the same object.
     *
     * Readers are deliberately not locked. openhab_ui reads these fields on
     * every loop and taking a mutex there would cost more than the failure it
     * prevents: the worst a reader can see is one char[32] caught mid-strlcpy,
     * which shows as a truncated hostname for one iteration and is corrected on
     * the next. The writers are locked because a torn *write* is what would
     * persist.
     */
    void lock();
    void unlock();

private:
    SemaphoreHandle_t mutex = NULL;
    char config_filename[32] = "";
};

#endif
