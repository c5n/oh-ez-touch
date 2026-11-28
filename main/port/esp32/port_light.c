/**
 * @file port_light.c
 *
 * See port_light.h. The ESP32 side: one-shot ADC reads on the board's light
 * pin, where board_pins.h names one.
 */

#include "port_light.h"

#include "board_pins.h"

#ifdef OHEZ_LIGHT_PIN

#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"

/* Averaged: a single conversion of a high-impedance divider jumps by tens of
 * counts. */
#define LIGHT_SAMPLES 8

static const char *TAG = "port_light";

static adc_oneshot_unit_handle_t light_adc = NULL;
static adc_channel_t             light_channel;
static bool                      light_failed = false;

static bool light_init(void)
{
    adc_unit_t unit;

    if (light_adc != NULL)
        return true;

    if (light_failed)
        return false;

    light_failed = true;

    if (adc_oneshot_io_to_channel(OHEZ_LIGHT_PIN, &unit, &light_channel) != ESP_OK
        || unit != ADC_UNIT_1)
    {
        /* ADC2 is the WiFi driver's while the radio is on. */
        ESP_LOGE(TAG, "GPIO %d is not on ADC1", OHEZ_LIGHT_PIN);
        return false;
    }

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };

    if (adc_oneshot_new_unit(&unit_cfg, &light_adc) != ESP_OK)
    {
        ESP_LOGE(TAG, "cannot claim ADC1");
        light_adc = NULL;
        return false;
    }

    /* The full 0..3.3 V range. */
    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };

    if (adc_oneshot_config_channel(light_adc, light_channel, &chan_cfg) != ESP_OK)
    {
        ESP_LOGE(TAG, "cannot configure the light channel");
        adc_oneshot_del_unit(light_adc);
        light_adc = NULL;
        return false;
    }

    light_failed = false;

    return true;
}

bool port_light_available(void)
{
    return true;
}

int port_light_read(void)
{
    int sum = 0;

    if (light_init() == false)
        return -1;

    for (int i = 0; i < LIGHT_SAMPLES; i++)
    {
        int raw = 0;

        if (adc_oneshot_read(light_adc, light_channel, &raw) != ESP_OK)
            return -1;

        sum += raw;
    }

    return (sum + LIGHT_SAMPLES / 2) / LIGHT_SAMPLES;
}

#else

bool port_light_available(void)
{
    return false;
}

int port_light_read(void)
{
    return -1;
}

#endif
