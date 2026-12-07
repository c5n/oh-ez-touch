/**
 * @file port_onewire.h
 *
 * One 1-Wire bus, a bit at a time.
 *
 * The protocol above this -- the ROM search, the commands of a DS18B20, the
 * checksums -- is peripherals/ds18b20.c and is shared; what a port owns is
 * the three time slots, because they are microseconds on a pin.
 *
 * Device: a GPIO driven open-drain, timed with interrupts masked for the
 *   length of a slot. The bus needs its 4.7 kOhm pull-up to 3V3; the pin's
 *   own is some 45 kOhm and only keeps an unconnected pin from floating.
 * Host:   a bus of simulated sensors, for the tests and for a simulator that
 *   was asked for them (OHEZ_DS18B20). Without either there is no bus.
 */
#ifndef PORT_ONEWIRE_H
#define PORT_ONEWIRE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Take `gpio` as the bus.
 *
 * @return false for a pin that cannot be one: outside what the chip has,
 *   input-only, or wired to the flash or the serial console.
 */
bool port_onewire_init(int gpio);

/** A reset pulse. @return whether anything answered with a presence pulse. */
bool port_onewire_reset(void);

void port_onewire_write_bit(bool bit);

bool port_onewire_read_bit(void);

/* ------------------------------------------------------------- host only */

/** One simulated DS18B20. */
struct port_onewire_sim_s
{
    uint8_t rom[8];  /* family, six serial bytes, CRC */
    int16_t raw;     /* the temperature register: sixteenths of a degree */
    bool    damaged; /* its scratchpad arrives with a wrong CRC */
};

/**
 * Put `count` simulated sensors on the host's bus, or take them off with 0.
 * `devices` is not copied. Does nothing on the device.
 */
void port_onewire_sim_set(struct port_onewire_sim_s *devices, unsigned count);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ONEWIRE_H */
