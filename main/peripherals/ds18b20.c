/**
 * @file ds18b20.c
 *
 * See ds18b20.h.
 */

#include "ds18b20.h"

#include <string.h>

#include "port/port_onewire.h"

#define CMD_SEARCH_ROM   0xF0
#define CMD_MATCH_ROM    0x55
#define CMD_SKIP_ROM     0xCC
#define CMD_CONVERT      0x44
#define CMD_READ_SCRATCH 0xBE

#define FAMILY_DS18B20 0x28
#define FAMILY_DS1822  0x22

uint8_t ds18b20_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;

    /* x^8 + x^5 + x^4 + 1, least significant bit first. */
    for (size_t i = 0; i < len; ++i)
    {
        uint8_t byte = data[i];

        for (int bit = 0; bit < 8; ++bit)
        {
            uint8_t mix = (uint8_t)((crc ^ byte) & 1u);

            crc >>= 1;

            if (mix)
                crc ^= 0x8C;

            byte >>= 1;
        }
    }

    return crc;
}

static void write_byte(uint8_t value)
{
    for (int bit = 0; bit < 8; ++bit)
        port_onewire_write_bit((value >> bit) & 1u);
}

static uint8_t read_byte(void)
{
    uint8_t value = 0;

    for (int bit = 0; bit < 8; ++bit)
        if (port_onewire_read_bit())
            value |= (uint8_t)(1u << bit);

    return value;
}

/* The search of Maxim's application note 187. Every device sends each bit of
 * its ROM code and then its complement; where the two readings are both 0,
 * devices disagree at that bit, and the search takes the 0 branch first and
 * remembers the last place it did so. The next pass takes the 1 branch there.
 * Each pass finds one device. */
unsigned ds18b20_search(struct ds18b20_s *bus)
{
    uint8_t rom[8] = {0};
    int last_discrepancy = 0; /* 1..64, 0 for none */
    bool last_device = false;

    bus->count = 0;

    /* Twice as many passes as there is room for: a bus may hold other kinds
     * of device, and a pass that fails its CRC is not a reason to stop. */
    for (unsigned pass = 0; pass < 2 * DS18B20_MAX + 4 && last_device == false; ++pass)
    {
        if (port_onewire_reset() == false)
            break;

        write_byte(CMD_SEARCH_ROM);

        int last_zero = 0;
        bool failed = false;

        for (int bit = 1; bit <= 64; ++bit)
        {
            bool id = port_onewire_read_bit();
            bool complement = port_onewire_read_bit();
            uint8_t mask = (uint8_t)(1u << ((bit - 1) & 7));
            uint8_t *byte = &rom[(bit - 1) >> 3];
            bool direction;

            if (id && complement)
            {
                /* Nobody answered: the devices went away in mid-search. */
                failed = true;
                break;
            }

            if (id != complement)
            {
                direction = id;
            }
            else
            {
                if (bit < last_discrepancy)
                    direction = (*byte & mask) != 0;
                else
                    direction = (bit == last_discrepancy);

                if (direction == false)
                    last_zero = bit;
            }

            if (direction)
                *byte |= mask;
            else
                *byte &= (uint8_t)~mask;

            port_onewire_write_bit(direction);
        }

        if (failed)
            break;

        last_discrepancy = last_zero;

        if (last_discrepancy == 0)
            last_device = true;

        /* All zeroes has a valid CRC too, and is a bus held low. */
        if (rom[0] == 0 || ds18b20_crc8(rom, 8) != 0)
            continue;

        if (rom[0] != FAMILY_DS18B20 && rom[0] != FAMILY_DS1822)
            continue;

        if (bus->count < DS18B20_MAX)
            memcpy(bus->rom[bus->count++], rom, 8);
    }

    return bus->count;
}

bool ds18b20_convert(void)
{
    if (port_onewire_reset() == false)
        return false;

    write_byte(CMD_SKIP_ROM);
    write_byte(CMD_CONVERT);

    return true;
}

bool ds18b20_read(const struct ds18b20_s *bus, unsigned index, float *temperature_c)
{
    uint8_t pad[9];

    if (index >= bus->count || port_onewire_reset() == false)
        return false;

    write_byte(CMD_MATCH_ROM);

    for (int i = 0; i < 8; ++i)
        write_byte(bus->rom[index][i]);

    write_byte(CMD_READ_SCRATCH);

    for (int i = 0; i < 9; ++i)
        pad[i] = read_byte();

    if (ds18b20_crc8(pad, 9) != 0)
        return false;

    /* A bus that reads all zeroes checks out as well. The configuration
     * register never does: its low five bits are ones. */
    if ((pad[4] & 0x1F) != 0x1F)
        return false;

    int16_t raw = (int16_t)((uint16_t)pad[0] | ((uint16_t)pad[1] << 8));

    if (raw == 0x0550)
        return false;

    /* At less than twelve bits the lowest ones are undefined. */
    switch ((pad[4] >> 5) & 3)
    {
    case 0:
        raw &= ~7;
        break;

    case 1:
        raw &= ~3;
        break;

    case 2:
        raw &= ~1;
        break;

    default:
        break;
    }

    *temperature_c = (float)raw / 16.0f;

    return true;
}

void ds18b20_rom_text(const uint8_t rom[8], char text[DS18B20_ROM_TEXT])
{
    static const char hex[] = "0123456789abcdef";

    for (int i = 0; i < 8; ++i)
    {
        text[2 * i] = hex[rom[i] >> 4];
        text[2 * i + 1] = hex[rom[i] & 15];
    }

    text[16] = '\0';
}
