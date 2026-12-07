#include "sensor_main.hpp"

#include "debug.h"
#include "sensor_bme280.hpp"
#include "sensor_ds18b20.hpp"

#include "ds18b20.h"

#include "mqtt/ohez_mqtt.hpp"
#include "port/port_sys.h"

#include "config/config.hpp"

static bool sensor_bme280_initialized = false;
static bool sensor_ds18b20_initialized = false;

void sensor_main_setup(Config &config)
{
    if (config.item.sensors.bme280.use == true)
    {
        /* Only when one actually answered. Polling a sensor that is not there
         * would be a hundred failed I2C transactions an hour and a topic that
         * never updates, with nothing said about why. */
        sensor_bme280_initialized = sensor_bme280_setup();
    }

    if (config.item.sensors.ds18b20.use == true)
    {
        /* The same: a bus nothing answered on is left alone from here on. */
        sensor_ds18b20_initialized = (sensor_ds18b20_setup(config.item.sensors.ds18b20.pin) != 0);
    }
}

/* A DS18B20 takes three quarters of a second to measure, and the loop this
 * runs on draws the screen. So a round is two steps with the wait between
 * them left to the loop: the conversion is started on all sensors at once,
 * and they are read on the first pass after it is through. */
static void ds18b20_loop(Config &config)
{
    static uint64_t next_round = 0;
    static uint64_t read_at = 0;

    if (read_at == 0)
    {
        if (port_millis() < next_round)
            return;

        next_round = port_millis() + (uint64_t)config.item.sensors.ds18b20.interval * 1000;

        if (sensor_ds18b20_convert() == true)
            read_at = port_millis() + DS18B20_CONVERSION_MS;

        return;
    }

    if (port_millis() < read_at)
        return;

    read_at = 0;

    for (unsigned i = 0; i < sensor_ds18b20_count(); i++)
    {
        float temperature = 0.0f;

        if (sensor_ds18b20_read(i, &temperature) == true)
            ohez_mqtt_publish_ds18b20(sensor_ds18b20_id(i), temperature);
    }
}

void sensor_main_loop(Config &config)
{
    static uint64_t bme280_refresh_timeout = 0;

    /* First, because the BME280's branch below returns on a failed read. */
    if (sensor_ds18b20_initialized == true)
        ds18b20_loop(config);

    if ((sensor_bme280_initialized == true) && (port_millis() >= bme280_refresh_timeout))
    {
        float temperature = 0.0f;
        float humidity = 0.0f;
        float pressure = 0.0f;

#if CONFIG_OHEZ_DEBUG_SENSOR_MAIN
        printf("sensor_main_loop: refreshing bme280\r\n");
#endif
        bme280_refresh_timeout = port_millis() + config.item.sensors.bme280.interval * 1000;

        if (sensor_bme280_read(&temperature, &humidity, &pressure) == false)
            return;

        /* The MQTT broker is where a reading goes, and the only place: an
         * openHAB installation that wants one subscribes to the topic through
         * its own MQTT binding rather than being POSTed to from here. That is
         * also the whole of the coupling between the sensors and MQTT -- the
         * client is told about a reading, it does not go looking for one, so
         * enabling the sensor still means the one setting it always did, and
         * it returns at once when there is no broker connection. */
        ohez_mqtt_publish_bme280(temperature, humidity, pressure);
    }
}

bool sensor_main_bme280_active(void)
{
    return sensor_bme280_initialized;
}

bool sensor_main_ds18b20_active(void)
{
    return sensor_ds18b20_initialized;
}
