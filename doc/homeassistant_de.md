# Home Assistant

Ein Home-Assistant-Build der Firmware zeigt statt einer openHAB-Sitemap ein
Lovelace-Dashboard von Home Assistant. Dieses Dokument beschreibt die
Einrichtung des Servers, wie das Panel ein Dashboard in Kacheln umsetzt und
was es nicht unterstützt. Wie die Firmware gebaut wird, steht unter
[Bauen](building_de.md#builds-für-home-assistant), wie der Connector intern
arbeitet, unter [Architektur](architecture_de.md#die-connector-grenze).

## Einrichtung

1. Bauen und flashen Sie ein Home-Assistant-Target, zum Beispiel
   `arduitouch_ha`.
2. Öffnen Sie in Home Assistant Ihr Benutzerprofil, Reiter **Sicherheit**, und
   erstellen Sie ein **langlebiges Zugriffstoken**. Kopieren Sie es; Home
   Assistant zeigt es nur einmal an.
3. Legen Sie ein Dashboard für das Panel an: **Einstellungen > Dashboards >
   Dashboard hinzufügen**, „Neues Dashboard von Grund auf“. Merken Sie sich
   seine URL, zum Beispiel `ohez-panel` in
   `http://homeassistant:8123/ohez-panel`.
4. Öffnen Sie auf dem Panel oder in seiner Weboberfläche den Abschnitt
   **Home Assistant** und tragen Sie ein:

   | Einstellung | Wert |
   | --- | --- |
   | Host | die Adresse von Home Assistant, am besten in Ziffern (`192.168.1.10`) |
   | Port | `8123` |
   | Access token | das Token aus Schritt 2 |
   | Dashboard | der URL-Teil aus Schritt 3, leer für das Standard-Dashboard |

Das Panel verbindet sich mit `ws://<host>:<port>/api/websocket`. Es verwendet
nur unverschlüsseltes HTTP: Ein Home Assistant, der nur über HTTPS erreichbar
ist (zum Beispiel über Nabu Casa), funktioniert nicht. Der ESP32 hat neben dem
Display keinen Heap für TLS.

Das Standard-Dashboard funktioniert erst, nachdem es einmal bearbeitet wurde
(„Kontrolle übernehmen“): Solange Home Assistant es selbst erzeugt, speichert
es keine Konfiguration, und das Panel meldet im Log „Home Assistant has no
configuration for dashboard“. Ein eigenes kleines Dashboard für das Panel ist
in jedem Fall zu empfehlen.

Das Panel selbst erscheint in Home Assistant als Gerät mit seinen Sensoren,
Relais, LEDs, dem Beeper und einer Firmware-Update-Entität, wenn MQTT an ist
und die MQTT-Integration von Home Assistant denselben Broker verwendet. Siehe
[Home-Assistant-Discovery](mqtt_de.md#home-assistant-discovery).

Home Assistant kann außerdem Nachrichten auf dem Panel anzeigen, seine
Anzeige wecken und lesen, was das Panel erfasst: eine Berührung, einen
bekannten BLE-Beacon in der Nähe, die Helligkeit auf dem Cheap Yellow
Display. Siehe [Nachrichten und Anwesenheit](notify-presence_de.md).

### Ein Panel von openHAB auf Home Assistant umstellen oder zurück

Ein Panel speichert seine Einstellungen in `config.json`. Ein
Home-Assistant-Build liest und schreibt den Abschnitt `homeassistant`, ein
openHAB-Build den Abschnitt `openhab`. Jeder Build schreibt `config.json` ohne
den Abschnitt des anderen Builds, sobald er die Einstellungen speichert (vom
Panel, über die Weboberfläche, die REST-API oder MQTT). Ein openHAB-Build, der
danach wieder auf ein solches Panel kommt, startet mit den openHAB-Vorgaben:
Server, Port, Sitemap und die Türklingel-Einstellungen sind verloren. Die
übrigen Einstellungen (WLAN, MQTT, Theme, BLE) bleiben erhalten.

Sichern Sie die Einstellungen, bevor Sie den Connector eines Panels wechseln:
über die Weboberfläche oder mit `GET /api/config`. `tools/batchupdate.py` und
der Gerätemanager spielen kein Image des anderen Connectors auf; flashen Sie es
über die serielle Schnittstelle oder senden Sie es an `/update`.

## Vom Dashboard zu den Kacheln

Eine Seite zeigt höchstens sechs Kacheln. Jede Ansicht (View) des Dashboards
ist eine Seite. Die erste Ansicht ist die Startseite.

Das Panel liest die Karten einer Ansicht in ihrer Reihenfolge und erzeugt
Kacheln, bis sechs voll sind:

| Karte | Kacheln |
| --- | --- |
| `tile`, `button`, `entity`, `light`, `thermostat`, `media-control`, `picture-entity` und jede andere Karte mit einer `entity` | eine Kachel für die Entität |
| `entities`, `glance` | eine Kachel pro Zeile, die eine Entität nennt |
| `picture-glance` | eine Kachel für ihr `camera_image`, benannt nach dem `title` der Karte, danach eine Kachel pro Zeile wie bei `glance` |
| `vertical-stack`, `horizontal-stack`, `grid` | die enthaltenen Karten, zwei Ebenen tief |
| `conditional` | ihre `card`, solange ihre `conditions` erfüllt sind (siehe [Sichtbarkeitsbedingungen](#sichtbarkeitsbedingungen)) |
| eine Karte mit `tap_action: navigate` und ohne Entität | eine Link-Kachel zu dieser Ansicht |
| `heading`, `markdown` und andere Karten ohne Entität | keine |

Eine Ansicht vom Typ `sections` funktioniert genauso: die Karten aller
Abschnitte in ihrer Reihenfolge.

Der `name` einer Karte ersetzt auf der Kachel den Anzeigenamen der Entität.

Auf der Startseite liefert eine `entities`- oder `glance`-Karte, deren Titel
der Einstellung **Clock frame** entspricht (Standard `Clock`), die
Uhr-Elemente (bis zu drei) statt Kacheln – wie der Uhr-Frame einer
openHAB-Sitemap.

Die Startseite verlinkt die anderen Ansichten im Platz, den die Karten frei
lassen. Eine als **Unteransicht** (subview) markierte Ansicht bekommt dort
keinen Link; sie wird über einen Button (`tap_action: navigate`) erreicht.
Jede Seite unterhalb der Startseite beginnt mit einer Zurück-Kachel.

Beispiel:

```yaml
title: Panel
views:
  - title: Home
    path: home
    cards:
      - type: tile
        entity: light.ceiling_lights
      - type: button
        entity: switch.decorative_lights
        name: Deko
      - type: entities
        title: Clock
        entities: [sensor.outside_temperature, sensor.outside_humidity]
      - type: tile
        entity: cover.living_room_window
      - type: thermostat
        entity: climate.heatpump
      - type: button
        name: Media
        tap_action:
          action: navigate
          navigation_path: /ohez-panel/media
  - title: Media
    path: media
    subview: true
    cards:
      - type: media-control
        entity: media_player.living_room
      - type: tile
        entity: select.speed
```

Die Startansicht dieses Beispiels auf dem Panel (Simulator, Theme
Material). Die Uhr-Elemente stehen auf dem Uhrbildschirm, nicht auf der
Seite:

<img src="img/ha_home.png" width="320" alt="Die Startansicht des Beispiels: Ceiling Lights, Deko, Living Room Window, HeatPump und eine Link-Kachel zu Media">

### Sichtbarkeitsbedingungen

Eine Karte fällt weg, solange ihre Bedingungen nicht erfüllt sind: Sie
erzeugt keine Kachel und belegt keinen Platz, die nächste Karte rückt nach.
Diese Bedingungen gelten:

- die `visibility` einer Karte, eines Stapels (für alle Karten darin) und
  eines Abschnitts;
- die `conditions` einer `conditional`-Karte und einer `conditional`-Zeile in
  einer `entities`-Karte.

Das Panel wertet sie aus wie das Home-Assistant-Frontend:

| Bedingung | Erfüllt, wenn |
| --- | --- |
| `state` mit `state` | der Zustand der Entität der Wert ist oder in der Liste steht. Ein Wert, der eine Entitäts-ID ist, passt auch auf den Zustand dieser Entität. Eine Entität, die Home Assistant nicht hat, hat den Zustand `unknown`. |
| `state` mit `state_not` | der Zustand keiner der Werte ist |
| `numeric_state` | der Zustand eine Zahl ist, größer als `above` und kleiner als `below`. Eine Grenze kann eine Entitäts-ID sein; dann ist der Zustand dieser Entität die Grenze. Eine Grenze, die keine Zahl ist, entfällt. |
| `screen` | die `media_query` auf den Bildschirm des Panels passt: 320x240, im Hochformat 240x320. Die Frontend-Auswahl „Mobil“ ist erfüllt, „Tablet“, „Desktop“ und „Breit“ nicht. |
| `user` | der Benutzer des Zugriffstokens des Panels in `users` steht |
| `and`, `or` | alle bzw. eine ihrer `conditions` erfüllt sind |
| `not` | nicht alle ihre `conditions` erfüllt sind |
| `time`, `location`, `view_columns` | immer (das Panel wertet sie nicht aus) |
| eine Bedingung mit `attribute` | immer (das Panel speichert keine Attribute für Bedingungen) |
| altes Format ohne `condition` | `numeric_state` mit `above` oder `below`, sonst `state` |

Diese Media Queries versteht das Panel: `min-width`, `max-width`, `width`,
dasselbe für `height` (in `px` oder `em`), `orientation`, `hover` und
`pointer` (ein Touchscreen: `hover: none`, `pointer: coarse`), verbunden mit
`and`, mehrere Queries durch Kommas getrennt, `not`, `only`, `all`,
`screen`. Eine Query mit einem anderen Merkmal passt nicht, wie im Browser.

Das Panel abonniert die Zustände der Entitäten, die die Bedingungen lesen,
zusammen mit den Entitäten der Seite. Ändert ein Zustand das Ergebnis einer
Bedingung so, dass eine Karte hinzukommt oder wegfällt, lädt das Panel die
Seite neu. Eine Zustandsänderung, die kein Ergebnis ändert, lädt nichts. Die
Uhr-Elemente haben keine Bedingungen.

Beim ersten Öffnen einer Ansicht kennt das Panel die Zustände noch nicht: Es
baut die Seite mit allen Karten und entfernt die verborgenen Kacheln, sobald
die Zustände eintreffen. Waren die sechs Kacheln voll, lädt es die Seite
danach noch einmal, damit die Karten nach den verborgenen nachrücken. Das
Panel behält die Zustände der letzten sechs Bedingungs-Entitäten; eine
erneut geöffnete Seite ist gleich beim ersten Aufbau richtig.

## Entitäten

Domäne und Attribute einer Entität bestimmen den Kacheltyp:

| Domäne | Kachel | Ein Tippen oder Bedienelement sendet |
| --- | --- | --- |
| `light` mit Farbe | Farbwähler | `light.turn_on` mit `hs_color` und `brightness_pct`, `light.turn_off` |
| `light`, das dimmt | Schieberegler (0–100 %) | `light.turn_on` mit `brightness_pct`, `light.turn_off` bei 0 |
| `light`, das nur schaltet, `switch`, `input_boolean`, `fan`, `siren`, `humidifier`, `automation`, `remote` | Schalter | `turn_on`, `turn_off` |
| `lock` | Schalter (an = verriegelt) | `lock.lock`, `lock.unlock` |
| `valve` | Schalter (an = offen) | `valve.open_valve`, `valve.close_valve` |
| `scene`, `script` | Schalter, immer aus | `turn_on` |
| `button`, `input_button` | Schalter, immer aus | `press` |
| `cover` | Rollladen | `open_cover`, `close_cover`, `stop_cover`, `set_cover_position` |
| `climate`, `water_heater` | Sollwert (Bereich und Schrittweite von der Entität) | `set_temperature` |
| `number`, `input_number` | Schieberegler, im Modus `box` Sollwert | `set_value` |
| `select`, `input_select` | Auswahl | `select_option` |
| `media_player` | Player | `media_play`, `media_pause`, `media_next_track`, `media_previous_track` |
| `sensor` mit einer Zahl | Zahl mit Einheit, nur lesend | nichts |
| `camera`, `image` | Bild: Die Kachel zeigt „View“, ein Tippen öffnet das Bild (siehe [Bilder](#bilder-kameras-und-image-entitäten)) | nichts |
| alles andere (`binary_sensor`, Textsensoren, `person`, `weather`, ...) | Text, nur lesend | nichts |

Eine Rollladen-Kachel zählt wie openHAB: 0 ist offen, 100 ist geschlossen.
Die Position von Home Assistant läuft umgekehrt; das Panel rechnet sie um.

Ein `binary_sensor` zeigt „Open“/„Closed“ für Türen und Fenster,
„Detected“/„Clear“ für Bewegung und Anwesenheit und sonst „On“/„Off“.

Zustände werden übertragen: Das Panel abonniert die Entitäten der angezeigten
Seite (`subscribe_entities`) und zeigt eine Änderung, sobald Home Assistant
sie meldet. Eine Änderung des Dashboards des Panels in Home Assistant lädt die
Seite neu. Eine Änderung eines anderen Dashboards lädt sie nicht neu.

## Bilder: Kameras und Image-Entitäten

Eine Kachel einer `camera`- oder `image`-Entität funktioniert wie die Kachel
eines openHAB-Image-Elements (siehe
[Bild](sitemap_de.md#bild-eine-türklingel-oder-eine-kamera)): Sie zeigt den
Namen und „View“, und ein Tippen öffnet das Bild so groß, wie der Bildschirm
es zulässt. Ein Tippen auf das Bild ruft es erneut ab.

Das Panel ruft das Bild über unverschlüsseltes HTTP ab, neben dem WebSocket,
mit dem Zugriffstoken als Bearer-Token:

| Entität | Anfrage |
| --- | --- |
| `camera` | `GET /api/camera_proxy/<entity>?width=<w>&height=<h>` |
| `image` | `GET /api/image_proxy/<entity>` |

Das Panel decodiert das Bild, während es ankommt, und verkleinert es auf
höchstens die halbe Bildschirmgröße (im Querformat etwa 160x92), genauso wie
in einem openHAB-Build. Ist der größte freie Heap-Block dafür zu klein,
fragt das Panel ein kleineres Bild an: auf dem ArduiTouch mit BLE und MQTT
ist die Box 120x69 oder 90x51. Das Bild füllt eine Seite dieser Box: Ein
Bild mit 150x103 wird in der kleinsten Box mit 74x51 angezeigt. Ein
Baseline-JPEG wird am besten angezeigt. Für ein progressives JPEG und ein PNG
gelten die Einschränkungen, die
[Image](sitemap_de.md#bild-eine-türklingel-oder-eine-kamera) beschreibt: ein
progressives JPEG höchstens mit einem Achtel seiner Größe, ein PNG nur, wenn
bis zu 32 KB Heap frei sind. Kann ein Bild nicht angezeigt werden, zeigt die
Kachel „No picture“, und die serielle Konsole nennt den Grund.

- **Kamera**: `width` und `height` lassen Home Assistant das JPEG der Kamera
  vor dem Senden verkleinern. Home Assistant verwendet seine Skalierungsfaktoren
  von 7/8 bis 1/8 und hält das Bild mindestens so groß wie die angefragte
  Größe. Das verkleinerte Bild ist ein neues Baseline-JPEG, auch wenn die
  Kamera ein progressives sendet. Das progressive JPEG der Demo-Kamera
  (600x410, 44 KB) kommt als Baseline-JPEG mit 225x154 (11 KB) an. Ein Bild,
  das kleiner als 8/7 der angefragten Größe ist, wird nicht verkleinert und
  kommt so an, wie die Kamera es sendet. Eine PNG-Kamera wird nie verkleinert.
- **Image-Entität**: Home Assistant sendet das Bild so, wie es gespeichert
  ist. Ein Baseline-JPEG ist die beste Wahl.

Ein geöffnetes Kamerabild wird alle 10 Sekunden erneut abgerufen, wie es die
Bildkarten von Home Assistant selbst tun. Der Zustand einer Image-Entität ist
die Zeit ihres letzten Bildes; ihr Bild wird deshalb erneut abgerufen, wenn
sich dieser Zustand ändert.

Während das Panel ein Bild abruft, liest der Connector keine
WebSocket-Nachricht. Die Nachrichten warten im Socket, bis das Bild fertig
ist, und ein Klingeln in dieser Zeit erscheint danach. Die Dauer hängt von
den Pixeln des Bildes ab, nicht von seiner Dateigröße: siehe
[Ressourcen auf dem Panel](#ressourcen-auf-dem-panel). Geben Sie einer
Image-Entität ein Bild in Kameragröße, kein Foto mit mehreren Megapixeln.

## Türklingel

Wenn die Klingel-Entität klingelt, wird das Panel aktiviert, spielt einen
Klingelton ab und zeigt das Bild der Kamera- oder Image-Entität über dem
aktuellen Bildschirminhalt, wie in einem openHAB-Build (siehe
[Türklingel](configuration_de.md#türklingel)). Bei einem weiteren Klingeln
während der Anzeige wird das Bild erneut abgerufen. Eine Berührung hält das
Bild offen.

| Einstellung | Standardwert | Beschreibung |
| --- | --- | --- |
| Ring entity | | Die Entität, die klingelt. Leer schaltet die Türklingel aus. |
| Camera entity | | Die `camera`- oder `image`-Entität mit dem Bild der Türklingel. |
| Show picture for | 30 | Sekunden, bis das Bild wieder verschwindet. 0 lässt es offen, bis die Zurück-Leiste getippt wird. |

Auf dem Panel stehen diese Einstellungen im Abschnitt **Home Assistant**
unter den Feldern des Servers. `config.json` speichert sie als
`doorbell_ring`, `doorbell_image` und `doorbell_show` im Abschnitt
`homeassistant`.

Was ein Klingeln ist, hängt von der Domäne der Klingel-Entität ab:

| Domäne | Ein Klingeln ist |
| --- | --- |
| `event` (zum Beispiel `event.front_door_ding` mit der Geräteklasse `doorbell`) | jeder neue Zustand. Der Zustand ist die Zeit des letzten Ereignisses. |
| `button`, `input_button` | jeder neue Zustand. Der Zustand ist die Zeit des letzten Drückens. |
| `binary_sensor`, `input_boolean`, `switch` und jede andere Domäne | der Wechsel zu `on`. Eine Entität, die `on` bleibt, klingelt einmal. |

Ein Wechsel zu `unavailable` oder `unknown` klingelt nie. Eine
`event`-Entität, die nach einem Neustart von Home Assistant mit ihrer alten
Zeit aus `unavailable` zurückkommt, klingelt ebenfalls nicht.

Die Klingel-Entität muss nicht auf dem Dashboard stehen. Das Panel abonniert
sie mit einem eigenen `subscribe_entities` über die eine WebSocket-Verbindung,
solange eine Klingel-Entität eingestellt ist. Das braucht keine zweite
Verbindung und keinen eigenen Puffer. Ein Klingeln, während das Panel keine
Verbindung zu Home Assistant hat, geht verloren.

## Icons

Home Assistant liefert keine Icon-Bilder. Das Panel zeichnet die Icons seines
eingebauten Satzes (siehe [Icon-Satz](icon-set_de.md)): nach Domäne und
Geräteklasse der Entität (eine Lampe, ein Temperatursensor, ein Garagentor),
mit dem Zustand, wo der Satz Varianten hat (Lampe an oder aus, Dimmstufe,
Rollladenposition). Das `icon` einer Karte wird verwendet, wenn es einer der
gängigen `mdi:`-Namen ist, die das Panel kennt (`mdi:lightbulb`,
`mdi:television`, `mdi:sofa`, ...). Ohne eingebauten Satz zeigen die Kacheln
das Platzhalter-Icon.

## Grenzen

- Nur unverschlüsseltes HTTP und WebSocket, kein TLS.
- Sechs Kacheln pro Seite, drei Uhr-Elemente. Karten nach der sechsten Kachel
  werden nicht angezeigt.
- Bilder: höchstens die halbe Bildschirmgröße. Ein progressives JPEG wird
  höchstens mit einem Achtel seiner Größe angezeigt, ein PNG braucht bis zu
  32 KB freien Heap, ein Interlaced-PNG wird nicht angezeigt. Kein
  Live-Stream.
- Sichtbarkeitsbedingungen: höchstens 24 Bedingungsknoten, 384 Byte für
  Entitäts-IDs und Werte, 16 verfolgte Karten und 6 Entitäten pro Seite,
  `and`, `or`, `not` höchstens 4 Ebenen tief verschachtelt. Eine Bedingung
  jenseits dieser Grenzen ist erfüllt: Ihre Karte wird angezeigt. Das Panel
  protokolliert dann `visibility: ... N over the limits`. Die
  Ansichts-Eigenschaft `visible` (Benutzer) wird nicht gelesen.
- Kartenfunktionen (etwa ein Helligkeitsregler in einer `tile`-Karte) und
  Kartenfarben werden nicht gelesen.
- Höchstens acht Ansichten erhalten Link-Kacheln auf der Startseite.
- Objekte und Arrays, die tiefer als zehn Ebenen verschachtelt sind (von der
  Ansicht aus gezählt), werden weggelassen: zum Beispiel das `target` einer
  Aktion in einer `tile`-Karte in zwei Stacks in einer Section. Das Panel
  schreibt `dashboard view N: K values deeper than 10 levels left out` ins
  Log und zeigt den Rest der Ansicht.
- Eine Ansicht darf beliebig viele Karten haben: Das Panel liest eine
  Ansicht Karte für Karte. Eine einzelne Karte der Ansicht muss mit den
  Karten in ihr in den JSON-Pool des Panels passen. Eine Karte, die nicht
  passt, lässt die Seite scheitern: Das Panel zeigt die Meldung für eine
  fehlgeschlagene Seite und schreibt `a card does not fit the pool` und
  `dashboard view 0: NoMemory` ins Log. Das betrifft einen Stack oder ein
  Grid mit vielen Karten oder eine `entities`-Karte mit sehr vielen Zeilen;
  auf dem ArduiTouch fasste der Pool eine ganze Ansicht mit 45
  `tile`-Karten. Teilen Sie eine solche Karte auf.
- Die Meldung für eine fehlgeschlagene Seite lautet weiterhin
  „SITEMAP ACCESS FAILED“, wie in einem openHAB-Build.

## Ressourcen auf dem Panel

Jeder Seitenaufbau schreibt eine Logzeile auf die serielle Konsole:

```text
I (15286) connector: page "ha:ohez-panel": 6 tiles, stack low water 2220, pool peak 1980 of 7601
```

- **stack low water**: die wenigsten Bytes, die seit dem Start auf dem Stack
  des Connector-Tasks frei waren. Der Stack hat 6144 Byte.
- **pool peak**: das Maximum, das der JSON-Pool während des Seitenaufbaus
  belegt hat, und die Größe des Pools. Der Pool ist der Teil des
  12-KB-Arbeitspuffers, den die Seite frei lässt. Er nimmt jeweils eine
  Karte der Ansicht auf und danach die Zustände der Entitäten der Seite; der
  größte dieser Teile bestimmt also den Wert.

Gemessen auf einem ArduiTouch 2.4" (Commit 8bb8b2f, Home Assistant 2026.11.1
mit der Demo-Integration, über WLAN, BLE-Scan aktiv, MQTT an):

| Messung | Wert |
| --- | --- |
| Stack low water nach Seitenaufbauten | 2044 bis 2220 Byte frei von 6144 |
| Freier Heap in Ruhe | 41 KB, größter Block 37 KB |
| Freier Heap über 30 Minuten in Ruhe (alle 5 s) | 38,0 bis 41,6 KB, größter Block mindestens 34,8 KB |
| Freier Heap beim Seitenaufbau (niedrigster Messwert) | 32,4 KB, größter Block 24,6 KB |
| Pool peak: Ansicht mit 7 / 24 / 45 Karten, als ganze Ansicht gelesen | 1980 / 4872 / 6564 von 7601 Byte (gilt nicht mehr: siehe unten die Tabelle zum Lesen Karte für Karte) |
| Dashboard mit 5 Ansichten und 120 Kacheln, `lovelace/config` 17,2 KB | wird geladen |
| Letzte Ansicht eines 17,3-KB-Dashboards, nach vier Ansichten mit 30 Karten | wird geladen |

Die Heap-Werte stammen aus `GET /api/status`, abgefragt alle 100 ms. Ein
Seitenaufbau kostet kurzzeitig etwa 9 KB Heap. Ohne MQTT hat das Panel etwa
8 KB mehr freien Heap, ohne BLE etwa 20 KB mehr.

Bilder und Türklingel, gemessen auf demselben Panel (diese Änderung vor dem
Rebase auf `next` mit den Review-Korrekturen;
Dashboard `ohez-door` des Bench, jedes Bild geöffnet durch ein Klingeln von
`input_boolean.doorbell`):

| Bild | Kommt an als | Angezeigt mit | Klingeln bis Bild |
| --- | --- | --- | --- |
| `camera.demo_camera`, progressives JPEG 600x410 | 150x103 Baseline (von Home Assistant verkleinert) | 50x35 bis 75x51 | 0,2 bis 0,3 s |
| generische Kamera, JPEG 4000x3000 (1,6 MB) | 500x375 Baseline (von Home Assistant verkleinert) | 84x63 | 0,5 s |
| Image-Entität, Baseline-JPEG 640x480 (14 KB) | wie gespeichert | 92x69 | 0,4 s |
| Image-Entität, Baseline-JPEG 1920x1080 (39 KB) | wie gespeichert | 67x38 | 1,5 s |
| Image-Entität, Baseline-JPEG 4000x3000 (1,6 MB) | wie gespeichert | 91x69 | 20 s |
| PNG-Kamera, progressive Image-Entität | | „No picture“ | |

Die Größen sind die ganzzahliger Faktoren, mit denen diese Messung noch
arbeitete: Das Bild mit 150x103 kam in einer Box von 90x51 mit 50x35 heraus,
um den Faktor drei. Inzwischen verkleinert sich ein Bild um einen beliebigen
Faktor, und dieselbe Box ergibt 74x51 (berechnet, nicht auf dem Panel
gemessen). Auch ein PNG und ein progressives JPEG werden inzwischen
dekodiert. Beides ist auf dem Panel nicht gemessen.

Diese Tabelle stammt von der Firmware, die ein Bild nur um ganzzahlige
Faktoren verkleinerte und nur Baseline-JPEG las. Die Größen unter „Angezeigt
mit“ sind jetzt größer, und die letzte Zeile gilt nicht mehr. Beides wurde
noch nicht auf einem Panel gemessen.

| Messung | Wert |
| --- | --- |
| Stack low water nach Seitenaufbau und Bildanfragen | 2140 von 6144 Byte frei (eine Bildanfrage geht nicht tiefer als ein Seitenaufbau) |
| Freier Heap beim Decodieren eines Bildes (niedrigster Messwert) | 11,2 KB, größter Block 7,4 KB |
| Freier Heap in Ruhe nach den Tests | 36,7 bis 40,0 KB, größter Block 32,8 bis 36,9 KB |
| Klingeln während eines Seitenaufbaus, Seitenaufbau während eines Klingelns | beides erledigt; das Ereignis des Klingelns wird während des Seitenaufbaus gelesen |
| `event`, `input_boolean` als Klingel-Entität | klingelt |

Wiederholt nach dem Rebase auf `next` (23e865d; MQTT-Discovery aus,
sonst dieselbe Konfiguration):

| Messung | Wert |
| --- | --- |
| `event`, `input_boolean`, `input_button` als Klingel-Entität | klingelt; nach einem Wechsel folgt das Panel der neuen Entität |
| Image-Entität, Baseline-JPEG 640x480, durch Klingeln | angezeigt in 64x48, Klingeln bis Bild 0,35 s |
| Freier Heap beim Decodieren eines Bildes (niedrigster Messwert) | 20,2 KB, größter Block 15,9 KB |
| Freier Heap in Ruhe | 38,5 bis 40,0 KB, größter Block 28,7 bis 32,8 KB |
| Klingeln während eines Dashboard-Wechsels | beides erledigt |
| Dashboard `ohez-deep` (eine Karte 11 Ebenen tief) | wird mit 4 Kacheln geladen, ein Wert ausgelassen |
| Stack low water nach allen obigen Schritten | 1948 von 6144 Byte frei (nach der Ansicht `ohez-deep`) |

Die Größe eines Bildes richtet sich nach dem größten Heap-Block. Mit dem
kleineren größten Block ist das Bild kleiner als beim ersten Durchlauf.

Sichtbarkeitsbedingungen, gemessen auf demselben Panel (5f550d6, MQTT und
Discovery an, BLE-Scan aktiv; Dashboard `ohez-cond` des Prüfstands, dessen
Bedingungen ein `input_boolean` und eine `input_number` lesen). Die
Zustände wurden sechsmal in Home Assistant geändert; Heap aus
`GET /api/status` alle 100 ms:

| Messung | Wert |
| --- | --- |
| Erstes Laden der Ansicht | 6 Kacheln gebaut, 3 nach den Zuständen übrig, erneut geladen: 6 Kacheln, 0,17 s später |
| Zustandsänderungen / Neuladen | 6 / 5: die Änderung ohne geändertes Ergebnis (60 auf 55, über 50) lud nichts |
| Änderung bis zur neuen Seite | 0,1 bis 0,85 s |
| Stack low water | 1964 Byte von 6144 frei |
| Pool peak | 3316 Byte von 7601 |
| Freier Heap im Leerlauf, Dashboard ohne Bedingungen | 36,5 KB, größter Block 34,8 KB |
| Freier Heap im Leerlauf, `ohez-cond` (Bedingungstabelle belegt) | 35,4 bis 36,0 KB, größter Block 32,8 KB |
| Freier Heap während des Neuladens (niedrigster Wert) | 27,2 KB, größter Block 24,6 KB |

Lesen einer Ansicht Karte für Karte, gemessen auf einem ArduiTouch 2.4"
(diese Änderung auf 8952d47, verglichen mit der Firmware davor auf
demselben Panel; MQTT und Discovery an, BLE-Scan aktiv, jeder Wert aus
einem Seitenaufbau nach einem Neustart). Die Ansichten mit 7 bis 1000
`tile`-Karten kommen von einem Ersatz für die WebSocket-API von Home
Assistant, die Dashboards des Prüfstands von Home Assistant 2026.11.1:

| Messung | Vorher | Jetzt |
| --- | --- | --- |
| Ansicht mit 7 `tile`-Karten: Pool peak | 1828 Byte von 7601 | 1456 |
| Ansicht mit 45 / 200 `tile`-Karten | NoMemory (pool 7576 of 7601) | lädt, Pool peak 1456 |
| Ansicht mit 1000 `tile`-Karten, `lovelace/config` 135 KB | nicht gelaufen | lädt, 3 s länger als 200 Karten, Pool peak 1456 |
| Dashboard mit 5 Ansichten, vier davon mit 200 Karten | nicht gelaufen | lädt |
| Abschnitt mit 112 Karten, dessen `visibility` nach seinen `cards` steht | nicht gelaufen | lädt, Pool peak 1508 |
| Eine `entities`-Karte mit 300 Zeilen | nicht gelaufen | NoMemory: `a card does not fit the pool (7572 of 7601)` |
| Stack low water, 7 `tile`-Karten | 2220 Byte frei von 6144 | 2124 |
| Stack low water, `ohez-panel` | 2108 | 1996 bis 2012 |
| Stack low water, `ohez-cond` | 2076 | 1900 |
| Stack low water, `ohez-deep` (eine Karte 11 Ebenen tief) | 1836 | 1692 |
| Pool peak, `ohez-cond` | 3316 Byte von 7601 | 1820 |

Das Lesen Karte für Karte kostet 100 bis 180 Byte Stack. Der Pool peak
einer Ansicht hängt nicht mehr von der Zahl ihrer Karten ab; übrig
bleiben die größte Karte und die Zustände der Entitäten der Seite.

Die anderen Boards (ArduiTouch 2.8", Lanbon L8, Cheap Yellow Display) haben den
Home-Assistant-Build noch nicht auf einem Panel ausgeführt.

