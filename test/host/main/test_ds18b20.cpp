/* Unit tests for the DS18B20 protocol in main/peripherals/ds18b20.c.
 *
 * The other end of the bus is the simulated one in port/linux/port_onewire.c:
 * sensors that take part in a ROM search bit by bit and hand over a
 * scratchpad, through the same three time slots as real ones. What cannot be
 * tested here is the timing of those slots, which is the device port's.
 */

#include <string.h>

#include <unity.h>

#include "peripherals/ds18b20.h"
#include "port/port_onewire.h"
#include "test_suites.hpp"

static struct port_onewire_sim_s sensor(uint8_t family, uint64_t serial, double celsius)
{
    struct port_onewire_sim_s d = {};

    d.rom[0] = family;

    for (int i = 0; i < 6; ++i)
        d.rom[1 + i] = (uint8_t)(serial >> (8 * i));

    d.rom[7] = ds18b20_crc8(d.rom, 7);
    d.raw = (int16_t)(celsius * 16.0);

    return d;
}

/* The example of Maxim's application note 27: ROM code 02 1C B8 01 00 00 00
 * has the CRC A2. */
static void test_crc8(void)
{
    static const uint8_t rom[8] = {0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xA2};

    TEST_ASSERT_EQUAL_HEX8(0xA2, ds18b20_crc8(rom, 7));
    TEST_ASSERT_EQUAL_HEX8(0x00, ds18b20_crc8(rom, 8));
}

static void test_no_bus_and_empty_bus(void)
{
    struct ds18b20_s bus;
    float t = 1.0f;

    port_onewire_sim_set(NULL, 0);

    TEST_ASSERT_EQUAL(0, ds18b20_search(&bus));
    TEST_ASSERT_EQUAL(0, bus.count);
    TEST_ASSERT_FALSE(ds18b20_convert());
    TEST_ASSERT_FALSE(ds18b20_read(&bus, 0, &t));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, t);
}

static void test_one_sensor(void)
{
    struct port_onewire_sim_s dev[1] = {sensor(0x28, 0x0000071E5F01ull, 21.5)};
    struct ds18b20_s bus;
    float t = 0.0f;
    char text[DS18B20_ROM_TEXT];

    port_onewire_sim_set(dev, 1);

    TEST_ASSERT_EQUAL(1, ds18b20_search(&bus));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(dev[0].rom, bus.rom[0], 8);

    TEST_ASSERT_TRUE(ds18b20_convert());
    TEST_ASSERT_TRUE(ds18b20_read(&bus, 0, &t));
    TEST_ASSERT_EQUAL_FLOAT(21.5f, t);
    TEST_ASSERT_FALSE(ds18b20_read(&bus, 1, &t));

    ds18b20_rom_text(bus.rom[0], text);
    TEST_ASSERT_EQUAL(16, strlen(text));
    TEST_ASSERT_EQUAL_STRING_LEN("28015f1e07", text, 10);

    port_onewire_sim_set(NULL, 0);
}

/* Four sensors whose ROM codes differ in the first bits, in the middle and
 * in the last byte before the CRC: every one is found, each reads its own
 * temperature, and a second search finds them in the same order. */
static void test_four_sensors(void)
{
    struct port_onewire_sim_s dev[4] = {
        sensor(0x28, 0xFF0000000001ull, 21.5),
        sensor(0x28, 0x000000000002ull, -10.125),
        sensor(0x28, 0x800000000001ull, 125.0),
        sensor(0x22, 0x000001000002ull, -55.0),
    };
    static const float want[4] = {21.5f, -10.125f, 125.0f, -55.0f};
    struct ds18b20_s bus, again;

    port_onewire_sim_set(dev, 4);

    TEST_ASSERT_EQUAL(4, ds18b20_search(&bus));
    TEST_ASSERT_EQUAL(4, ds18b20_search(&again));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.rom, again.rom, sizeof(bus.rom));

    TEST_ASSERT_TRUE(ds18b20_convert());

    unsigned seen = 0;

    for (unsigned i = 0; i < 4; ++i)
    {
        float t = 0.0f;

        TEST_ASSERT_TRUE(ds18b20_read(&bus, i, &t));

        for (unsigned k = 0; k < 4; ++k)
        {
            if (memcmp(bus.rom[i], dev[k].rom, 8) == 0)
            {
                TEST_ASSERT_EQUAL_FLOAT(want[k], t);
                seen |= 1u << k;
            }
        }
    }

    TEST_ASSERT_EQUAL_HEX(0xF, seen);

    port_onewire_sim_set(NULL, 0);
}

/* More sensors than there is room for, and devices of another family among
 * them: the list holds DS18B20_MAX sensors and no stranger. */
static void test_crowded_bus(void)
{
    struct port_onewire_sim_s dev[8];

    for (unsigned i = 0; i < 8; ++i)
        dev[i] = sensor((i % 2 == 0) ? 0x28 : 0x10, 0x100ull * i + 7, 20.0 + i);

    struct port_onewire_sim_s more[8];

    for (unsigned i = 0; i < 8; ++i)
        more[i] = sensor(0x28, 0x10000ull * (i + 1), 20.0 + i);

    struct ds18b20_s bus;

    /* Four of the family, four not. */
    port_onewire_sim_set(dev, 8);
    TEST_ASSERT_EQUAL(4, ds18b20_search(&bus));

    for (unsigned i = 0; i < 4; ++i)
        TEST_ASSERT_EQUAL_HEX8(0x28, bus.rom[i][0]);

    /* Eight of the family. */
    port_onewire_sim_set(more, 8);
    TEST_ASSERT_EQUAL(DS18B20_MAX, ds18b20_search(&bus));

    port_onewire_sim_set(NULL, 0);
}

/* A scratchpad with a wrong CRC, and the 85 degrees of a sensor that has
 * not converted since it got power: neither is a reading. The sensor beside
 * them still reads. */
static void test_readings_that_are_refused(void)
{
    struct port_onewire_sim_s dev[3] = {
        sensor(0x28, 1, 19.0),
        sensor(0x28, 2, 30.0),
        sensor(0x28, 3, 85.0),
    };
    struct ds18b20_s bus;

    dev[1].damaged = true;
    port_onewire_sim_set(dev, 3);

    TEST_ASSERT_EQUAL(3, ds18b20_search(&bus));

    for (unsigned i = 0; i < 3; ++i)
    {
        float t = -1.0f;
        bool ok = ds18b20_read(&bus, i, &t);

        if (memcmp(bus.rom[i], dev[0].rom, 8) == 0)
        {
            TEST_ASSERT_TRUE(ok);
            TEST_ASSERT_EQUAL_FLOAT(19.0f, t);
        }
        else
        {
            TEST_ASSERT_FALSE(ok);
            TEST_ASSERT_EQUAL_FLOAT(-1.0f, t);
        }
    }

    /* The sensor is unplugged between the search and the read: the bus then
     * reads all ones, which is no scratchpad. */
    port_onewire_sim_set(dev + 2, 1);

    float t = -1.0f;

    TEST_ASSERT_FALSE(ds18b20_read(&bus, 0, &t));

    port_onewire_sim_set(NULL, 0);
}

void test_ds18b20_run(void)
{
    RUN_TEST(test_crc8);
    RUN_TEST(test_no_bus_and_empty_bus);
    RUN_TEST(test_one_sensor);
    RUN_TEST(test_four_sensors);
    RUN_TEST(test_crowded_bus);
    RUN_TEST(test_readings_that_are_refused);
}
