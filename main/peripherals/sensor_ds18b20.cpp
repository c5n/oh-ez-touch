#include "sensor_ds18b20.hpp"
#include "debug.h"

#include <stdio.h>

#include "ds18b20.h"
#include "port/port_onewire.h"

static struct ds18b20_s ds_bus;
static char  ds_id[DS18B20_MAX][DS18B20_ROM_TEXT];
static float ds_last[DS18B20_MAX];
static bool  ds_last_valid[DS18B20_MAX];

unsigned sensor_ds18b20_setup(int gpio)
{
    ds_bus.count = 0;

    if (port_onewire_init(gpio) == false)
    {
        printf("sensor_ds18b20_setup: GPIO %d cannot be a 1-Wire bus\r\n", gpio);
        return 0;
    }

    unsigned count = ds18b20_search(&ds_bus);

    for (unsigned i = 0; i < count; i++)
    {
        ds18b20_rom_text(ds_bus.rom[i], ds_id[i]);
        ds_last_valid[i] = false;
        printf("sensor_ds18b20_setup: sensor %s on GPIO %d\r\n", ds_id[i], gpio);
    }

    if (count == 0)
        printf("sensor_ds18b20_setup: no sensor on GPIO %d\r\n", gpio);

    return count;
}

unsigned sensor_ds18b20_count(void)
{
    return ds_bus.count;
}

const char *sensor_ds18b20_id(unsigned index)
{
    return (index < ds_bus.count) ? ds_id[index] : "";
}

bool sensor_ds18b20_convert(void)
{
    return ds_bus.count != 0 && ds18b20_convert();
}

bool sensor_ds18b20_read(unsigned index, float *temperature_c)
{
    if (index >= ds_bus.count)
        return false;

    /* A failed read clears the remembered value: the Systeminfo page shows
     * "--" rather than a temperature nobody has measured lately. */
    ds_last_valid[index] = ds18b20_read(&ds_bus, index, temperature_c);

    if (ds_last_valid[index] == false)
    {
#if CONFIG_OHEZ_DEBUG_SENSOR_DS18B20
        printf("sensor_ds18b20_read: %s: no reading\r\n", ds_id[index]);
#endif
        return false;
    }

    ds_last[index] = *temperature_c;

#if CONFIG_OHEZ_DEBUG_SENSOR_DS18B20
    printf("sensor_ds18b20_read: %s: %.3f C\r\n", ds_id[index], *temperature_c);
#endif

    return true;
}

bool sensor_ds18b20_last(unsigned index, float *temperature_c)
{
    if (index >= ds_bus.count || ds_last_valid[index] == false)
        return false;

    *temperature_c = ds_last[index];

    return true;
}
