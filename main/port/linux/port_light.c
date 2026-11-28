/**
 * @file port_light.c
 *
 * See port_light.h. The simulator side: OHEZ_LIGHT=<0..4095> is a sensor with
 * that reading, so the topic and the Home Assistant entity can be tried
 * without a Cheap Yellow Display.
 */

#include "port_light.h"

#include <stdlib.h>

static int light_value(void)
{
    const char *v = getenv("OHEZ_LIGHT");

    if (v == NULL || v[0] == '\0')
        return -1;

    long n = strtol(v, NULL, 10);

    return (n < 0) ? 0 : (n > 4095) ? 4095 : (int)n;
}

bool port_light_available(void)
{
    return light_value() >= 0;
}

int port_light_read(void)
{
    return light_value();
}
