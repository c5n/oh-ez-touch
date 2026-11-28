# Nachrichten und Anwesenheit

Ein Home-Assistant-Build zeigt Nachrichten aus Home Assistant auf dem Panel an. Umgekehrt meldet er Home Assistant, was das Panel erfasst: eine Berührung, einen bekannten BLE-Beacon in der Nähe und auf dem Cheap Yellow Display die Helligkeit. Alles läuft über [MQTT-Discovery](mqtt_de.md#home-assistant-discovery). Die Entitäten erscheinen also ohne YAML am Gerät des Panels in Home Assistant.

Ein openHAB-Build enthält nichts davon.

## Nachrichten auf dem Panel

Eine Nachricht ist ein Kasten über der gerade angezeigten Seite. Die Titelleiste hat die Farbe der Priorität: die Kopfzeilenfarbe des Themes für Info, die Warnfarbe oder die Fehlerfarbe für einen Alarm. Über dem Text kann ein Icon aus dem eingebauten Icon-Set stehen. Das Häkchen in der Titelleiste schließt die Nachricht. Das Panel spielt den Klang des Themes für die Priorität und weckt die Anzeige.

### Entitäten

| Entität | Komponente | Topic | Zweck |
| --- | --- | --- | --- |
| Message | `notify` | `message/set` | Eine Nachricht anzeigen. |
| Clear messages | `button` | `message/clear`, Payload `all` | Alle Nachrichten entfernen. |
| Message shown | `binary_sensor` | `message/shown` | `on`, solange eine Nachricht angezeigt wird. |
| Message closed | `event`, Typ `dismissed` | `message/event` | Jemand hat eine Nachricht am Panel geschlossen. Das Attribut `id` ist die ID der Nachricht. |

### Eine Nachricht senden

Am einfachsten geht es über die Notify-Entität. Home Assistants MQTT-Notify sendet nur den Text, keinen Titel:

```yaml
action: notify.send_message
target:
  entity_id: notify.hallway_panel_message
data:
  message: "Post ist da"
```

Für Titel, Priorität, Icon oder Anzeigedauer senden Sie JSON an `message/set`:

```yaml
action: mqtt.publish
data:
  topic: oheztouch/hallway-panel/message/set
  payload: >-
    {{ {"title": "Haus-Doktor", "message": "Wasser im Keller",
        "id": "doctor", "priority": "alarm", "icon": "mdi:water-alert"} | tojson }}
```

| Element | Typ | Standard | Bedeutung |
| --- | --- | --- | --- |
| `message` oder `text` | String | erforderlich | Der Text. Bis 199 Byte; ein längerer Text wird an einer Zeichengrenze abgeschnitten. |
| `title` | String | `Home Assistant` | Bis 39 Byte. |
| `id` oder `tag` | String | keine | Eine Nachricht mit der ID einer wartenden oder angezeigten Nachricht ersetzt diese. `[A-Za-z0-9_.-]`, bis 15 Zeichen. |
| `priority` | `info`, `warning`, `alarm` | `info` | Auch `low`, `normal`, `high`, `critical`, `error` oder `0` bis `2`. |
| `duration` oder `timeout` | Sekunden | `0` | Die Nachricht verschwindet nach dieser Zeit, gezählt ab ihrem Eintreffen. `0`: bis sie geschlossen oder gelöscht wird. Höchstens ein Tag. |
| `beep` | Bool oder Klangname | `true` | `false`: kein Klang. Ein Name aus [der Klangliste](mqtt_de.md#einen-klang-abspielen), zum Beispiel `door_chime`, spielt diesen Klang statt des Klangs der Priorität. |
| `icon` | String | keins | Ein Name aus dem eingebauten Icon-Set (`washingmachine`, `siren`) oder einer der `mdi:`-Namen, die das Panel kennt (`mdi:water-alert`, `mdi:washing-machine`, `mdi:bell`). Ein unbekannter Name zeigt kein Icon. |
| `wake` | Bool | `true` | `false`: die Nachricht anzeigen, ohne die Anzeige zu wecken. |
| `clear` | Bool | `false` | `true`: die Nachricht mit `id` entfernen, ohne `id` alle Nachrichten. Kein Text nötig. |

Eine Payload, die nicht mit `{` beginnt, ist der Text einer Info-Nachricht. Eine Payload, die mit `{` beginnt und kein gültiges JSON ist oder keinen Text hat, wird ignoriert. Unbekannte Elemente werden ignoriert.

Um eine Nachricht aus Home Assistant zu entfernen, senden Sie ihre ID an `message/clear`, oder `all`:

```yaml
action: mqtt.publish
data:
  topic: oheztouch/hallway-panel/message/clear
  payload: doctor
```

Um darauf zu reagieren, dass jemand eine Nachricht am Panel schließt, triggern Sie auf die Event-Entität:

```yaml
triggers:
  - trigger: state
    entity_id: event.hallway_panel_message_closed
conditions:
  - condition: template
    value_template: "{{ trigger.to_state.attributes.id == 'doctor' }}"
```

Das Panel ignoriert eine gespeicherte (retained) Nachricht auf `message/set`, `message/clear` und `display/wake`. Eine Nachricht von gestern kommt nach einem Neuverbinden nicht wieder. Senden Sie ohne Retain.

### Warteschlange und Grenzen

Das Panel hält drei Nachrichten. Der Kasten zeigt die mit der höchsten Priorität, und davon die neueste. Der Titel zeigt, wie viele dahinter warten: `Post (+1)`. Wird die angezeigte Nachricht geschlossen, gelöscht oder läuft sie ab, kommt die nächste.

Sind drei Nachrichten in der Warteschlange, ersetzt eine neue Nachricht die älteste Nachricht der niedrigsten Priorität. Eine neue Nachricht mit niedrigerer Priorität als alle drei wird verworfen.

Viele Nachrichten in kurzer Zeit blockieren das Panel nicht:

- Der MQTT-Client hält jeweils eine Nachricht für die Anzeige. Ein Schwall zwischen zwei Durchläufen der Hauptschleife kommt als seine letzte Nachricht in der Warteschlange an.
- Der Kasten wird höchstens alle 0,5 s neu aufgebaut. Eine neue Nachricht gleicher oder niedrigerer Priorität wartet, bis die angezeigte 2 s zu sehen war.
- Das Panel spielt höchstens alle 2 s einen Klang.
- Eine Payload hat höchstens 511 Byte. Der Client verwirft eine längere.
- Verworfene und ungültige Nachrichten werden gezählt und höchstens alle 5 s protokolliert.

Gemessen auf einem ArduiTouch mit aktivem BLE-Scan: Die Funktion kostet im eingeschwungenen Zustand 2,1 KB freien Heap (39,8 KB vorher, 37,7 KB nachher, 60 bis 180 s nach dem Start). Davon sind 1,5 KB die statische Warteschlange und der zweite Nachrichten-Slot. Eine angezeigte Nachricht belegt etwa 2,5 KB zusätzlich, solange sie zu sehen ist. Die Hauptschleife hatte nach der ersten Nachricht 2600 ihrer 8192 Byte Stack nie benutzt.

Eine Flut von 2000 Nachrichten (650 KB mit voller Leitungsgeschwindigkeit) ließ den MQTT-Client in etwa der Hälfte der Läufe die Verbindung trennen. Er verband sich innerhalb von 15 s neu, und das Panel lief weiter. Dieselbe Datenmenge auf `sound/set` löste das nicht aus. Die Ursache ist nicht bekannt.

## Anwesenheit

### Aktivität

**Activity** (`binary_sensor`, Geräteklasse `occupancy`) ist `on`, solange jemand das Panel bedient: von der ersten Berührung bis 10 s nach der letzten. Es ist das Topic `ui/activity`, siehe [Hintergrundbeleuchtung und Interaktion](mqtt_de.md#hintergrundbeleuchtung-und-interaktion). Home Assistant speichert den Zeitpunkt jeder Änderung. Die letzte Berührung ist also der Zeitpunkt der letzten Änderung auf `on`.

### Die Anzeige wecken

Die Anzeige wacht wie bisher bei einer Berührung auf. Außerdem wacht sie ohne Klang und ohne als Aktivität zu zählen auf:

- bei einer neuen Nachricht, außer die Nachricht hat `"wake": false`;
- bei **Wake display** (`button`, Topic `display/wake`). Zusammen mit einem Bewegungsmelder in Home Assistant weckt das das Panel, wenn jemand in die Nähe kommt;
- wenn ein bekannter BLE-Beacon in die Nähe kommt und **Wake display when one comes near** an ist.

### Bekannte BLE-Beacons

Mit **Nach BLE-Beacons suchen** an und einer Liste in **Presence beacons** veröffentlicht das Panel `ble/near`, und Home Assistant zeigt **Beacon near** (`binary_sensor`, Geräteklasse `presence`).

| Einstellung | Standardwert | Bedeutung |
| --- | --- | --- |
| Presence beacons (address or id) | leer | Adressen (`aa:bb:cc:dd:ee:ff` oder `aabbccddeeff`) oder Beacon-IDs, wie `ble/<addr>/id` sie zeigt, getrennt durch Kommas oder Leerzeichen. Eine iBeacon-UUID allein passt auf alle Major- und Minor-Werte darunter. Leer: kein Anwesenheitssensor. |
| Near at or above | -70 dBm | Ein Beacon ist nah, wenn der mittlere RSSI eines Scanfensters diesen Wert erreicht oder überschreitet. |
| Wake display when one comes near | off | Die Anzeige wecken, wenn der Sensor auf `on` wechselt. |

Der Sensor wechselt am Ende des ersten Scanfensters auf `on`, das einen gelisteten Beacon nah gehört hat. Er wechselt **Vergessen nach** Sekunden (Standard 120) nach dem letzten solchen Fenster auf `off`. Er ist nicht schnell: Ein Fenster öffnet alle **Suche alle** Sekunden (Standard 30), und während jemand das Panel berührt, öffnet kein Fenster. Er eignet sich für „jemand ist im Raum“, nicht für „jemand geht auf das Panel zu“.

Einen Beacon, der seine Adresse wechselt (die meisten Telefone, viele Tags), können Sie nur über seine Beacon-ID eintragen. Ein Telefon ohne Beacon-App hat keine ID und kann nicht eingetragen werden.

### Lichtsensor

Auf dem Cheap Yellow Display ist **Light sensor** (`sensor`, Diagnose) der rohe 12-Bit-ADC-Wert (0 bis 4095) des lichtabhängigen Widerstands an GPIO 34, gemittelt über 8 Messungen und alle **Publish interval** Sekunden veröffentlicht. Der Wert ist nicht Lux. Nach den veröffentlichten Beispielen zum Board ist er bei hellem Licht niedrig und im Dunkeln hoch. Das wurde nicht an einem Board geprüft.

## Was jedes Board kann

| Funktion | ArduiTouch 2,4" | ArduiTouch 2,8" | Lanbon L8 | Cheap Yellow Display |
| --- | --- | --- | --- | --- |
| Nachrichten | ja | ja | ja | ja |
| Klang zur Nachricht | ja (Piezo) | ja (Piezo) | nein (kein Summer) | mit Lautsprecher am Anschluss |
| Aktivität (Berührung) | ja | ja | ja | ja |
| Anzeige wecken | ja | ja | ja | ja |
| Bekannte BLE-Beacons | ja | ja | ja | ja |
| Umgebungslicht | kein Sensor | kein Sensor | kein Sensor | LDR, Rohwert |
| Näherungs- oder Bewegungssensor | keiner | keiner | keiner | keiner |

Kein Board hat einen Näherungs-, Bewegungs- oder Radarsensor. Nichts auf dem Board selbst kann die Anzeige vor einer Berührung wecken. Dafür gibt es einen BLE-Beacon oder einen Bewegungsmelder in Home Assistant mit **Wake display**.

Getestet auf dem ArduiTouch 2,4" (`arduitouch_ha`) und im Simulator (`linux_ha`). Die anderen drei Boards sind gebaut, aber nicht gelaufen.
