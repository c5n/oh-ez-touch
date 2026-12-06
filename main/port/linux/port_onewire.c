/**
 * @file linux/port_onewire.c
 *
 * See port_onewire.h. No pin on a desktop, so the bus here is the other end
 * of the protocol: simulated DS18B20s that answer a reset, take part in a ROM
 * search bit by bit and hand over a scratchpad. peripherals/ds18b20.c talks
 * to them through the same three slots as to real ones, which is what lets
 * the host tests cover the search.
 *
 * The sensors come from port_onewire_sim_set(), which the tests call, or
 * from the environment of a simulator:
 *
 *   OHEZ_DS18B20=21.5,-3.25 ./build/linux/oh-ez-touch.elf
 *
 * is two sensors with those readings. Without either there is no bus --
 * the same refusal to invent a reading as in port_bme280.c.
 */
#include "port_onewire.h"

#include <stdlib.h>
#include <string.h>

#define ENV_MAX 4

enum phase_e
{
    PHASE_IDLE,
    PHASE_ROM_COMMAND,
    PHASE_SEARCH,
    PHASE_MATCH,
    PHASE_FUNCTION,
    PHASE_READ,
};

static struct port_onewire_sim_s *sim_devices = NULL;
static unsigned sim_count = 0;
static struct port_onewire_sim_s env_devices[ENV_MAX];

static enum phase_e phase = PHASE_IDLE;
static uint32_t selected = 0; /* a bit per device still listening */
static uint8_t  shift = 0;    /* the command byte arriving */
static unsigned bit_at = 0;
static unsigned search_step = 0; /* 0: bit, 1: complement, 2: direction */
static uint8_t  scratchpad[9];

static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;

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

static bool rom_bit(unsigned device, unsigned bit)
{
    return (sim_devices[device].rom[bit >> 3] >> (bit & 7)) & 1u;
}

void port_onewire_sim_set(struct port_onewire_sim_s *devices, unsigned count)
{
    sim_devices = devices;
    sim_count = (count > 32) ? 32 : count;
    phase = PHASE_IDLE;
}

bool port_onewire_init(int gpio)
{
    (void)gpio;

    if (sim_count != 0)
        return true;

    const char *env = getenv("OHEZ_DS18B20");

    if (env == NULL || env[0] == '\0')
        return false;

    unsigned n = 0;

    while (n < ENV_MAX)
    {
        char *end;
        double value = strtod(env, &end);

        if (end == env)
            break;

        struct port_onewire_sim_s *d = &env_devices[n];

        memset(d, 0, sizeof(*d));
        d->rom[0] = 0x28;
        d->rom[1] = (uint8_t)(n + 1);
        d->rom[2] = 0x5E;
        d->rom[3] = 0x1F;
        d->rom[7] = crc8(d->rom, 7);
        d->raw = (int16_t)(value * 16.0);
        ++n;

        if (*end != ',')
            break;

        env = end + 1;
    }

    port_onewire_sim_set(env_devices, n);

    return n != 0;
}

bool port_onewire_reset(void)
{
    if (sim_count == 0)
    {
        phase = PHASE_IDLE;
        return false;
    }

    phase = PHASE_ROM_COMMAND;
    selected = (sim_count >= 32) ? 0xFFFFFFFFu : ((1u << sim_count) - 1u);
    shift = 0;
    bit_at = 0;

    return true;
}

/* A written bit that every listening device compares with its own ROM code:
 * the ones that differ stop listening. */
static void narrow(unsigned bit, bool value)
{
    for (unsigned i = 0; i < sim_count; ++i)
        if (((selected >> i) & 1u) && rom_bit(i, bit) != value)
            selected &= ~(1u << i);
}

static void command(uint8_t byte)
{
    if (phase == PHASE_ROM_COMMAND)
    {
        bit_at = 0;

        if (byte == 0xF0)
        {
            phase = PHASE_SEARCH;
            search_step = 0;
        }
        else if (byte == 0x55)
        {
            phase = PHASE_MATCH;
        }
        else if (byte == 0xCC)
        {
            phase = PHASE_FUNCTION;
        }
        else
        {
            phase = PHASE_IDLE;
        }

        return;
    }

    /* PHASE_FUNCTION. A conversion takes no time here. */
    if (byte == 0xBE)
    {
        phase = PHASE_IDLE;

        for (unsigned i = 0; i < sim_count; ++i)
        {
            if (((selected >> i) & 1u) == 0)
                continue;

            const struct port_onewire_sim_s *d = &sim_devices[i];

            scratchpad[0] = (uint8_t)((uint16_t)d->raw & 0xFF);
            scratchpad[1] = (uint8_t)((uint16_t)d->raw >> 8);
            scratchpad[2] = 0x4B;
            scratchpad[3] = 0x46;
            scratchpad[4] = 0x7F;
            scratchpad[5] = 0xFF;
            scratchpad[6] = 0x0C;
            scratchpad[7] = 0x10;
            scratchpad[8] = crc8(scratchpad, 8);

            if (d->damaged)
                scratchpad[8] ^= 0x5A;

            phase = PHASE_READ;
            bit_at = 0;
            break;
        }
    }
    else
    {
        phase = PHASE_IDLE;
    }
}

void port_onewire_write_bit(bool bit)
{
    switch (phase)
    {
    case PHASE_ROM_COMMAND:
    case PHASE_FUNCTION:
        if (bit)
            shift |= (uint8_t)(1u << bit_at);

        if (++bit_at == 8)
        {
            uint8_t byte = shift;

            shift = 0;
            bit_at = 0;
            command(byte);
        }
        break;

    case PHASE_SEARCH:
        if (search_step == 2)
        {
            narrow(bit_at, bit);
            search_step = 0;

            if (++bit_at == 64)
                phase = PHASE_IDLE;
        }
        break;

    case PHASE_MATCH:
        narrow(bit_at, bit);

        if (++bit_at == 64)
        {
            phase = PHASE_FUNCTION;
            bit_at = 0;
            shift = 0;
        }
        break;

    default:
        break;
    }
}

bool port_onewire_read_bit(void)
{
    if (phase == PHASE_SEARCH && search_step < 2)
    {
        /* The bus is a wired AND: a device that sends a 0 wins. */
        bool level = true;

        for (unsigned i = 0; i < sim_count; ++i)
            if (((selected >> i) & 1u) && rom_bit(i, bit_at) == (search_step == 1))
                level = false;

        ++search_step;

        return level;
    }

    if (phase == PHASE_READ)
    {
        bool level = (scratchpad[bit_at >> 3] >> (bit_at & 7)) & 1u;

        if (++bit_at == 72)
            phase = PHASE_IDLE;

        return level;
    }

    /* Nobody drives the line. */
    return true;
}
