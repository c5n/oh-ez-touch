# MQTT

Der Client veröffentlicht, was das Bedienfeld über sich selbst weiß. Er abonniert:

- ein Wildcard-Topic, über das jede Einstellung geschrieben werden kann,
- ein Topic, das einen Klang abspielt,
- auf einem Board, das über sie verfügt, Topics zur Steuerung der Relais und LEDs,
- und bei eingeschalteter Home-Assistant-Discovery den Installationsbefehl und die Release-Ankündigung des Firmware-Updates. Siehe [Home-Assistant-Discovery](#home-assistant-discovery).
- In einem Home-Assistant-Build die Nachricht für die Anzeige, ihren Löschbefehl und das Wecken der Anzeige. Siehe [Nachrichten und Anwesenheit](notify-presence_de.md).

MQTT ist standardmäßig deaktiviert. Die Einstellungen befinden sich auf der `MQTT`-Seite des Einstellungsbildschirms und in der Weboberfläche.

Jedes Topic beginnt mit `<base topic>/<hostname>`. Mit den Standardwerten ist das `oheztouch/oheztouch-new`. Der Hostname ist Teil des Präfixes, damit ein zweites neues Bedienfeld nicht über das erste veröffentlicht.

> **WARNUNG:** Die MQTT-Schnittstelle ist nicht authentifiziert. Dasselbe gilt für die Weboberfläche. Verwenden Sie beide nur in vertrauenswürdigen Netzwerken.

## TLS

Ein Standard-Build verbindet sich über unverschlüsseltes TCP mit dem Broker. Ein Build mit `sdkconfig.defaults.mqtt_tls` kann sich über TLS verbinden. Siehe [Builds mit MQTT über TLS](building_de.md#builds-mit-mqtt-über-tls). Ein solcher Build hat zwei weitere Einstellungen im Abschnitt `MQTT Broker`:

| Einstellung | Name | Standard | Bedeutung |
| --- | --- | --- | --- |
| TLS verwenden | `mqtt_tls` | aus | Über TLS verbinden. Stellen Sie auch den Port auf den TLS-Port des Brokers, meist 8883. |
| Zertifikat des Brokers prüfen | `mqtt_tls_verify` | ein | Das Zertifikat des Brokers gegen das auf dem Panel gespeicherte CA-Zertifikat prüfen und den Namen darin gegen die Einstellung `Host`. |

Mit eingeschaltetem **Zertifikat des Brokers prüfen** braucht das Panel das CA-Zertifikat, mit dem das Zertifikat des Brokers signiert ist, oder ein selbstsigniertes Broker-Zertifikat selbst. Senden Sie es als PEM-Text an das Panel:

```bash
curl --data-binary @ca.pem http://<panel>/api/mqtt_ca
```

Die Antwort ist `{"stored":true,"bytes":<n>}`. Das Panel speichert die Datei als `mqtt_ca.pem` neben `config.json` und verbindet sich damit neu. Sie darf höchstens 4096 Byte groß sein. `GET /api/mqtt_ca` meldet, ob ein Zertifikat gespeichert ist. Ein `POST` mit leerem Body entfernt es. Das Zertifikat gehört nicht zu den Einstellungen: Ein Firmware-Update behält es, und das Webformular zeigt es nicht an.

- Ohne gespeichertes Zertifikat verbindet sich das Panel nicht. Die serielle Konsole meldet `no certificate stored as mqtt_ca.pem`.
- Die Einstellung `Host` muss ein Name oder eine Adresse sein, die im Zertifikat des Brokers steht. Ein Zertifikat für `mosquitto.lan` passt nicht zur IP-Adresse des Brokers.
- Ist **Zertifikat des Brokers prüfen** ausgeschaltet, ist die Verbindung verschlüsselt, aber das Panel akzeptiert jedes Zertifikat. Wer die Verbindung umleiten kann, kann alles lesen und ändern, auch das Broker-Passwort.

> **WARNUNG:** `POST /api/mqtt_ca` ist so offen wie die übrige Weboberfläche. Jeder im Netzwerk kann das Zertifikat ersetzen.

Ein TLS-Handshake braucht viel mehr Heap als die unverschlüsselte Verbindung, und er läuft nach jedem Verbindungsverlust erneut. Getestet ist das nur im Simulator. Auf einem Panel mit wenig freiem Heap kann der Handshake scheitern; die serielle Konsole zeigt dann `transport error`.

## Veröffentlichte Topics

| Topic | Veröffentlichungszeitpunkt | Wert |
| --- | --- | --- |
| `status` | bei Verbindung | `online`, und `offline` als Last Will und beim Abschalten des Clients. Immer beibehalten. |
| `system/name` | bei Verbindung | Der Hostname |
| `system/target` | bei Verbindung | Für welches Board diese Firmware vorgesehen ist, z. B. `ArduiTouch` |
| `system/version` | bei Verbindung | z. B. `0.20` |
| `system/build` | bei Verbindung | Compiler-Datum und -Uhrzeit |
| `system/git` | bei Verbindung | Der Commit, aus dem diese Firmware erstellt wurde |
| `system/uptime` | bei jedem Intervall | Sekunden seit dem Start |
| `system/heap` | bei jedem Intervall | Freier Heap in Byte |
| `system/heapblock` | bei jedem Intervall | Größter einzelner freier Speicherblock in Byte. Fehlt, wenn das Ziel diesen Wert nicht ermitteln kann. Ein Wert deutlich unter `system/heap` weist auf einen fragmentierten Heap hin. |
| `system/fps` | bei jedem Intervall | Bilder pro Sekunde, mit einer Dezimalstelle. Fehlt, bis der Bildschirm gezeichnet wurde. |
| `system/render_us` | bei jedem Intervall | Mikrosekunden, die der Software-Renderer für ein Bild benötigt |
| `system/wait_us` | bei jedem Intervall | Mikrosekunden, die ein Bild auf das Panel wartet. Siehe [Wofür die Framezeit verwendet wird](architecture_de.md#wofür-die-framezeit-verwendet-wird). |
| `system/ip` | bei jedem Intervall | Die Adresse der Station |
| `system/ssid` | bei jedem Intervall | Das Netzwerk oder der Schnittstellenname auf dem Simulator |
| `system/bssid` | bei jedem Intervall | Die MAC-Adresse des Zugangspunkts oder, wenn kein Funkmodul vorhanden ist, die eigene |
| `system/rssi` | bei jedem Intervall | dBm. Fehlt, wenn kein Funkmodul vorhanden ist. |
| `system/quality` | bei jedem Intervall | Derselbe Wert als Prozentangabe, auf der Skala der Statusleiste |
| `system/wlan_channel` | bei jedem Intervall | Der Kanal des Zugangspunkts. Fehlt, wenn kein Funkmodul vorhanden ist. |
| `system/wlan_online` | bei jedem Intervall | Sekunden, die die Station ohne Unterbrechung online ist |
| `system/wlan_disconnects` | bei jedem Intervall | Wie oft die Station seit dem Start ihren Zugangspunkt verloren hat |
| `system/wlan_reason` | bei jedem Intervall | Der 802.11-Reason-Code des letzten Verlusts (ESP-IDF `wifi_err_reason_t`), 0, wenn es keinen gab |
| `system/wlan_roams` | bei jedem Intervall | Wie oft die Station seit dem Start zu einem stärkeren Zugangspunkt gewechselt ist |
| `ui/night` | bei jedem Intervall | `ON`, solange die Nachtvariante aktiv ist |
| `ui/backlight` | bei Änderung und bei jedem Intervall | `ON`, wenn das Display aktiviert ist, `OFF`, wenn es gedimmt ist |
| `ui/brightness` | bei Änderung und bei jedem Intervall | `0` bis `100`, der aktuell geltende Wert |
| `ui/activity` | bei Änderung und bei jedem Intervall | `ON`, solange jemand das Bedienfeld benutzt. Siehe [Hintergrundbeleuchtung und Interaktion](#hintergrundbeleuchtung-und-interaktion). |
| `sensor/temperature` | bei jeder Messung | Grad Celsius |
| `sensor/humidity` | bei jeder Messung | Prozent relative Luftfeuchtigkeit |
| `sensor/pressure` | bei jeder Messung | hPa |
| `sensor/ds18b20/<code>` | bei jeder Messung | °C, drei Nachkommastellen. Ein Topic je DS18B20-Sensor, benannt nach seinem ROM-Code. Siehe [DS18B20-Sensoren](configuration_de.md#ds18b20-sensoren). |
| `config/<setting>` | bei Verbindung und nach jedem Speichern | Ein Topic pro Einstellung |
| `relay/<n>` | bei Änderung und bei Verbindung | `ON` oder `OFF`. Nur auf Boards mit Relais. |
| `led/<name>` | bei Änderung und bei Verbindung | `0` bis `100`. Nur auf Boards mit LEDs. |
| `ble/...` | bei Erkennung und in jedem Scanfenster | Eine Gruppe Topics pro BLE-Sender in Reichweite. Siehe [Bluetooth-LE-Beacons](ble_de.md). Erfordert, dass **Nach BLE-Beacons suchen** aktiviert ist. |
| `sensor/light` | jedes Intervall | Roher ADC-Wert des Lichtsensors, 0 bis 4095. Nur Cheap Yellow Display, nur Home-Assistant-Build. Siehe [Nachrichten und Anwesenheit](notify-presence_de.md#lichtsensor). |
| `ble/near` | jedes Fenster | `ON`, solange ein Beacon aus **Presence beacons** nah ist. Nur Home-Assistant-Build. Siehe [Bekannte BLE-Beacons](notify-presence_de.md#bekannte-ble-beacons). |
| `message/shown` | bei Änderung und bei Verbindung | `ON`, solange eine Nachricht aus Home Assistant angezeigt wird. Nur Home-Assistant-Build. |
| `message/event` | wenn eine Nachricht am Panel geschlossen wird | `{"event_type":"dismissed","id":"..."}`, nie retained. Nur Home-Assistant-Build. |
| `update/state` | bei Verbindung, bei Änderung, während einer Installation | Der Zustand der Firmware-Update-Entität als JSON. Erfordert, dass **Discovery und Updates veröffentlichen** aktiviert ist. Siehe [Home-Assistant-Discovery](#home-assistant-discovery). |

Alles wird mit QoS 0 veröffentlicht. Alles wird beibehalten, sofern **Veröffentlichte Werte beibehalten** nicht deaktiviert ist. Jedes Topic enthält den aktuellen Wert eines Zustands. Ein Subscriber, der eine Aktualisierung verpasst hat, benötigt den neuesten Wert, nicht den verpassten. Dafür dient Retain. Das Topic `status` wird immer beibehalten, unabhängig von der Einstellung. Sein Last Will `offline` ist beibehalten. Ein nicht beibehaltenes `online` würde daher für jeden später verbundenen Subscriber `offline` auf dem Broker stehen lassen.

Für die Sensortopics muss **BME280-Sensor verwenden** oder **DS18B20-Sensoren verwenden** aktiviert sein. Nur dorthin werden die Messwerte gesendet. Die Relais- und LED-Topics setzen die entsprechende Hardware voraus. Siehe [Relais und LEDs](#relais-und-leds).

## Hintergrundbeleuchtung und Interaktion

Drei Topics beschreiben, was das Bedienfeld selbst tut, im Gegensatz zu dem, was es anzeigt.

`ui/backlight` und `ui/brightness` folgen dem Dimm-Zeitlimit. Bei einer Berührung wird das Bedienfeld auf **Normale Helligkeit** aufgehellt und nach **Inaktivitätszeitlimit** Sekunden auf **Gedimmte Helligkeit** abgedunkelt. `ui/brightness` gibt den angesteuerten Wert an, keinen Messwert am Pin: Das Ausblenden wird von der Hardware schrittweise ausgeführt, und dies ist der Wert, auf den es sich zubewegt.

Bei aktiviertem Uhrbildschirm verlaufen beide Richtungen über Schwarz. `ui/brightness` meldet dann während des Dimmens oder Aufweckens in der Mitte `0`. `ui/backlight` wechselt erst dann zu `OFF`, wenn das Bedienfeld dunkel ist und der Uhrbildschirm erscheint, nicht wenn das Ausblenden beginnt. Es wechselt wieder zu `ON`, wenn der Uhrbildschirm 0,1 s nach der Berührung verschwindet.

`ui/activity` ist ein Zeitfenster, kein Ereignis. Es öffnet sich bei der ersten Berührung und schließt zehn Sekunden nach der letzten:

```
touch  touch touch                    touch
  |      |     |                        |
  ON ---------------------------------------------- OFF
                                             10 s ->
```

Ein Finger, der eine Einstellungsliste durchgeht, erzeugt also ein einziges `ON` und nicht dreißig. Dieses Topic kann eine Regel abonnieren, die wissen soll, ob jemand am Bedienfeld steht -- etwa um das Flurlicht einzuschalten, eine Diashow anzuhalten oder eine Gegensprechanlage freizuschalten. Die zehn Sekunden verhindern, dass eine Pause zwischen zwei Berührungen die Aktion beendet.

Eine Berührung ist eine Berührung am Bedienfeld: der Touch-Controller eines Geräts, die Maus oder die Steueroberfläche im Simulator. Die Weboberfläche und MQTT selbst zählen nicht als Interaktion, da sich dort niemand vor Ort befindet.

Beide Topics werden sofort bei einer Änderung statt erst zum Veröffentlichungsintervall veröffentlicht. Es hilft nichts, wenn eine Hintergrundbeleuchtung, die sich einschaltet, sobald jemand zum Bedienfeld kommt, erst eine Minute später gemeldet wird. Das Intervall wiederholt sie trotzdem wie alle anderen Zeilen in der Tabelle oben, damit auch die beibehaltenen Werte aktuell bleiben.

Keines der beiden Topics kann beschrieben werden. Die Helligkeits-*stufen* sind Einstellungen und werden über `config/bl_normal/set` und `config/bl_dim/set` geschrieben, ebenso das Zeitlimit über `config/bl_timeout/set`.

## Eine Einstellung schreiben

`config/<setting>/set` schreibt die Einstellung und speichert sie. Die Namen von `<setting>` sind die POST-Argumentnamen in `main/config/config_fields.cpp`: `theme`, `night_mode`, `bl_normal`, `oh_host` und so weiter. Es ist dieselbe Liste, die das Webformular sendet.

```bash
mosquitto_pub -t oheztouch/oheztouch-new/config/theme/set -m LCARS
mosquitto_pub -t oheztouch/oheztouch-new/config/night_mode/set -m auto
mosquitto_pub -t oheztouch/oheztouch-new/config/bl_dim/set -m 20
```

Eine Farbeinstellung (`clock_day_fg`, `clock_day_bg`, `clock_night_fg`, `clock_night_bg`) wird als `#rrggbb` veröffentlicht und geschrieben. Alle anderen Werte werden verworfen.

```bash
mosquitto_pub -t oheztouch/oheztouch-new/config/clock_night_fg/set -m '#ffb000'
```

Die Wertebereiche, Zeichenregeln und Optionsnamen entsprechen denen, die der Einstellungsbildschirm und das Webformular durchsetzen. Eine Zahl außerhalb ihres Bereichs wird auf den nächstgelegenen Grenzwert begrenzt. Ein Hostname mit `/` oder `:` wird verworfen. Ein unbekannter Optionsname wählt die erste Option. Für ein Kontrollkästchen gelten `ON`, `true`, `yes` oder `1`. Alles andere bedeutet aus.

Zwei Ausnahmen:

- Das Broker-Passwort wird niemals veröffentlicht und kann auf diese Weise nicht gesetzt werden.
- Eine mit `*` markierte Einstellung (nur beim Start gelesen) wird gespeichert, aber erst nach einem Neustart wirksam.

Wenn sich der Wert nicht geändert hat, wird nichts in den Flash-Speicher geschrieben. Es entstehen keine Kosten, wenn ein Broker bei jeder erneuten Verbindung einen beibehaltenen Befehl erneut sendet.

## Einen Klang abspielen

`sound/set` spielt einen Klang des aktiven Themes ab. Der Payload ist der Name des Klangs. Die achtzehn Namen stammen aus dem Klangverzeichnis in `main/ui/ui_beep.hpp`:

```
press        tick         tick_back    toggle_on    toggle_off   change
accept       cancel       link         link_back    screen       screen_out
notify       warning      error        boot         wake         door_chime
```

```bash
mosquitto_pub -t oheztouch/oheztouch-new/sound/set -m door_chime
mosquitto_pub -t oheztouch/oheztouch-new/sound/set -m notify
mosquitto_pub -t oheztouch/oheztouch-new/sound/set -m error
```

Der Name wird ohne Beachtung der Groß- und Kleinschreibung abgeglichen. Ein leerer Payload spielt nichts ab. Ein anderer unbekannter Name wird protokolliert und ignoriert. Wie ein Name klingt, hängt vom Theme ab. `notify` auf einem Material-Bedienfeld und `notify` auf einem LCARS-Bedienfeld sind zwei unterschiedliche Klänge.

`door_chime` ist der einzige Klang, den das Bedienfeld nicht selbst abspielt. Keine Geste auf einem Touchscreen bedeutet „Jemand ist an der Tür“. Verbinden Sie das Topic mit einer Türklingel, und das Bedienfeld antwortet mit dem Klang des aktiven Themes.

Zwei Dinge sind zu beachten:

- **Dieses Topic ist ein Ereignis, kein Zustand.** Eine *beibehaltene* `sound/set`-Nachricht wird verworfen. Alles andere wird vom Broker absichtlich nach einer erneuten Verbindung wiedergegeben. Ein Bedienfeld, das bei jedem Neustart des Brokers piept, wird jemand den Stecker ziehen.
- **Die Einstellungen des Signalgebers gelten auch hier.** Ein ausgeschalteter Signalgeber oder eine Lautstärke von null bleibt stumm.

## Relais und LEDs

Der [Lanbon L8](hardware/lanbon_de.md) hat drei Netzspannungsrelais und ein RGB-Stimmungslicht. Das [Cheap Yellow Display](hardware/cyd_de.md) hat die grünen und blauen Kanäle seiner RGB-LED. Beide werden ausschließlich über MQTT angesteuert. Es gibt keine Einstellung, kein Widget auf dem Bildschirm und kein openHAB-Element. Ein Relais reagiert auf ein Topic. Das ist die gesamte Schnittstelle.

Auf einem Board ohne entsprechende Hardware erscheinen diese Topics nicht. Die ArduiTouch-Boards veröffentlichen und abonnieren davon nichts.

| Topic | Richtung | Wert |
| --- | --- | --- |
| `relay/<n>/set` | eingehend | `ON`, `OFF` oder `TOGGLE` |
| `relay/<n>` | ausgehend | `ON` oder `OFF`, der aktuelle Zustand |
| `led/<name>/set` | eingehend | `0` bis `100` oder `ON` / `OFF` |
| `led/<name>` | ausgehend | `0` bis `100`, die aktuelle Helligkeit |

Die Relais sind wie auf der Wandplatte ab 1 nummeriert: `relay/1` bis `relay/3` auf einem L8-HS. Die LEDs haben die Namen `led/red`, `led/green` und `led/blue`. Es handelt sich um drei unabhängige Helligkeitsstufen und nicht um eine einzelne Farbe. Was daraus gemischt wird, entscheidet der jeweilige Sender.

```bash
mosquitto_pub -t oheztouch/oheztouch-new/relay/1/set -m ON
mosquitto_pub -t oheztouch/oheztouch-new/relay/2/set -m TOGGLE
mosquitto_pub -t oheztouch/oheztouch-new/led/red/set -m 100
mosquitto_pub -t oheztouch/oheztouch-new/led/green/set -m 40
```

Ein Payload für `relay/<n>/set` ist `ON`, `OFF`, `TRUE`, `FALSE`, `YES`, `NO`, `1` oder `0`, ohne Beachtung der Groß- und Kleinschreibung, sowie `TOGGLE` für einen Taster, der den aktuellen Zustand nicht kennt. Alles Unbekannte bedeutet aus. In diesen Zustand sollte ein Netzspannungsschalter bei Fehlern wechseln.

Ein Payload für `led/<name>/set` ist eine Zahl von 0 bis 100 (ein openHAB-Dimmerprozentsatz) oder `ON` und `OFF` für die beiden Enden. Wenn sich zwei Lesarten widersprechen könnten, gilt die Zahl: `1` bedeutet ein Prozent und nicht „ein“.

Nichts wird gespeichert. Nach einem Neustart sind die Ausgänge ausgeschaltet. Die beibehaltenen `set`-Nachrichten des Brokers stellen sie eine Sekunde nach der Verbindung wieder her. Die Statustopics werden bei jeder Änderung und erneut nach jeder Verbindung veröffentlicht.

Um ein Relais oder eine LED über openHAB zu verwenden, binden Sie es als MQTT-Thing-Kanal ein:

```
Type switch : hallLight "Hall light" [ stateTopic="oheztouch/oheztouch-new/relay/1",
                                       commandTopic="oheztouch/oheztouch-new/relay/1/set" ]
Type dimmer : moodRed    "Mood red"   [ stateTopic="oheztouch/oheztouch-new/led/red",
                                        commandTopic="oheztouch/oheztouch-new/led/red/set" ]
```

Fügen Sie das Element zur Sitemap hinzu, und das Bedienfeld zeichnet dafür wie für jedes andere einen Schalter. Deshalb gibt es kein integriertes Widget für das lokale Relais.

Der Simulator hat standardmäßig weder Relais noch LEDs. `OHEZ_OUTPUTS=1` stattet ihn mit drei Relais und einem dreikanaligen Stimmungslicht aus, die nur als Protokollzeilen existieren. Siehe [Simulator](simulator_de.md#umgebungsvariablen).

## Home-Assistant-Discovery

Ist **Discovery und Updates veröffentlichen** aktiviert, veröffentlicht das Bedienfeld für alles, was es hat, eine Home-Assistant-Konfiguration für [MQTT-Discovery](https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery). Home Assistant zeigt das Bedienfeld dann als Gerät mit seinen Entitäten. YAML ist nicht nötig.

Discovery und die Update-Entität gibt es nur in einem Home-Assistant-Build, und dort ist die Einstellung standardmäßig an. Ein openHAB-Build kompiliert weder die Einstellung noch den Code: Nichts, weder das Webformular noch `config/mqtt_ha/set`, kann sie dort einschalten, und ein openHAB-Bedienfeld kostet sie keinen Speicher. MQTT selbst bleibt aus, bis es eingeschaltet wird.

### Die Konfigurationen

Jede Konfiguration geht an `<discovery prefix>/<component>/<node>/<object>/config` und wird immer beibehalten (retained), unabhängig von **Veröffentlichte Werte beibehalten**. Eine nicht beibehaltene Konfiguration ist nach einem Neustart von Home Assistant verloren. `<node>` ist `oheztouch_` und die zwölf Hex-Ziffern der MAC des Bedienfelds, zum Beispiel `oheztouch_246f28a1b2c3`. Er ist auch die Kennung des Geräts und der Anfang jeder `unique_id`. Ein neuer Hostname behält deshalb jede Entität mit Namen, Bereich und Verlauf: Die Konfigurationen bleiben auf ihren Topics, nur die Topics darin ändern sich. Kann das Bedienfeld seine MAC nicht lesen, ist `<node>` der Hostname, in dem jedes Zeichen außer `A-Z`, `a-z`, `0-9`, `_` und `-` durch `_` ersetzt ist.

| Entität | Komponente | Topics | Vorhanden, wenn |
| --- | --- | --- | --- |
| Temperature, Humidity, Pressure | `sensor` | `sensor/...` | **BME280-Sensor verwenden** an ist |
| DS18B20 `<letzte vier Stellen des Codes>` | `sensor` | `sensor/ds18b20/<code>` | je beim Start gefundenem DS18B20-Sensor |
| BLE devices | `sensor` | `ble/count` | **Nach BLE-Beacons suchen** an ist |
| Wi-Fi signal | `sensor` (Diagnose) | `system/rssi` | das Bedienfeld ein Funkmodul hat |
| Free heap | `sensor` (Diagnose) | `system/heap` | immer |
| Uptime | `sensor` (Diagnose) | `system/uptime` | immer |
| Relay `<n>` | `switch` | `relay/<n>`, `relay/<n>/set` | pro Relais |
| LED `<name>` | `light`, Helligkeit 0 bis 100 | `led/<name>`, `led/<name>/set` | pro LED |
| Door chime | `button` | `sound/set`, Payload `door_chime` | das Board einen Summer hat |
| Sound | `notify` | `sound/set`, die Nachricht ist der Name des Klangs | das Board einen Summer hat |
| Message, Clear messages, Message shown, Message closed | `notify`, `button`, `binary_sensor`, `event` | `message/...` | immer. Siehe [Nachrichten und Anwesenheit](notify-presence_de.md). |
| Activity | `binary_sensor`, occupancy | `ui/activity` | immer |
| Wake display | `button` | `display/wake` | immer |
| Beacon near | `binary_sensor`, presence | `ble/near` | **Nach BLE-Beacons suchen** an ist und **Presence beacons** nicht leer ist |
| Light sensor | `sensor` (Diagnose) | `sensor/light` | das Board einen Lichtsensor hat (CYD) |
| Firmware | `update` | `update/state`, `update/install` | immer |

Die BLE-Anzahl ist eine Entität, nicht eine pro Beacon. Ein Beacon, der nur vorbeikommt, würde sonst für immer eine Entität hinterlassen. Die Topics pro Beacon gibt es weiterhin für alle, die eine Entität pro Beacon wollen.

Jede Entität nennt `status` als ihr Verfügbarkeits-Topic. Der Last Will des Bedienfelds macht alle unverfügbar, wenn es wegfällt. Der Geräteblock enthält den Hostnamen, das Target als Modell, die Firmware-Version und die Weboberfläche als Konfigurations-URL.

Das Bedienfeld veröffentlicht die Konfigurationen bei jeder Verbindung. Nach dem Speichern der Einstellungen veröffentlicht es sie nur, wenn sich darin etwas geändert hat. Eine Entität, die das Bedienfeld gerade nicht hat, bekommt eine leere Konfiguration: So erfährt Home Assistant, dass es sie entfernen soll. Wird **BME280-Sensor verwenden** ausgeschaltet, verschwinden die drei Sensor-Entitäten. Veröffentlicht Home Assistant `online` auf `<discovery prefix>/status`, was es beim Start tut, veröffentlicht das Bedienfeld seine Konfigurationen und seinen Zustand erneut.

Wird die Einstellung ausgeschaltet, entfernt das Bedienfeld alle Konfigurationen und leert `update/state`. Dasselbe geschieht bei einem neuen Discovery-Präfix, bevor das Bedienfeld unter dem neuen veröffentlicht. Jede andere Änderung behält sie. Das Entfernen einer Konfiguration entfernt die Entität in Home Assistant und damit auch ihren Namen, ihren Bereich und ihre Verlaufseinstellungen.

Das Bedienfeld entfernt die Konfigurationen nur, solange es verbunden ist. Wird die Einstellung ausgeschaltet, während der Broker nicht erreichbar ist, oder bei bereits ausgeschaltetem MQTT, bleiben die Konfigurationen auf dem Broker und die Entitäten in Home Assistant als unverfügbar stehen. Dasselbe gilt für den alten Broker, wenn das Bedienfeld zu einem anderen wechselt. Löschen Sie ein solches Gerät in Home Assistant oder die beibehaltenen Konfigurationen auf dem Broker.

### Die Firmware-Update-Entität

Die `update`-Entität zeigt die installierte Firmware und bietet eine neuere an, sobald ein Release-Schritt sie angekündigt hat. **Installieren** in Home Assistant lässt das Bedienfeld das Image herunterladen und installieren. Das Bedienfeld startet mit der neuen Firmware neu, und die Entität zeigt die neue Version.

| Topic | Richtung | Wert |
| --- | --- | --- |
| `<base topic>/release/<target>/latest` | ein | Die Release-Ankündigung als beibehaltenes JSON. Eine pro Target, für alle Bedienfelder dieses Targets. |
| `update/state` | aus | `installed_version`, `latest_version`, `title`, `release_summary`, `in_progress` und `update_percentage` |
| `update/install` | ein | `install`, vom Installationsknopf in Home Assistant |
| `update/stack_free`, `update/heap_min`, `update/block_min` | aus | Nach jeder Installation: der kleinste ungenutzte Stack des Download-Tasks, der kleinste freie Heap und der kleinste größte freie Block während des Downloads, in Byte. Diagnose, keine Entitäten. |

`<target>` ist der Name, den die Firmware in `system/target` meldet, z. B. `ArduiTouch-HA`. Ein Bedienfeld abonniert nur die Ankündigung seines eigenen Targets. Die Ankündigung veröffentlicht `tools/release_announce.py` oder `tools/build_release.py --announce`:

```json
{"version": "0.97", "git": "<commit>", "target": "ArduiTouch-HA",
 "url": "http://host:8000/oh-ez-touch-0.97-arduitouch_ha.bin",
 "sha256": "<64 hex digits>", "size": 1234567}
```

Eine Version wird als Release-Nummer mit Commit angezeigt: `0.96 (23e865d)`. Die Release-Nummer ändert sich nicht mit jedem Build, und zwei Images von 0.96 aus verschiedenen Commits sind verschiedene Firmware. Ob das angekündigte Release neuer ist, entscheidet das Bedienfeld, nicht Home Assistant:

- Eine höhere Release-Nummer ist neuer.
- Eine niedrigere Release-Nummer wird nie angeboten.
- Dieselbe Release-Nummer aus einem anderen Commit ist neuer. Ein Release ersetzt einen Entwicklungs-Build derselben Nummer. Das gilt auch für einen älteren Commit: Innerhalb einer Release-Nummer entscheidet die Ankündigung.
- Ein Commit in der Ankündigung mit weniger als sieben Hex-Ziffern wird ignoriert; dann entscheidet die Release-Nummer allein.

`update_percentage` folgt dem Download in Schritten von 5 %. Ein Fehler beendet die Installation mit `in_progress` false. Der Grund erscheint als Release-Zusammenfassung, zum Beispiel *The last install failed: SHA-256 differs from the announcement*. Das Bedienfeld läuft mit der alten Firmware weiter.

Der Installationsbefehl ist ein Ereignis: Ein beibehaltenes `update/install` wird ignoriert, wie ein beibehaltenes `sound/set`. Welche Prüfungen ein Image bestehen muss und wie ein Release angekündigt wird, steht in [Updates aus Home Assistant](update_de.md#updates-aus-home-assistant).
