/**
 * @file port_light.h
 *
 * The ambient light sensor, where a board has one.
 *
 * Of the four boards only the Cheap Yellow Display has one: a light-dependent
 * resistor on GPIO 34 (ADC1 channel 6). The ArduiTouch boards and the Lanbon
 * L8 have none. The reading is the raw 12-bit ADC value. It is not lux: the
 * divider around the resistor is not calibrated, and the board's published
 * examples read a low value in bright light and a high one in the dark.
 *
 * In the simulator, OHEZ_LIGHT=<0..4095> gives a sensor with that reading.
 * A Home Assistant build only (main/CMakeLists.txt).
 */
#ifndef PORT_LIGHT_H
#define PORT_LIGHT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Whether this board has a light sensor. Safe to call any time. */
bool port_light_available(void);

/**
 * One reading, 0..4095, averaged over a few samples. Brings the ADC up on the
 * first call.
 *
 * @return the reading, or -1 where there is no sensor or the ADC failed.
 */
int port_light_read(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_LIGHT_H */
