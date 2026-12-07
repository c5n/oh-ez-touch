/**
 * @file esp32/port_onewire.c
 *
 * See port_onewire.h. The bus is one GPIO, bit-banged.
 *
 * The times are the standard-speed ones of Maxim's application note 126. A
 * slot is 70 microseconds and is run with interrupts masked on this core: an
 * interrupt in the middle of one moves the sample point out of the 15
 * microseconds the slave holds a bit for. Between two slots they are let
 * through, since the bus allows any pause there, so the longest stretch
 * without interrupts is one slot. A reset's 480 microseconds of low are not
 * masked either; only the wait for the presence pulse is.
 *
 * Not the RMT peripheral, which espressif/onewire_bus uses: this is 150 bits
 * every minute or so, on a pin somebody picked in the settings.
 */
#include "port_onewire.h"

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"

static int onewire_pin = -1;
static portMUX_TYPE onewire_mux = portMUX_INITIALIZER_UNLOCKED;

bool port_onewire_init(int gpio)
{
    /* 0 is the setting's "not chosen", and a strapping pin besides; 1 and 3
     * are the serial console; 6 to 11 are the flash; 34 and up cannot drive. */
    if (gpio < 2 || gpio == 3 || (gpio >= 6 && gpio <= 11) || gpio > 33
        || !GPIO_IS_VALID_OUTPUT_GPIO(gpio))
        return false;

    gpio_config_t pin = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    /* Released before it becomes an output, so the bus sees no low. */
    if (gpio_set_level((gpio_num_t)gpio, 1) != ESP_OK || gpio_config(&pin) != ESP_OK)
        return false;

    gpio_set_level((gpio_num_t)gpio, 1);
    onewire_pin = gpio;

    return true;
}

bool port_onewire_reset(void)
{
    if (onewire_pin < 0)
        return false;

    gpio_num_t pin = (gpio_num_t)onewire_pin;

    gpio_set_level(pin, 0);
    esp_rom_delay_us(480);

    portENTER_CRITICAL(&onewire_mux);
    gpio_set_level(pin, 1);
    esp_rom_delay_us(70);
    bool present = (gpio_get_level(pin) == 0);
    portEXIT_CRITICAL(&onewire_mux);

    esp_rom_delay_us(410);

    return present;
}

void port_onewire_write_bit(bool bit)
{
    if (onewire_pin < 0)
        return;

    gpio_num_t pin = (gpio_num_t)onewire_pin;

    portENTER_CRITICAL(&onewire_mux);
    gpio_set_level(pin, 0);
    esp_rom_delay_us(bit ? 6 : 60);
    gpio_set_level(pin, 1);
    esp_rom_delay_us(bit ? 64 : 10);
    portEXIT_CRITICAL(&onewire_mux);
}

bool port_onewire_read_bit(void)
{
    if (onewire_pin < 0)
        return true;

    gpio_num_t pin = (gpio_num_t)onewire_pin;

    portENTER_CRITICAL(&onewire_mux);
    gpio_set_level(pin, 0);
    esp_rom_delay_us(3);
    gpio_set_level(pin, 1);
    esp_rom_delay_us(10);
    bool bit = (gpio_get_level(pin) != 0);
    esp_rom_delay_us(53);
    portEXIT_CRITICAL(&onewire_mux);

    return bit;
}

void port_onewire_sim_set(struct port_onewire_sim_s *devices, unsigned count)
{
    (void)devices;
    (void)count;
}
