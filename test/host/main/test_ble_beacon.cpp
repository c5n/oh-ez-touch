/* Unit tests for the beacon parsers in main/ble/ble_beacon.cpp.
 *
 * This is the part of the BLE work that most needs them. The three layouts are
 * specified by Apple and by Google and cannot be checked by reading the code
 * that consumes them; the bytes arrive from devices nobody here wrote, so
 * malformed input is the normal case rather than the exception; and the one
 * place any of it can be exercised is a test, because the device firmware has
 * never been run on hardware and a desktop has no Bluetooth to hear a real
 * advertisement with.
 *
 * Which is why ble_beacon.cpp has no radio, no LVGL and no Config in it: the
 * split in port_ble.h -- the port yields raw advertisement bytes, the parsing
 * happens above it -- exists so that these tests can be written at all.
 *
 * The fixtures below are the same shape as the ones in
 * main/port/linux/port_ble.c, deliberately written out again rather than shared
 * with them: a test that imports the fixture it is checking against proves only
 * that two copies of the same mistake agree.
 *
 * Run with:
 *   cd test/host && idf.py build && ./build/oh-ez-touch-host-test.elf
 */

#include <unity.h>

#include <string.h>

#include "ble/ble_beacon.hpp"
#include "test_suites.hpp"

/* An AD structure is `length, type, data...`, and the length counts the type
 * byte. Every advertisement starts with the flags structure. */
#define AD_FLAGS 0x02, 0x01, 0x06

static struct ble_beacon_s beacon;

/* ---------------------------------------------------------------- iBeacon */

static const uint8_t ibeacon[] = {
    AD_FLAGS,
    0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15,
    0xF7, 0x82, 0x6D, 0xA6, 0x4F, 0xA2, 0x4E, 0x98,
    0x80, 0x24, 0xBC, 0x5B, 0x71, 0xE0, 0x89, 0x3E,
    0x03, 0xE8, /* major 1000 */
    0x00, 0x2A, /* minor 42   */
    0xC5        /* -59 dBm at one metre */
};

static void test_ibeacon(void)
{
    ble_beacon_parse(ibeacon, sizeof(ibeacon), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_IBEACON, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("f7826da6-4fa2-4e98-8024-bc5b71e0893e-1000-42", beacon.id);
    TEST_ASSERT_EQUAL_INT(-59, beacon.ref_power);
    /* No AD type 0x0A in this advertisement, and the iBeacon power must not be
     * mistaken for one: only ref_power can produce a distance. */
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_POWER_UNKNOWN, beacon.tx_power);
    TEST_ASSERT_EQUAL_STRING("", beacon.name);
    TEST_ASSERT_FALSE(beacon.have_telemetry);
    /* An iBeacon's manufacturer data *is* its identity, which the id carries
     * digested; publishing the same bytes again as hex would be a second copy
     * of one thing. */
    TEST_ASSERT_EQUAL_STRING("", beacon.manufacturer);
}

/* The identity buffer is sized for the longest this format can produce, and
 * "longest" means both counters at 65535. */
static void test_ibeacon_longest_identity_fits(void)
{
    uint8_t adv[sizeof(ibeacon)];

    memcpy(adv, ibeacon, sizeof(adv));

    /* major and minor to 0xFFFF, and the UUID to all ff. */
    memset(&adv[9], 0xFF, 16 + 4);

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_STRING("ffffffff-ffff-ffff-ffff-ffffffffffff-65535-65535", beacon.id);
    TEST_ASSERT_EQUAL_UINT(strlen(beacon.id) + 1, 49);
    TEST_ASSERT_TRUE(strlen(beacon.id) + 1 <= BLE_BEACON_ID_SIZE);
}

/* Another company's manufacturer data is not an iBeacon however much it looks
 * like one -- the company identifier is the only thing that says which. */
static void test_manufacturer_data_from_another_company(void)
{
    uint8_t adv[sizeof(ibeacon)];

    memcpy(adv, ibeacon, sizeof(adv));
    adv[5] = 0x59; /* Nordic, little-endian 0x0059 */
    adv[6] = 0x00;

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("", beacon.id);
    /* The whole structure, kept as hex with the company first: what a
     * manufacturer puts there is theirs to define, and a raw copy loses
     * nothing. */
    TEST_ASSERT_EQUAL_STRING(
        "59000215f7826da64fa24e988024bc5b71e0893e03e8002ac5", beacon.manufacturer);
}

/* A structure whose subtype or subtype length is not Apple's proximity pair. */
static void test_apple_data_that_is_not_a_beacon(void)
{
    uint8_t adv[sizeof(ibeacon)];

    memcpy(adv, ibeacon, sizeof(adv));
    adv[7] = 0x0C; /* the "handoff" subtype, which many Apple devices send */

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    /* Apple data that is not a beacon is manufacturer data like anyone
     * else's, and lands in the raw field rather than vanishing. */
    TEST_ASSERT_EQUAL_STRING(
        "4c000c15f7826da64fa24e988024bc5b71e0893e03e8002ac5", beacon.manufacturer);
}

/* -------------------------------------------------------------- Eddystone */

static const uint8_t eddystone_uid[] = {
    AD_FLAGS,
    0x03, 0x03, 0xAA, 0xFE,
    0x17, 0x16, 0xAA, 0xFE, 0x00,
    0xEB, /* -21 dBm at zero metres */
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x00
};

static void test_eddystone_uid(void)
{
    ble_beacon_parse(eddystone_uid, sizeof(eddystone_uid), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_EDDYSTONE_UID, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("0102030405060708090a-000000000001", beacon.id);
    /* Eddystone states the power at zero metres; the specification's own
     * conversion to one metre is 41 dB, applied on the way in so that
     * ref_power means one thing whichever format it came from. */
    TEST_ASSERT_EQUAL_INT(-21 - 41, beacon.ref_power);
    /* The 0x03 structure at the front lists the Eddystone service UUID, which
     * is collected like any other -- and the service data itself is Eddystone,
     * so it does not also land in the raw service field. */
    TEST_ASSERT_EQUAL_STRING("feaa", beacon.uuids);
    TEST_ASSERT_EQUAL_STRING("", beacon.service);
}

/* Real beacons sometimes leave the two reserved bytes off the end. */
static void test_eddystone_uid_without_the_reserved_bytes(void)
{
    uint8_t adv[sizeof(eddystone_uid) - 2];

    memcpy(adv, eddystone_uid, sizeof(adv));
    adv[7] = 0x15; /* the service data structure is two bytes shorter */

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_EDDYSTONE_UID, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("0102030405060708090a-000000000001", beacon.id);
}

static void test_eddystone_url(void)
{
    /* scheme 0x00 is "http://www.", and 0x07 inside the URL is ".com". */
    const uint8_t adv[] = {
        AD_FLAGS,
        0x0E, 0x16, 0xAA, 0xFE, 0x10,
        0xEE, /* -18 dBm at zero metres */
        0x00, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 0x07
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_EDDYSTONE_URL, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("http://www.example.com", beacon.id);
    TEST_ASSERT_EQUAL_INT(-18 - 41, beacon.ref_power);
}

/* A reserved expansion code is dropped rather than guessed at: a plausible
 * wrong URL is worse than a short one, because it resolves somewhere. */
static void test_eddystone_url_skips_reserved_codes(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x09, 0x16, 0xAA, 0xFE, 0x10, 0xEE,
        0x03, 'a', 0x0E, 'b' /* 0x0E is the first reserved code */
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_EDDYSTONE_URL, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("https://ab", beacon.id);
}

static void test_eddystone_url_with_an_unknown_scheme(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x07, 0x16, 0xAA, 0xFE, 0x10, 0xEE,
        0x09, 'a', 'b' /* only 0x00 to 0x03 are schemes */
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("", beacon.id);
}

static void test_eddystone_telemetry(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x03, 0x03, 0xAA, 0xFE,
        0x11, 0x16, 0xAA, 0xFE, 0x20,
        0x00,       /* TLM version 0 */
        0x0B, 0xB8, /* 3000 mV */
        0x15, 0x80, /* 21.5 C, 8.8 fixed point */
        0x00, 0x00, 0x0A, 0xBC,
        0x00, 0x00, 0x27, 0x10
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_TRUE(beacon.have_telemetry);
    TEST_ASSERT_EQUAL_UINT16(3000, beacon.battery_mv);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 21.5f, beacon.temperature_c);

    /* And no identity: a TLM frame carries none, so it must not claim to be a
     * beacon. That is what lets ble_scan.cpp merge one into an entry whose
     * identity came from a different advertisement without demoting it. */
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("", beacon.id);
}

/* A negative temperature, which the 8.8 fixed point encodes as two's
 * complement across both bytes. */
static void test_eddystone_telemetry_below_zero(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x11, 0x16, 0xAA, 0xFE, 0x20, 0x00,
        0x0B, 0xB8,
        0xFB, 0x80, /* -4.5 C */
        0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x01
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_TRUE(beacon.have_telemetry);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -4.5f, beacon.temperature_c);
}

/* 0x8000 is the specified "not supported" value, and -128.0 is what reading it
 * as a temperature would give -- a number a dashboard would happily plot. */
static void test_eddystone_telemetry_without_a_thermometer(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x11, 0x16, 0xAA, 0xFE, 0x20, 0x00,
        0x0B, 0xB8,
        0x80, 0x00,
        0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x01
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_TRUE(beacon.have_telemetry);
    TEST_ASSERT_EQUAL_UINT16(3000, beacon.battery_mv);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, beacon.temperature_c);
}

/* Version 1 is the encrypted variant and its fields are not these ones. */
static void test_eddystone_telemetry_of_an_unknown_version(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x11, 0x16, 0xAA, 0xFE, 0x20, 0x01,
        0x0B, 0xB8, 0x15, 0x80,
        0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x01
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_FALSE(beacon.have_telemetry);
}

/* Service data under some other UUID is not Eddystone. */
static void test_service_data_under_another_uuid(void)
{
    uint8_t adv[sizeof(eddystone_uid)];

    memcpy(adv, eddystone_uid, sizeof(adv));
    adv[9] = 0x0D; /* 0x180D, the heart rate service */
    adv[10] = 0x18;

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
}

/* ---------------------------------------------------------- plain devices */

static void test_a_named_device_is_not_a_beacon(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x09, 0x09, 'L', 'i', 'v', 'i', 'n', 'g', 'T', 'V',
        0x02, 0x0A, 0xF4 /* -12 dBm */
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("LivingTV", beacon.name);
    TEST_ASSERT_EQUAL_STRING("", beacon.id);
    TEST_ASSERT_EQUAL_INT(-12, beacon.tx_power);
    /* The whole point of the two fields: a transmit power is not a calibrated
     * one, so no distance can be derived from this. */
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_POWER_UNKNOWN, beacon.ref_power);
}

/* An advertiser may send both a short and a complete name, in either order.
 * The complete one wins whichever arrives first. */
static void test_the_complete_name_wins(void)
{
    const uint8_t short_first[] = {
        AD_FLAGS,
        0x04, 0x08, 'A', 'b', 'c',
        0x07, 0x09, 'A', 'b', 'c', 'd', 'e', 'f'
    };
    const uint8_t complete_first[] = {
        AD_FLAGS,
        0x07, 0x09, 'A', 'b', 'c', 'd', 'e', 'f',
        0x04, 0x08, 'A', 'b', 'c'
    };

    ble_beacon_parse(short_first, sizeof(short_first), &beacon);
    TEST_ASSERT_EQUAL_STRING("Abcdef", beacon.name);

    ble_beacon_parse(complete_first, sizeof(complete_first), &beacon);
    TEST_ASSERT_EQUAL_STRING("Abcdef", beacon.name);
}

/* ------------------------------------------------------------ the raw fields */

/* 0x03 is the complete list of 16-bit service UUIDs, which is where a plain
 * device says what it is. */
static void test_the_uuid_list_is_collected(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x07, 0x03, 0x0F, 0x18, 0xAA, 0xFE, 0x0D, 0x18
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("180f,feaa,180d", beacon.uuids);
}

/* 0x02 is the incomplete list, and an advertiser may send both it and the
 * complete one: the two are appended rather than one replacing the other. */
static void test_the_incomplete_uuid_list_appends(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x05, 0x02, 0x0F, 0x18, 0x0A, 0x18,
        0x05, 0x03, 0xAA, 0xFE, 0x0D, 0x18
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_STRING("180f,180a,feaa,180d", beacon.uuids);
}

/* 0x07 is the 128-bit list, and its entries are 32 hex characters rather than
 * 4 -- the length tells them apart, so they share one field. */
static void test_a_128_bit_uuid_list(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x11, 0x07,
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    /* The 16 bytes come out reversed: UUIDs travel little-endian, and this
     * test's fixture is written in wire order. */
    TEST_ASSERT_EQUAL_STRING("18171615141312110807060504030201", beacon.uuids);
}

/* A list whose length is not a whole number of UUIDs: the leftover byte is
 * dropped, because a UUID is whole or it is nothing. */
static void test_an_odd_leftover_uuid_byte_is_dropped(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x04, 0x03, 0x0F, 0x18, 0xAB
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_STRING("180f", beacon.uuids);
}

/* Company 0x0059 (Nordic), with a payload only Nordic defines. Kept as hex,
 * company first, exactly as the bytes sit on the wire. */
static void test_manufacturer_data_is_kept_as_hex(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x05, 0xFF, 0x59, 0x00, 0x02, 0x15
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("59000215", beacon.manufacturer);
}

/* Service data under a UUID that is not Eddystone's, kept the same way: UUID
 * first, then the payload, in the order the bytes sit on the wire. */
static void test_service_data_is_kept_as_hex(void)
{
    const uint8_t adv[] = {
        AD_FLAGS,
        0x07, 0x16, 0x0D, 0x18, 0x64, 0x40, 0x01, 0x00
    };

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("0d1864400100", beacon.service);
}

/* A scan response: a name and nothing else, no flags, the shape a scannable
 * device's second packet takes. It parses like any other payload, and the
 * caller merges it onto what the first packet said. */
static void test_a_scan_response_is_just_a_payload(void)
{
    const uint8_t rsp[] = {
        0x09, 0x09, 'L', 'i', 'v', 'i', 'n', 'g', 'T', 'V'
    };

    ble_beacon_parse(rsp, sizeof(rsp), &beacon);

    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("LivingTV", beacon.name);
}

/* -------------------------------------------------------- malformed input */

static void test_out_is_assigned_even_for_nothing_at_all(void)
{
    /* Not "does not crash": the caller reads every field afterwards, so a
     * parse that returns without assigning would hand back whatever the last
     * advertisement left in the struct. */
    ble_beacon_parse(ibeacon, sizeof(ibeacon), &beacon);
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_IBEACON, beacon.kind);

    ble_beacon_parse(NULL, 0, &beacon);
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    TEST_ASSERT_EQUAL_STRING("", beacon.id);
    TEST_ASSERT_EQUAL_STRING("", beacon.name);
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_POWER_UNKNOWN, beacon.ref_power);
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_POWER_UNKNOWN, beacon.tx_power);
    TEST_ASSERT_FALSE(beacon.have_telemetry);
    TEST_ASSERT_EQUAL_STRING("", beacon.uuids);
    TEST_ASSERT_EQUAL_STRING("", beacon.manufacturer);
    TEST_ASSERT_EQUAL_STRING("", beacon.service);

    ble_beacon_parse(ibeacon, 0, &beacon);
    TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
}

/* A length field that runs past the end of the payload. This is the one that
 * matters: believing it reads other people's memory. */
static void test_a_length_past_the_end_is_refused(void)
{
    const uint8_t adv[] = {AD_FLAGS, 0x1F, 0x09, 'A', 'b'};

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_STRING("", beacon.name);
}

/* Truncating a valid advertisement at every possible point must not produce a
 * beacon out of thin air, and must not read past the length it was given --
 * which the sanitizers in a debug build are watching for. */
static void test_every_truncation_of_a_valid_advertisement(void)
{
    for (size_t len = 0; len < sizeof(ibeacon); len++)
    {
        ble_beacon_parse(ibeacon, len, &beacon);
        TEST_ASSERT_EQUAL_INT(BLE_BEACON_NONE, beacon.kind);
    }

    for (size_t len = 0; len < sizeof(eddystone_uid); len++)
    {
        ble_beacon_parse(eddystone_uid, len, &beacon);

        if (beacon.kind != BLE_BEACON_NONE)
        {
            /* The frame becomes parseable before the reserved bytes arrive,
             * which is deliberate -- see the test above -- so anything from
             * there on is allowed to be a UID and nothing else is. */
            TEST_ASSERT_EQUAL_INT(BLE_BEACON_EDDYSTONE_UID, beacon.kind);
            TEST_ASSERT_EQUAL_STRING("0102030405060708090a-000000000001", beacon.id);
        }
    }
}

/* A zero length is the specified terminator for the padding at the end of a
 * 31 byte payload, and everything after it is padding rather than data. */
static void test_a_zero_length_ends_the_walk(void)
{
    uint8_t adv[31] = {AD_FLAGS, 0x00};

    /* What would be a name, if the terminator above were ignored. */
    adv[4] = 0x04;
    adv[5] = 0x09;
    adv[6] = 'A';
    adv[7] = 'b';
    adv[8] = 'c';

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_STRING("", beacon.name);
}

/* A name longer than the field it is copied into. */
static void test_an_over_long_name_truncates_and_terminates(void)
{
    uint8_t adv[3 + 2 + 29];
    size_t  i = 0;

    adv[i++] = 0x02;
    adv[i++] = 0x01;
    adv[i++] = 0x06;
    adv[i++] = 0x1E; /* 1 type + 29 characters */
    adv[i++] = 0x09;

    for (int c = 0; c < 29; c++)
        adv[i++] = (uint8_t)('a' + (c % 26));

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_EQUAL_UINT(BLE_BEACON_NAME_SIZE - 1, strlen(beacon.name));
    TEST_ASSERT_EQUAL_CHAR('\0', beacon.name[BLE_BEACON_NAME_SIZE - 1]);
}

/* ------------------------------------------------------------- the ranging */

static void test_distance_at_the_reference_power_is_one_metre(void)
{
    /* The definition of the reference power, so this is the one point on the
     * curve that is not a model but an identity. */
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, ble_beacon_distance(-59, -59));
}

static void test_distance_follows_the_path_loss_model(void)
{
    /* 20 dB below the reference is ten metres, and 20 above is a tenth. */
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 10.0f, ble_beacon_distance(-79, -59));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.1f, ble_beacon_distance(-39, -59));
}

static void test_no_reference_power_means_no_distance(void)
{
    /* Negative rather than a guess at a typical beacon: a fabricated distance
     * is indistinguishable from a measured one. */
    TEST_ASSERT_TRUE(ble_beacon_distance(-70, BLE_BEACON_POWER_UNKNOWN) < 0.0f);
    TEST_ASSERT_TRUE(ble_beacon_distance(127, -59) < 0.0f);
}

/* ------------------------------------------------------ the ESPresense output */

static void test_espresense_distance_uses_the_exponent(void)
{
    /* 27 dB below the reference with an exponent of 2.7 is ten metres, and
     * the free-space function is the same curve with 2.0. */
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 10.0f, ble_beacon_distance_exp(-86, -59, 2.7f));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, ble_beacon_distance(-79, -59),
                             ble_beacon_distance_exp(-79, -59, 2.0f));
    TEST_ASSERT_TRUE(ble_beacon_distance_exp(-70, -59, 0.0f) < 0.0f);
    TEST_ASSERT_TRUE(ble_beacon_distance_exp(-70, BLE_BEACON_POWER_UNKNOWN, 2.7f) < 0.0f);
}

static void test_espresense_id_of_an_ibeacon(void)
{
    char id[80];

    ble_beacon_parse(ibeacon, sizeof(ibeacon), &beacon);

    /* The spelling of the ESPresense firmware, so a companion sees one device
     * whether a panel or an ESPresense node heard it. */
    TEST_ASSERT_TRUE(ble_beacon_espresense_id(&beacon, id, sizeof(id)));
    TEST_ASSERT_EQUAL_STRING("iBeacon:f7826da6-4fa2-4e98-8024-bc5b71e0893e-1000-42", id);

    /* Too small a buffer is a refusal, not a truncated id that would key a
     * different device. */
    TEST_ASSERT_FALSE(ble_beacon_espresense_id(&beacon, id, 20));
}

static void test_espresense_id_of_an_eddystone_uid(void)
{
    char id[80];

    ble_beacon_parse(eddystone_uid, sizeof(eddystone_uid), &beacon);

    TEST_ASSERT_TRUE(ble_beacon_espresense_id(&beacon, id, sizeof(id)));
    TEST_ASSERT_EQUAL_INT(0, strncmp(id, "eddy:", 5));
    TEST_ASSERT_EQUAL_STRING(beacon.id, id + 5);
}

static void test_espresense_no_id_for_a_plain_device(void)
{
    char                id[80];
    static const uint8_t adv[] = {AD_FLAGS, 0x05, 0x09, 'T', 'e', 's', 't'};

    ble_beacon_parse(adv, sizeof(adv), &beacon);

    TEST_ASSERT_FALSE(ble_beacon_espresense_id(&beacon, id, sizeof(id)));
}

static void test_espresense_json_of_an_ibeacon(void)
{
    char json[256];
    char id[80];

    ble_beacon_parse(ibeacon, sizeof(ibeacon), &beacon);
    ble_beacon_espresense_id(&beacon, id, sizeof(id));

    int n = ble_beacon_espresense_json(&beacon, id, "ffb1e3b1fb6d", "", -59, json, sizeof(json));

    TEST_ASSERT_EQUAL_INT((int)strlen(json), n);
    TEST_ASSERT_EQUAL_STRING("{\"id\":\"iBeacon:f7826da6-4fa2-4e98-8024-bc5b71e0893e-1000-42\","
                             "\"mac\":\"ffb1e3b1fb6d\",\"rssi@1m\":-59,\"rssi\":-59,"
                             "\"raw\":1.00,\"distance\":1.00}",
                             json);
}

static void test_espresense_json_escapes_the_name(void)
{
    char json[256];

    ble_beacon_parse(ibeacon, sizeof(ibeacon), &beacon);

    int n = ble_beacon_espresense_json(&beacon, "iBeacon:x", "aabbccddeeff", "a\"b\\c", -59,
                                       json, sizeof(json));

    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(json, "\"name\":\"a\\\"b\\\\c\""));
}

static void test_espresense_json_refuses_what_does_not_fit(void)
{
    char json[40];

    ble_beacon_parse(ibeacon, sizeof(ibeacon), &beacon);

    TEST_ASSERT_EQUAL_INT(-1, ble_beacon_espresense_json(&beacon, "iBeacon:x", "aabbccddeeff",
                                                         "a name", -70, json, sizeof(json)));

    /* No reference power, no distance, no report. */
    beacon.ref_power = BLE_BEACON_POWER_UNKNOWN;
    char big[256];
    TEST_ASSERT_EQUAL_INT(-1, ble_beacon_espresense_json(&beacon, "iBeacon:x", "aabbccddeeff",
                                                         "", -70, big, sizeof(big)));
}

static void test_kind_names_are_all_present(void)
{
    for (int i = 0; i < BLE_BEACON_KIND_COUNT; i++)
    {
        const char *name = ble_beacon_kind_name((enum ble_beacon_kind_e)i);

        TEST_ASSERT_NOT_NULL(name);
        TEST_ASSERT_TRUE(name[0] != '\0');
    }

    /* These strings are published as a topic value, so they are part of the
     * interface and not just a log line. */
    TEST_ASSERT_EQUAL_STRING("device", ble_beacon_kind_name(BLE_BEACON_NONE));
    TEST_ASSERT_EQUAL_STRING("iBeacon", ble_beacon_kind_name(BLE_BEACON_IBEACON));
    TEST_ASSERT_EQUAL_STRING("Eddystone-UID", ble_beacon_kind_name(BLE_BEACON_EDDYSTONE_UID));
    TEST_ASSERT_EQUAL_STRING("Eddystone-URL", ble_beacon_kind_name(BLE_BEACON_EDDYSTONE_URL));

    /* Out of range names the fallback rather than reading past the table. */
    TEST_ASSERT_EQUAL_STRING("device", ble_beacon_kind_name((enum ble_beacon_kind_e)99));
}

/* ------------------------------------------------- the panel's own label */

static void test_label_is_the_name_when_there_is_one(void)
{
    struct ble_beacon_s b = {};
    char label[BLE_BEACON_LABEL_SIZE];

    b.kind = BLE_BEACON_IBEACON;
    strcpy(b.id, "f7826da6-4fa2-4e98-8024-bc5b71e0893e-100-2");
    strcpy(b.name, "Keys");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("Keys", label);

    /* Bytes the fonts have no glyph for: a name in UTF-8, a control code. */
    strcpy(b.name, "K\xc3\xbc" "che\x07" "1");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("K??che?1", label);
}

static void test_label_of_a_beacon_without_a_name(void)
{
    struct ble_beacon_s b = {};
    char label[BLE_BEACON_LABEL_SIZE];

    /* The UUID is the site's; major and minor are the tag. */
    b.kind = BLE_BEACON_IBEACON;
    strcpy(b.id, "f7826da6-4fa2-4e98-8024-bc5b71e0893e-100-2");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("f7826da6 100/2", label);

    strcpy(b.id, "f7826da6-4fa2-4e98-8024-bc5b71e0893e-65535-65535");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("f7826da6 65535/65535", label);

    /* An id that is not what the parser writes is shown as it is. */
    strcpy(b.id, "odd");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("odd", label);

    b.kind = BLE_BEACON_EDDYSTONE_UID;
    strcpy(b.id, "00112233445566778899-aabbccddeeff");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("aabbccddeeff", label);

    b.kind = BLE_BEACON_EDDYSTONE_URL;
    strcpy(b.id, "https://example.com/");
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("https://example.com/", label);

    /* A beacon whose id never arrived falls back to the address. */
    b.id[0] = '\0';
    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("a4:c1:38:11:22:33", label);
}

static void test_label_of_a_plain_device_is_its_address(void)
{
    struct ble_beacon_s b = {};
    char label[BLE_BEACON_LABEL_SIZE];

    ble_beacon_label(&b, "a4c138112233", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("a4:c1:38:11:22:33", label);

    ble_beacon_label(&b, "short", label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("short", label);

    ble_beacon_label(&b, NULL, label, sizeof(label));
    TEST_ASSERT_EQUAL_STRING("", label);
}

static void test_label_truncates_and_terminates(void)
{
    struct ble_beacon_s b = {};
    char label[12];

    b.kind = BLE_BEACON_EDDYSTONE_URL;
    strcpy(b.id, "https://example.com/a/long/path/to/somewhere");
    memset(label, 'x', sizeof(label));
    ble_beacon_label(&b, NULL, label, 8);
    TEST_ASSERT_EQUAL_STRING("https:/", label);
    TEST_ASSERT_EQUAL('x', label[8]);

    ble_beacon_label(&b, NULL, label, 0);
    TEST_ASSERT_EQUAL_STRING("https:/", label);
}

void test_ble_beacon_run(void)
{
    RUN_TEST(test_ibeacon);
    RUN_TEST(test_ibeacon_longest_identity_fits);
    RUN_TEST(test_manufacturer_data_from_another_company);
    RUN_TEST(test_apple_data_that_is_not_a_beacon);
    RUN_TEST(test_eddystone_uid);
    RUN_TEST(test_eddystone_uid_without_the_reserved_bytes);
    RUN_TEST(test_eddystone_url);
    RUN_TEST(test_eddystone_url_skips_reserved_codes);
    RUN_TEST(test_eddystone_url_with_an_unknown_scheme);
    RUN_TEST(test_eddystone_telemetry);
    RUN_TEST(test_eddystone_telemetry_below_zero);
    RUN_TEST(test_eddystone_telemetry_without_a_thermometer);
    RUN_TEST(test_eddystone_telemetry_of_an_unknown_version);
    RUN_TEST(test_service_data_under_another_uuid);
    RUN_TEST(test_a_named_device_is_not_a_beacon);
    RUN_TEST(test_the_complete_name_wins);
    RUN_TEST(test_the_uuid_list_is_collected);
    RUN_TEST(test_the_incomplete_uuid_list_appends);
    RUN_TEST(test_a_128_bit_uuid_list);
    RUN_TEST(test_an_odd_leftover_uuid_byte_is_dropped);
    RUN_TEST(test_manufacturer_data_is_kept_as_hex);
    RUN_TEST(test_service_data_is_kept_as_hex);
    RUN_TEST(test_a_scan_response_is_just_a_payload);
    RUN_TEST(test_out_is_assigned_even_for_nothing_at_all);
    RUN_TEST(test_a_length_past_the_end_is_refused);
    RUN_TEST(test_every_truncation_of_a_valid_advertisement);
    RUN_TEST(test_a_zero_length_ends_the_walk);
    RUN_TEST(test_an_over_long_name_truncates_and_terminates);
    RUN_TEST(test_distance_at_the_reference_power_is_one_metre);
    RUN_TEST(test_distance_follows_the_path_loss_model);
    RUN_TEST(test_no_reference_power_means_no_distance);
    RUN_TEST(test_espresense_distance_uses_the_exponent);
    RUN_TEST(test_espresense_id_of_an_ibeacon);
    RUN_TEST(test_espresense_id_of_an_eddystone_uid);
    RUN_TEST(test_espresense_no_id_for_a_plain_device);
    RUN_TEST(test_espresense_json_of_an_ibeacon);
    RUN_TEST(test_espresense_json_escapes_the_name);
    RUN_TEST(test_espresense_json_refuses_what_does_not_fit);
    RUN_TEST(test_kind_names_are_all_present);
    RUN_TEST(test_label_is_the_name_when_there_is_one);
    RUN_TEST(test_label_of_a_beacon_without_a_name);
    RUN_TEST(test_label_of_a_plain_device_is_its_address);
    RUN_TEST(test_label_truncates_and_terminates);
}
