#ifndef SENSOR_DS18B20_HPP
#define SENSOR_DS18B20_HPP

/**
 * The DS18B20 temperature sensors on the 1-Wire bus. This file owns the bus
 * and the list of sensors found on it at boot; peripherals/sensor_main.cpp
 * decides when a conversion runs and hands the readings to MQTT.
 */

/** Take `gpio` as the bus and look for sensors.
 *  @return how many were found; 0 for a pin that cannot be a bus as well. */
unsigned sensor_ds18b20_setup(int gpio);

/** The sensors found by sensor_ds18b20_setup(). */
unsigned sensor_ds18b20_count(void);

/** Sensor `index`'s ROM code, sixteen hex digits: what its topic is named
 *  after, since it is the one thing about a sensor that never changes. */
const char *sensor_ds18b20_id(unsigned index);

/** Start a conversion on all of them. The readings are ready
 *  DS18B20_CONVERSION_MS later. */
bool sensor_ds18b20_convert(void);

/** Read sensor `index` after a conversion, and remember the reading for
 *  sensor_ds18b20_last(). @return false if there is none; nothing is
 *  published then. */
bool sensor_ds18b20_read(unsigned index, float *temperature_c);

/** The last reading of sensor `index` that succeeded, for the Systeminfo
 *  page. @return false if the last read failed or none was taken yet. */
bool sensor_ds18b20_last(unsigned index, float *temperature_c);

#endif
