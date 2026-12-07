/**
 * @file ds18b20.h
 *
 * DS18B20 temperature sensors on one 1-Wire bus: which ones are there, and
 * what they read.
 *
 * Pure protocol over the bit slots of port/port_onewire.h, so the host tests
 * reach it through the simulated bus.
 *
 * Up to DS18B20_MAX sensors, each with its own supply pin connected. A
 * sensor on parasite power -- fed through the data line -- needs that line
 * driven hard during a conversion, which this does not do.
 */
#ifndef DS18B20_H
#define DS18B20_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DS18B20_MAX 4

/* A conversion at twelve bits takes 750 ms at most, says the data sheet. */
#define DS18B20_CONVERSION_MS 800

/* "28ff641e0f2c3a91" and its end. */
#define DS18B20_ROM_TEXT 17

struct ds18b20_s
{
    uint8_t rom[DS18B20_MAX][8];
    uint8_t count;
};

/** The Dallas/Maxim CRC-8 over `len` bytes: 0 over a block with its CRC. */
uint8_t ds18b20_crc8(const uint8_t *data, size_t len);

/**
 * Find the sensors on the bus: every device whose ROM code checks out and
 * whose family is a DS18B20's (0x28) or a DS1822's (0x22), in the order the
 * search meets them, which follows from the ROM codes alone and so is the
 * same every time.
 *
 * @return how many, at most DS18B20_MAX; further ones are left out.
 */
unsigned ds18b20_search(struct ds18b20_s *bus);

/** Start a conversion on every sensor at once. False if nothing answered. */
bool ds18b20_convert(void);

/**
 * Read sensor `index`, DS18B20_CONVERSION_MS or more after ds18b20_convert().
 *
 * @return false when the sensor did not answer, the checksum is wrong, or
 *   the reading is the 85 degrees a sensor holds from power-on until its
 *   first conversion -- a sensor that lost power for a moment reports that,
 *   and it must not end up in somebody's history as a temperature.
 */
bool ds18b20_read(const struct ds18b20_s *bus, unsigned index, float *temperature_c);

/** The ROM code as sixteen lower-case hex digits. */
void ds18b20_rom_text(const uint8_t rom[8], char text[DS18B20_ROM_TEXT]);

#ifdef __cplusplus
}
#endif

#endif /* DS18B20_H */
