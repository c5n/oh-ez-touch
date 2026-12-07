/**
 * @file webui_api.cpp
 *
 * The transport half of the REST API -- see webui_api.hpp for the routes and
 * webui_api_json.cpp for everything they mean.
 *
 * These handlers run on the web server's task, not the one that owns LVGL.
 * That constraint is written down at the top of webui.cpp; the two places it
 * bites here are Config, which every access takes the lock for, and playing a
 * sound, which goes through ui_beep_request() -- a recorded request that
 * openhab_ui_loop() carries out, never ui_beep_play() itself.
 */

#include "webui_api.hpp"

#include "webui_api_json.hpp"
#include "webui_transport.h"

#include "config/config_fields.hpp"
#include "net/wlan.hpp"
#include "port/port_net.h"
#include "port/port_sys.h"
#include "version.h"
#include "config/pin_store.h"
#if CONFIG_MQTT_TRANSPORT_SSL
#include "mqtt/ohez_mqtt.hpp"
#include "port/port_storage.h"
#endif
#include "ui/ui_pin.hpp"

#include <ArduinoJson.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Config *api_config = NULL;

/* Measure, allocate, fill, send: the two passes every webui_api_json producer
 * supports, so a response is never truncated into invalid JSON. */
static void webui_api_send_json(webui_request_t *req,
                                size_t (*produce)(char *out, size_t out_size))
{
    size_t need = produce(NULL, 0);

    char *body = (char *)malloc(need + 1);

    if (body == NULL)
    {
        webui_send(req, 500, "application/json", "{\"error\":\"out of memory\"}");
        return;
    }

    produce(body, need + 1);

    webui_send(req, 200, "application/json", body);

    free(body);
}

/* ------------------------------------------------------------------ status */

/* Filled per request and read before the handler returns; the hostname/ssid/
 * ip/mac pointers refer to the handler's own port_net_info_t, which outlives
 * the send below. Static only so produce_status() can reach them. */
static struct webui_api_status_s status;

static char status_build[32];

static size_t produce_status(char *out, size_t out_size)
{
    return webui_api_status_json(&status, out, out_size);
}

static void webui_api_handle_status(webui_request_t *req)
{
    port_net_info_t net;

    port_net_info(&net);

    snprintf(status.version, sizeof(status.version), "%u.%02u",
             (unsigned)VERSION_MAJOR, (unsigned)VERSION_MINOR);
    status.target = TARGET_NAME;
    snprintf(status_build, sizeof(status_build), "%s %s", __DATE__, __TIME__);
    status.build = status_build;
    status.uptime_s = (unsigned long long)(port_millis() / 1000);
    status.hostname = net.hostname;
    status.ssid = net.ssid;
    status.bssid = net.bssid;
    status.wired = (net.rssi == PORT_NET_RSSI_WIRED);
    status.rssi = (int)net.rssi;
    status.ip = net.ip;
    status.mac = net.mac;
    status.free_heap = (unsigned long)port_free_heap();
    status.largest_block = (unsigned long)port_largest_free_block();

    struct wlan_stats_s ws;

    wlan_stats(&ws);
    status.wlan_connects = ws.connects;
    status.wlan_disconnects = ws.disconnects;
    status.wlan_roams = ws.roams;
    status.wlan_last_reason = ws.last_reason;
    status.wlan_channel = ws.channel;
    status.wlan_online_s = ws.online_s;

    webui_api_send_json(req, produce_status);
}

/* ------------------------------------------------------------------ config */

static size_t produce_config(char *out, size_t out_size)
{
    return webui_api_config_json(&api_config->item, out, out_size);
}

static void webui_api_handle_config_get(webui_request_t *req)
{
    /* The lock is held across the measure and the fill, so the two passes see
     * the same values -- a save landing between them would otherwise size the
     * buffer for one document and serialize another. */
    api_config->lock();

    webui_api_send_json(req, produce_config);

    api_config->unlock();
}

static void webui_api_handle_config_post(webui_request_t *req)
{
    /* The transport has already buffered the body: it is a form-sized POST,
     * not a stream, so req->args is the JSON and WEBUI_BODY_MAX's 4096 is the
     * ceiling -- checked there, with a 400, before this handler runs. */
    if (req->args == NULL || req->args_len == 0)
    {
        webui_send(req, 400, "application/json",
                   "{\"error\":\"expected a JSON object\"}");
        return;
    }

    /* Bounded by the body plus the fixed overhead, as the apply contract
     * promises -- the response repeats names out of the request. */
    size_t out_size = req->args_len + WEBUI_API_APPLY_RESPONSE_OVERHEAD;

    char *body = (char *)malloc(out_size);

    if (body == NULL)
    {
        webui_send(req, 500, "application/json", "{\"error\":\"out of memory\"}");
        return;
    }

    api_config->lock();

    bool applied = webui_api_config_apply(&api_config->item, req->args,
                                          req->args_len, body, out_size);

    if (applied == true)
    {
        /* The same two steps a save from the form takes, and in the same
         * order: persist, then re-apply what does not need a reboot. */
        api_config->saveConfig();
        settings_apply_live(api_config);
    }

    api_config->unlock();

    webui_send(req, (applied == true) ? 200 : 400, "application/json", body);

    free(body);
}

/* ------------------------------------------------------------------- sound */

static size_t produce_sounds(char *out, size_t out_size)
{
    return webui_api_sounds_json(out, out_size);
}

static void webui_api_handle_sounds(webui_request_t *req)
{
    webui_api_send_json(req, produce_sounds);
}

static void webui_api_handle_sound(webui_request_t *req)
{
    if (req->args == NULL || req->args_len == 0)
    {
        webui_send(req, 400, "application/json",
                   "{\"error\":\"expected a JSON object with a name\"}");
        return;
    }

    /* Smaller than the config bound: the 400 lists the vocabulary, which is
     * fixed-size, and the 200 echoes one canonical name. */
    char body[1024];

    enum ui_sound_e sound;
    bool            force;

    bool queued = webui_api_sound_parse(req->args, req->args_len, &sound, &force,
                                        body, sizeof(body));

    if (queued == true)
    {
        /* A recorded request, carried out by openhab_ui_loop() on the task
         * that owns LVGL -- calling ui_beep_play() from here is the thing
         * webui.cpp's header says a handler must not do. */
        ui_beep_request(sound, force);
    }

    webui_send(req, (queued == true) ? 200 : 400, "application/json", body);
}

/* -------------------------------------------------------------------- PINs */

/* Whether each PIN is set, and nothing more: the store holds no digits to
 * report, and an unlock is a property of whoever is standing at the panel,
 * not of the network. */
static void webui_api_handle_pin_get(webui_request_t *req)
{
    char body[96];

    snprintf(body, sizeof(body), "{\"system\":{\"set\":%s},\"item\":{\"set\":%s}}",
             pin_store_is_set(PIN_SCOPE_SYSTEM) ? "true" : "false",
             pin_store_is_set(PIN_SCOPE_ITEM) ? "true" : "false");
    webui_send(req, 200, "application/json", body);
}

/* {"clear":"system"} or {"clear":"item"}: the way back from a forgotten PIN.
 * There is no "set" -- a PIN chosen over the network is a PIN nobody at the
 * panel was asked about, and the panel's own Device page is where one is
 * set. Like everything else on this interface it is unauthenticated: the
 * PINs keep the people at the panel out, not the network. */
static void webui_api_handle_pin_post(webui_request_t *req)
{
    JsonDocument     doc;
    enum pin_scope_e scope;

    if (req->args == NULL || req->args_len == 0
        || deserializeJson(doc, req->args, req->args_len) != DeserializationError::Ok
        || pin_scope_from_name(doc["clear"].as<const char *>(), &scope) == false)
    {
        webui_send(req, 400, "application/json",
                   "{\"error\":\"expected a JSON object with clear: system or item\"}");
        return;
    }

    ui_pin_request_clear(scope);

    char body[48];

    snprintf(body, sizeof(body), "{\"cleared\":\"%s\"}", pin_scope_name(scope));
    webui_send(req, 200, "application/json", body);
}

/* ------------------------------------------------- MQTT broker certificate */

#if CONFIG_MQTT_TRANSPORT_SSL
/* Whether a certificate is stored, and its size. Not the certificate: it is
 * no secret, but nothing here needs it back either. */
static void webui_api_handle_mqtt_ca_get(webui_request_t *req)
{
    char    body[64];
    ssize_t size = port_storage_size(OHEZ_MQTT_CA_FILE);

    snprintf(body, sizeof(body), "{\"stored\":%s,\"bytes\":%d}", (size > 0) ? "true" : "false",
             (size > 0) ? (int)size : 0);
    webui_send(req, 200, "application/json", body);
}

/* The body is the certificate, as PEM text:
 *
 *   curl --data-binary @ca.pem http://<panel>/api/mqtt_ca
 *
 * An empty body removes it. Whether it parses is for the TLS stack to say at
 * the next connect; what is refused here is what is plainly not a
 * certificate, so that a mistyped command does not replace a working one. */
static void webui_api_handle_mqtt_ca_post(webui_request_t *req)
{
    static const char begin[] = "-----BEGIN CERTIFICATE-----";
    size_t len = (req->args != NULL) ? req->args_len : 0;

    if (len > OHEZ_MQTT_CA_MAX)
    {
        webui_send(req, 400, "application/json", "{\"error\":\"too large\"}");
        return;
    }

    if (len != 0 && (len < sizeof(begin) || memmem(req->args, len, begin, sizeof(begin) - 1) == NULL))
    {
        webui_send(req, 400, "application/json",
                   "{\"error\":\"expected a certificate in PEM, or an empty body to remove it\"}");
        return;
    }

    if (port_storage_write(OHEZ_MQTT_CA_FILE, (len != 0) ? req->args : "", len) != (ssize_t)len)
    {
        webui_send(req, 500, "application/json", "{\"error\":\"cannot store it\"}");
        return;
    }

    ohez_mqtt_request_ca_reload();

    char body[64];

    snprintf(body, sizeof(body), "{\"stored\":%s,\"bytes\":%u}", (len != 0) ? "true" : "false",
             (unsigned)len);
    webui_send(req, 200, "application/json", body);
}
#endif

/* ------------------------------------------------------------------ routes */

void webui_api_setup(Config *config)
{
    api_config = config;

    webui_transport_route("/api/status", WEBUI_GET, webui_api_handle_status);
    webui_transport_route("/api/config", WEBUI_GET, webui_api_handle_config_get);
    webui_transport_route("/api/config", WEBUI_POST, webui_api_handle_config_post);
    webui_transport_route("/api/sound", WEBUI_POST, webui_api_handle_sound);
    webui_transport_route("/api/sounds", WEBUI_GET, webui_api_handle_sounds);
    webui_transport_route("/api/pin", WEBUI_GET, webui_api_handle_pin_get);
    webui_transport_route("/api/pin", WEBUI_POST, webui_api_handle_pin_post);
#if CONFIG_MQTT_TRANSPORT_SSL
    webui_transport_route("/api/mqtt_ca", WEBUI_GET, webui_api_handle_mqtt_ca_get);
    webui_transport_route("/api/mqtt_ca", WEBUI_POST, webui_api_handle_mqtt_ca_post);
#endif
}
