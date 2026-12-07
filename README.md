# OhEzTouch

![ArduiTouch](doc/img/arduitouch_main.jpeg)

OhEzTouch is an always-on touch control panel for home automation systems
driven by [openHAB](https://www.openhab.org/). The panel runs on an ESP32.
It builds its touch buttons and graphics dynamically from an openHAB sitemap
on the server. A separate build shows a [Home Assistant](https://www.home-assistant.io/)
dashboard instead (see [doc/homeassistant.md](doc/homeassistant.md)).

## Features

- Dynamic user interface from an openHAB sitemap, or in a Home Assistant
  build from a Lovelace dashboard
- Item states pushed by openHAB as they change, with polling as the fallback
- Doorbell and camera snapshots: an Image item's picture on a tap, and on its
  own from any page when the bell rings
- Clock screen when idle: the time and three items of your choice, in your
  own day and night colours, faded in and out through black
- Four themes: Material, LCARS, JARVIS, Classic
- Landscape or portrait mounting, in every theme
- Touchscreen calibration on the panel, with the correction drawn before it is kept
- Web interface and REST API for configuration
- MQTT client: status, sensors, remote configuration, sounds, Home Assistant discovery
- Bluetooth LE beacon scanner (iBeacon, Eddystone)
- BME280 temperature, humidity and pressure sensor support
- DS18B20 temperature sensors on a 1-Wire bus
- Relay and LED outputs on supported boards
- Firmware updates over the air, single device or fleet, or from Home Assistant
- Desktop simulator for development without hardware

## Themes

The main screen in each of the four themes:

| Material | LCARS |
| --- | --- |
| ![Material theme](doc/img/main_material.png) | ![LCARS theme](doc/img/main_lcars.png) |
| **JARVIS** | **Classic** |
| ![JARVIS theme](doc/img/main_jarvis.png) | ![Classic theme](doc/img/main_classic.png) |

Every theme also draws upright, for a panel mounted vertically
(`Orientation: portrait`, see [doc/configuration.md](doc/configuration.md)):

| Material | LCARS | JARVIS | Classic |
| --- | --- | --- | --- |
| ![Material, portrait](doc/img/main_portrait_material.png) | ![LCARS, portrait](doc/img/main_portrait_lcars.png) | ![JARVIS, portrait](doc/img/main_portrait_jarvis.png) | ![Classic, portrait](doc/img/main_portrait_classic.png) |

## Supported hardware

| Board | Document |
| --- | --- |
| ArduiTouch 2.4 inch | [doc/hardware/arduitouch.md](doc/hardware/arduitouch.md) |
| ArduiTouch 2.8 inch | [doc/hardware/arduitouch28.md](doc/hardware/arduitouch28.md) |
| Lanbon L8 | [doc/hardware/lanbon.md](doc/hardware/lanbon.md) |
| Cheap Yellow Display (ESP32-2432S028R) | [doc/hardware/cyd.md](doc/hardware/cyd.md) |

The user interface also runs on a Linux desktop. See
[doc/simulator.md](doc/simulator.md).

## Quick start

```bash
# 1. Install ESP-IDF v6.1.1
mkdir -p ~/esp
git -C ~/esp clone -b v6.1.1 --depth 1 --recursive https://github.com/espressif/esp-idf.git
~/esp/esp-idf/install.sh esp32
. ~/esp/esp-idf/export.sh

# 2. Get the code
git clone --recurse-submodules https://github.com/c5n/oh-ez-touch.git
cd oh-ez-touch

# 3. Build (example: ArduiTouch 2.4 inch)
idf.py -B build/arduitouch -DSDKCONFIG=build/arduitouch/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32;sdkconfig.defaults.arduitouch" \
       set-target esp32
idf.py -B build/arduitouch build

# 4. Flash
idf.py -B build/arduitouch -p /dev/ttyUSB0 flash
```

For the details, see [doc/building.md](doc/building.md).

A new device opens an access point and shows its name and address on the
screen. Connect, enter your WLAN credentials, and select your openHAB server.
See [doc/configuration.md](doc/configuration.md). For a Home Assistant build,
enter the server, an access token and the dashboard instead; see
[doc/homeassistant.md](doc/homeassistant.md).

## Documentation

| Document | Contents |
| --- | --- |
| [doc/building.md](doc/building.md) | Toolchain, build and flash instructions |
| [doc/configuration.md](doc/configuration.md) | WLAN setup, settings, web interface, REST API |
| [doc/sitemap.md](doc/sitemap.md) | Supported sitemap elements and examples |
| [doc/openHAB/](doc/openHAB/README.md) | A demo openHAB setup that shows every feature, with pictures |
| [doc/homeassistant.md](doc/homeassistant.md) | The Home Assistant build: setup, dashboard to tiles, limits |
| [doc/mqtt.md](doc/mqtt.md) | MQTT topics, remote configuration, sounds, relays and LEDs, Home Assistant discovery |
| [doc/ble.md](doc/ble.md) | Bluetooth LE beacon scanner |
| [doc/notify-presence.md](doc/notify-presence.md) | Home Assistant build: messages on the panel, activity, known beacons, display wake |
| [doc/update.md](doc/update.md) | Over-the-air updates, fleet rollout, updates from Home Assistant, recovery firmware |
| [doc/simulator.md](doc/simulator.md) | The desktop simulator |
| [doc/devmgr.md](doc/devmgr.md) | The web-based fleet manager |
| [doc/mqttviz.md](doc/mqttviz.md) | The MQTT visualizer: mesh, topology, and the house in 3D from SweetHome3D |
| [doc/architecture.md](doc/architecture.md) | System architecture and performance analysis |
| [doc/testing.md](doc/testing.md) | Unit tests and test fixtures |
| [doc/test-interface.md](doc/test-interface.md) | The simulator's script control interface |
| [doc/openhab-fixtures.md](doc/openhab-fixtures.md) | Test sitemaps for a real openHAB server |
| [doc/beeper.md](doc/beeper.md) | The sound engines and chime tables |
| [doc/fonts.md](doc/fonts.md) | UI fonts and how to regenerate them |
| [doc/icon-set.md](doc/icon-set.md) | The openHAB icon set |
| [doc/todo.md](doc/todo.md) | The ToDo list |

## Contributing

The project is still under development, but it is already very usable.

Comments, suggestions and code are welcome. The open tasks are in
[doc/todo.md](doc/todo.md).

Contact: c5n AT posteo DOT de

## License

[GNU General Public License v3.0](LICENSE.md)

## Credits

This project was created using these projects and libraries. Thank you to all
of them:

- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/)
- [LVGL](https://lvgl.io/)
- [ArduinoJson](https://arduinojson.org/)
- [LodePNG](https://lodev.org/lodepng/)
- [TJpgDec](https://elm-chan.org/fsw/tjpgd/) by ChaN
- Embedded fonts: [Barlow, Barlow Condensed and Rajdhani](https://fonts.google.com/);
  LCARS font [LCARS GTJ3 by GTJLCARS.de](https://www.gtjlcars.de)
  (SIL OFL 1.1)

No longer used, but this project was built on them for a long time:

- [PlatformIO](https://platformio.org/)
- [AutoConnect](https://github.com/Hieromon/AutoConnect) (origin of the OTA
  update handler)
- [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI)
- [Uptime Library](https://github.com/YiannisBourkelis/Uptime-Library)
- [Adafruit BME280 Library](https://github.com/adafruit/Adafruit_BME280_Library)
