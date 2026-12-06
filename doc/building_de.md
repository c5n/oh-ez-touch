# Bauen und Flashen

Dieses Projekt wird mit [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32/) gebaut.
Dieselbe Toolchain erstellt die Firmware und den Desktop-Simulator.

Es sind nur Anleitungen für Linux verfügbar.

## Voraussetzungen

Installieren Sie ESP-IDF **v6.1.1**. Die Version ist fest vorgegeben. Das vom
Simulator verwendete Ziel `linux` ist eine Vorschaufunktion. Ein Upgrade von
IDF muss überprüft werden.

```bash
mkdir -p ~/esp
git -C ~/esp clone -b v6.1.1 --depth 1 --recursive https://github.com/espressif/esp-idf.git
~/esp/esp-idf/install.sh esp32
```

Führen Sie `. ~/esp/esp-idf/export.sh` einmal pro Shell aus. Dadurch wird
`idf.py` in den PATH aufgenommen.

Installieren Sie auf Debian-/Ubuntu-basierten Distributionen zusätzlich:

```bash
sudo apt install libsdl2-dev libbsd-dev pkg-config ninja-build
```

`libsdl2-dev` stellt das Fenster des Simulators bereit. `libbsd-dev` ist
unverzichtbar. IDFs `components/linux/linux_include/string.h` bindet
`<bsd/string.h>` ein. Ohne `libbsd-dev` schlägt die Kompilierung jeder
Übersetzungseinheit des Simulators fehl; IDFs CMake gibt dazu lediglich eine
Warnung aus.

## Quellcode beziehen

Das Projekt enthält zwei Bibliotheken als Submodule. Klonen Sie rekursiv:

```bash
git clone --recurse-submodules https://github.com/c5n/oh-ez-touch.git
```

Führen Sie in einer vorhandenen Arbeitskopie `git submodule update --init --recursive` aus.

Um den Projektordner später zu aktualisieren, führen Sie `git pull --recurse-submodules` aus.

## Konfiguration vor dem Build

Die Datei `data/config.json` enthält die Standardwerte für Hostname, NTP,
Erscheinungsbild, Hintergrundbeleuchtung, Signalgeber und den openHAB-Server.
Ein neues Gerät startet mit diesen Werten. Jeder Wert kann später über die
Weboberfläche oder am Bedienfeld geändert werden. `idf.py flash` schreibt die
Datei zusammen mit der Firmware in das Geräte-Dateisystem.

Die eingebauten Standardwerte gelten für alle Werte, die in der Datei nicht
erwähnt werden. Eine teilweise ausgefüllte `config.json` ist gültig. Fehlt
die Datei, bleibt die Konfiguration vollständig und funktionsfähig. Die
Standardwerte stehen in `main/config/config_fields.cpp`. Dort hat jede
Einstellung einen Wertebereich. Werte außerhalb dieses Bereichs werden
begrenzt. Ein Hostname mit `/` oder `:` wird abgelehnt und der Standardwert
beibehalten.

WLAN-Zugangsdaten stehen nicht in dieser Datei. Sie werden im NVS des ESP32
gespeichert. NVS bleibt bei einem OTA-Update und beim erneuten Flashen des
Dateisystems erhalten. Von Firmware vor Version 0.90 gespeicherte Zugangsdaten
(AutoConnect) werden beim ersten Start migriert.

Ein Gerät ohne Zugangsdaten öffnet einen Access Point mit seinem Hostnamen.
Auf dem Bildschirm werden der Name und die Adresse angezeigt. Siehe
[Konfiguration](configuration_de.md#wlan-einrichten).

Der eingebaute Icon-Satz ist eine generierte Datei, `main/icons/icon_set_data.h`.
Sie ist nicht im Repository. Führen Sie `tools/build_icon_set.py` einmal pro
Arbeitskopie aus, und erneut, wenn das Bootprotokoll weniger als 576 Byte pro
Icon anzeigt. Siehe [Icon-Satz](icon-set_de.md).

## Bauen

Für jedes Board wird ein eigener Build erstellt. Eine Defaults-Datei wählt das
Board aus. Anhand des Build-Verzeichnisses lässt sich der Build später
identifizieren, auch mit dem Update-Tool.

| Board | Defaults-Datei | Build-Verzeichnis |
| --- | --- | --- |
| [ArduiTouch 2.4"](hardware/arduitouch_de.md) | `sdkconfig.defaults.arduitouch` | `build/arduitouch` |
| [ArduiTouch 2.8"](hardware/arduitouch28_de.md) | `sdkconfig.defaults.arduitouch28` | `build/arduitouch28` |
| [Lanbon L8](hardware/lanbon_de.md) | `sdkconfig.defaults.lanbon` | `build/lanbon` |
| [Cheap Yellow Display](hardware/cyd_de.md) | `sdkconfig.defaults.cyd` | `build/cyd` |
| ArduiTouch 2.4" mit JTAG-Pins | `sdkconfig.defaults.arduitouch_jtag` | `build/arduitouch_jtag` |

Beispiel für das ArduiTouch 2.4":

```bash
cd oh-ez-touch
. ~/esp/esp-idf/export.sh

idf.py -B build/arduitouch -DSDKCONFIG=build/arduitouch/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32;sdkconfig.defaults.arduitouch" \
       set-target esp32
idf.py -B build/arduitouch build
```

Für ein ArduiTouch 2.4" mit angeschlossenem esp-prog verwenden Sie die
JTAG-Defaults und ein eigenes Build-Verzeichnis. Geflasht wird über den
UART-Adapter des Targets (meist `/dev/ttyUSB0`); die JTAG-Schnittstelle ersetzt
diesen seriellen Port nicht:

```bash
idf.py -B build/arduitouch_jtag -DSDKCONFIG=build/arduitouch_jtag/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32;sdkconfig.defaults.arduitouch_jtag" \
       set-target esp32
idf.py -B build/arduitouch_jtag build
idf.py -B build/arduitouch_jtag -p /dev/ttyUSB0 flash monitor
```

Dieser Build verlegt Touch-CS und Hintergrundbeleuchtung von den GPIOs 12–15,
die JTAG benötigt. Falls dieses Build-Verzeichnis bereits ohne JTAG-Defaults
konfiguriert wurde, löschen Sie `build/arduitouch_jtag/sdkconfig` und führen
`set-target esp32` erneut aus; Defaults werden nur in eine neue `sdkconfig`
übernommen.

Ohne eine Board-Defaults-Datei gilt der Kconfig-Standardwert: ArduiTouch
2.4".

`-DSDKCONFIG` ist erforderlich, wenn Sie mehr als ein Ziel bauen. Ohne diese
Angabe schreibt `idf.py` die generierte `sdkconfig` in das Projektverzeichnis.
Die Builds würden sich gegenseitig die Datei überschreiben. Liegt die Datei
im Build-Verzeichnis, identifiziert `-B` allein einen Build.

Eine Defaults-Datei liefert nur die Ausgangswerte für eine **neue**
`sdkconfig`. Löschen Sie nach einer Änderung an einer Defaults-Datei, auch
nach einem Pull mit einer solchen Änderung, die `sdkconfig` des Builds (oder
das gesamte Build-Verzeichnis) und führen Sie `set-target` erneut aus. Das
gilt auch für die Heap-Einstellungen in `sdkconfig.defaults.esp32`: Ein
Build-Verzeichnis, das vorher konfiguriert wurde, behält die alten Task-Stacks
und WLAN-Puffer.

Ein Build-Verzeichnis speichert den absoluten Pfad des Projekts. Nachdem Sie
den Checkout verschoben oder umbenannt haben, lehnt `idf.py` die alten
Build-Verzeichnisse mit „configured for project ... not ...“ ab. Führen Sie
`idf.py -B <Verzeichnis> fullclean` aus und konfigurieren Sie den Build mit
`set-target` neu. Sichern Sie vorher die `sdkconfig` des Builds, wenn sie
Einstellungen enthält, die nicht in den Defaults-Dateien stehen:
`fullclean` löscht sie. Unter ESP-IDF v6 löscht `fullclean` außerdem das
Verzeichnis `managed_components/` des Projekts. Die nächste Konfiguration
eines beliebigen Builds lädt die Komponenten erneut, in den Versionen aus
`dependencies.lock`.

Mit `idf.py -B build/arduitouch menuconfig` erhalten Sie Zugriff auf alle
weiteren Einstellungen: die Board-Auswahl, die Signalgeber-Engine, die
JTAG-Pin-Neuzuordnung und die Debug-Ausgabe der einzelnen Module unter
**OhEzTouch**.

Um alle Boards auf einmal zu bauen, verwenden Sie `tools/build_release.py`.
Siehe [Update-Tool](update_de.md#release-builds).

### Builds für Home Assistant

Ein Build enthält genau einen Server-Connector: openHAB oder Home Assistant.
Der Connector ist eine Build-Option (`CONFIG_OHEZ_CONNECTOR`), keine
Einstellung. Ohne weitere Angaben entsteht ein openHAB-Build.

Für einen Home-Assistant-Build hängen Sie `sdkconfig.defaults.homeassistant`
hinter die Defaults-Datei des Boards. Verwenden Sie ein eigenes
Build-Verzeichnis mit dem Namen des Boards und der Endung `_ha`:

```bash
idf.py -B build/arduitouch_ha -DSDKCONFIG=build/arduitouch_ha/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32;sdkconfig.defaults.arduitouch;sdkconfig.defaults.homeassistant" \
       set-target esp32
idf.py -B build/arduitouch_ha build
```

Für die anderen Boards gilt dasselbe: `build/arduitouch28_ha`,
`build/lanbon_ha` und `build/cyd_ha`. Der Home-Assistant-Build des Simulators
ist `build/linux_ha` mit
`-DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.linux;sdkconfig.defaults.homeassistant"`.

Ein Home-Assistant-Build meldet seinen Target-Namen mit der Endung `-HA`,
zum Beispiel `ArduiTouch-HA`. `tools/batchupdate.py` und der Gerätemanager
vergleichen diesen Namen vor einem Update. Sie spielen kein
Home-Assistant-Image auf ein Panel, das openHAB verwendet, und umgekehrt.

Wie Home Assistant für das Panel eingerichtet wird, steht unter
[Home Assistant](homeassistant_de.md). Der Connector wurde im Simulator und
auf einem ArduiTouch-2.4"-Panel gegen Home Assistant 2026.11.1 getestet (siehe
[Ressourcen auf dem Panel](homeassistant_de.md#ressourcen-auf-dem-panel)).
`tools/build_release.py` baut `arduitouch_ha` wie die openHAB-Targets. Die
anderen `_ha`-Targets liefen noch auf keinem Panel; es baut sie nur, wenn `-t`
sie nennt.

### Builds mit MQTT über TLS

Ein Standard-Build hat keinen TLS-Transport für MQTT. Fügen Sie dafür
`sdkconfig.defaults.mqtt_tls` als letzte Defaults-Datei hinzu. Sie muss die
letzte sein, weil sie zwei Werte ändert, die die Dateien davor setzen.
Verwenden Sie ein eigenes Build-Verzeichnis:

```bash
idf.py -B build/arduitouch_tls -DSDKCONFIG=build/arduitouch_tls/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32;sdkconfig.defaults.arduitouch;sdkconfig.defaults.mqtt_tls" \
       set-target esp32
idf.py -B build/arduitouch_tls build
```

Bei einem Home-Assistant-Build steht `sdkconfig.defaults.homeassistant` vor
`sdkconfig.defaults.mqtt_tls`. Für den Simulator ersetzt
`sdkconfig.defaults.linux` die beiden Board-Dateien.

Die Datei bewirkt drei Dinge:

- Sie schaltet den TLS-Transport von esp-mqtt ein
  (`CONFIG_MQTT_TRANSPORT_SSL`). Dadurch kommen die beiden TLS-Einstellungen
  und `/api/mqtt_ca` hinzu. Siehe [TLS](mqtt_de.md#tls).
- Sie vergrößert den Stack des MQTT-Tasks von 3584 auf 6144 Byte, weil der
  TLS-Handshake auf diesem Task läuft.
- Sie lässt mbedTLS seine Record-Puffer nur anlegen, solange ein Record darin
  liegt (`CONFIG_MBEDTLS_DYNAMIC_BUFFER`). Ohne diese Option hält eine
  TLS-Verbindung 20 KB Heap, solange sie besteht.

Das ArduiTouch-Image wächst um 7,3 KB, von 1847440 auf 1854784 Byte. Der
größte Teil von mbedTLS steckt schon in einem Standard-Build, weil der
WLAN-Treiber ihn braucht.

Der Target-Name ändert sich nicht. `tools/build_release.py` baut diese
Variante nicht. Getestet ist der Build nur im Simulator: Weder der Heap
während eines Handshakes noch der Stack des MQTT-Tasks wurden auf einem Panel
gemessen.

## Flashen

Ein Befehl lädt den Bootloader, die Partitionstabelle, die Firmware und das aus
`data/` erstellte Dateisystem-Image hoch:

```bash
idf.py -B build/arduitouch -p /dev/ttyUSB0 flash monitor
```

`flash` setzt auch die OTA-Daten zurück, und das Panel startet die neue
Firmware. `idf.py app-flash` und `esptool.py write-flash 0x10000` schreiben
nur die Firmware, in die erste App-Partition (`app0`). Nach einem
OTA-Update startet das Panel die zweite (`app1`) und ignoriert, was in
`app0` geschrieben wurde. Das Boot-Log zeigt dann den alten Build. Löschen
Sie vor einem solchen Flashen einmal die OTA-Daten:
`idf.py -B build/arduitouch -p /dev/ttyUSB0 erase-otadata`.

`flash` schreibt auch das Dateisystem-Image. Es ersetzt die `config.json`
des Panels durch die Standarddatei aus `data/`. Um ein konfiguriertes Panel
zu aktualisieren und seine Konfiguration zu behalten, schreiben Sie nur die
OTA-Daten und die Firmware. Das Panel startet dann in jedem Fall `app0`;
NVS und Dateisystem bleiben unverändert:

```bash
esptool.py -p /dev/ttyUSB0 write-flash \
    0xe000 build/arduitouch/ota_data_initial.bin \
    0x10000 build/arduitouch/oh-ez-touch.bin
```

Die ArduiTouch-Boards haben keinen USB-Anschluss. Sie benötigen einen
UART-Adapter. Siehe [ArduiTouch 2.4 Zoll](hardware/arduitouch_de.md#flashen-mit-einem-uart-adapter).

## Simulator

Die Benutzeroberfläche kann auch ohne Hardware auf dem Entwicklungsrechner
ausgeführt werden. Siehe [Simulator](simulator_de.md).

## Schriftarten

Die LVGL-Schriftquellen werden generiert und eingecheckt. Für einen normalen
Build sind keine Werkzeuge für Schriftarten erforderlich. Siehe
[Schriftarten](fonts_de.md) zur erneuten Generierung.
