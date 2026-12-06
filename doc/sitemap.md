# openHAB sitemaps

The panel builds its touch buttons and graphics dynamically. An openHAB
sitemap on the server defines the structure.

[The openHAB demo](openHAB/README.md) is a sitemap and items to install, with
a picture of every feature described here.

## Supported elements

Sitemaps for the OhEzTouch can contain these elements:

- Colorpicker
- Frame
- Image, on an Image item
- Selection
- Setpoint
- Slider
- Switch
- Text
- Default

A page shows at most six tiles. A sub page shows five, because the first tile
is the way back.

A Colorpicker opens a screen with a swatch and three fields: hue, saturation
and value. Each field shows the colours it reaches with the other two held
where they are, and the fields recolour as you drag. The new colour is sent
when the finger lifts. **Off** sends `OFF`, and **Full** sends the colour at
full brightness.

A Slider moves in its `step` and sends the value in the step's precision:
`50` for a step of 1, `21.5` for a step of 0.5. A Setpoint does the same, and
a value that something else set off the step goes back onto it with the next
tap.

A Rollershutter (or a group of them) opens a screen with its position, a
field that sends a position from 0 (open) to 100 (closed) when the finger
lifts, and UP, STOP and DOWN.

A Switch with `mappings` over an item that is not a Switch (a scene, a mode, a
fan level) opens the same screen as a Selection: one button per mapping. So
does `Default` on a Number or String with up to four command options, which
openHAB sends as a Switch.

An Image on an Image item shows the item's picture; see
[Image](#image-a-doorbell-or-a-camera).

Widgets of other types (Chart, Webview, Mapview, Input and so on) are left
out, and so is an Image with `url=` and no item. So is a Switch without mappings over an item that is neither a
Switch, a Rollershutter, a Player nor a group of Switches or Rollershutters,
for example a Switch over a Dimmer. A widget
that a `visibility=[...]` rule hides is left out too, and so is everything in
a hidden Frame. None of them takes one of the six places. When a rule shows or
hides a widget, the panel loads the page again.

An item whose state description is read-only, for example
`{ stateDescription=""[readOnly=true] }`, gets a tile that only shows its
state. A tap on it does nothing, even inside a Switch or a Slider.

## Image: a doorbell or a camera

```
Image item=FrontDoor_Snapshot refresh=10000
```

A doorbell or camera binding puts its snapshot into an Image item. The item's
state is the picture itself, so the tile shows the name and the icon and no
picture. A tap opens the picture as large as the screen allows. A tap on the
picture fetches it again, so does `refresh=` (in milliseconds, at most every
two seconds), and so does a new snapshot arriving while it is open.

The panel asks for the picture at `/rest/items/<item>/state` with
`Accept: image/*`, which makes openHAB send the picture itself instead of the
base64 text it stores. The panel decodes it while it arrives and shrinks it
while decoding, to half the screen's size or less, and draws it at twice that.
A 640x480 snapshot ends up 123x92 in landscape: one side of the picture always
fills its box. The picture is soft, but a full-size one does not fit the
memory of a panel without PSRAM. If the binding can deliver a smaller
snapshot, ask it for one: it loads faster and looks no worse.

A baseline JPEG is what a camera sends and what the panel shows best. Two
other kinds of file are shown with limits:

- A **progressive JPEG** is shown at an eighth of its size at most: 80x60 out
  of 640x480, 240x135 out of 1920x1080. The panel reads only the first scans
  of the file. The later scans, which carry the detail, would need the whole
  picture in memory.
- A **PNG** needs up to 32 KB of heap while it is decoded, in pieces of 1 KB,
  and one row of the picture. A panel that has less free shows "No picture",
  and the serial console says `out of memory`. A PNG that is smaller than
  32 KB unpacked needs less. An interlaced PNG and a PNG wider or higher than
  4096 pixels are not shown. Transparent parts are black.

The picture can also open by itself, from any page, when the doorbell rings.
See [Doorbell](configuration.md#doorbell).

## Players

openHAB's Player item carries only the transport: PLAY, PAUSE, NEXT,
PREVIOUS. A binding puts what is playing and the volume on items of their own,
for example Sonos `currenttitle`, `currentartist` and `volume`, or Spotify
`trackName` and `artistName`. Put them in one Frame with the player:

```
Frame label="Music"
{
    Default item=Sonos_Control
    Text    item=Sonos_Title
    Text    item=Sonos_Artist
    Slider  item=Sonos_Volume
}
```

The player's screen then shows the first Text item of its Frame as the title,
up to two more on the line under it, and the first Slider as a volume field
under the transport keys. They follow the server while the screen is open. A
player outside a Frame, or alone in one, gets the transport keys only. The
Frame's items are tiles of the page as well, so they count against the six.

A child block on the player itself (`Default item=... { ... }`) would be the
obvious way to say this, but openHAB's sitemap syntax allows one only on
Text, Group, Image, Frame and Buttongrid.

The player's tile reads "Playing" or "Paused".

## Value labels

A tile shows the label openHAB gives a state where there is one, and the raw
state where there is none. The labels come from the first of these that has
any:

1. the widget's `mappings=[...]` in the sitemap
2. the item's command options
3. the item's state options, for example `Number Mode "Mode" { stateDescription=""[options="1=Comfort,2=Eco"] }`

A Selection offers the same list as its choices. A Number is matched as a
number, so the option `2` matches the state `2.0`. The label is looked up on
the panel. A `MAP(...)` transformation or a date pattern in the label is
applied by openHAB, and a text tile shows the value openHAB formatted.

## Colours

`labelcolor`, `valuecolor` and `iconcolor` work as they do in Basic UI:

```
Text item=Outside_Temperature valuecolor=[<5="#4fc3f7", >25="orange"] iconcolor=[>25="red"]
```

openHAB evaluates the rule and sends the resulting colour. The panel draws the
name, the value or the icon in that colour on top of the theme. The names
openHAB lists (`maroon`, `red`, `orange`, `olive`, `yellow`, `purple`,
`fuchsia`, `pink`, `white`, `lime`, `green`, `navy`, `blue`, `teal`, `aqua`,
`black`, `silver`, `gray`, `gold`) and `#rrggbb` are understood. Anything else
keeps the theme's colour. The colours change with the state.

A widget with `staticIcon=<name>` in place of `icon=<name>` has the same icon
whatever its state. The panel fetches it once, without the state.

## Live updates

The panel follows the page on screen through openHAB's sitemap events. A
changed state, formatted value, colour or visibility reaches the panel
without a page load. If the sitemap file is edited, the page is loaded again.
A server that does not offer sitemap events (older than openHAB 3, or one
that requires a login for them) gets per-item state events instead. Then
colours and visibility change with the next page load.

An item with the tag `ohez-pin` asks for the Item PIN before its tile does
anything. See [PINs](configuration.md#pins).

## Frames

The panel draws no headings. A `Frame`'s items become tiles of the page, in
sitemap order, as if the Frame were not there. Only one level is read: a Frame
inside a Frame is ignored.

### The clock frame

One Frame on the sitemap's **home page** has a job of its own. When its label
matches the **Clock items frame** setting (`Clock` by default), its first
three items go to the clock screen instead of to the page. The clock screen is
what the panel shows when it dims, if **Show time and date when dimmed** is
on. It shows each item's name and value under the time, where the weekday
and the date would otherwise be. The setting **Show icons of clock items**
adds each item's icon.

```
sitemap home label="Home"
{
    Frame label="Clock"
    {
        Text   item=Outside_Temperature label="Outside"  icon="temperature"
        Text   item=Living_Humidity     label="Humidity" icon="humidity"
        Switch item=gLights             label="Lights"   icon="light"
    }

    Group item=gLivingRoom
    Text  label="Bedroom" icon="bedroom" { ... }
}
```

- These items are not tiles. They do not count against the six.
- They are listened for, and polled, only while the clock screen is up.
- The label is compared without its `[...]` part, and case matters.
- A clock frame on a sub page is an ordinary Frame. The panel always goes back
  to the home page when it dims, so that is the only page the clock reads.
- Without a matching Frame, the clock screen shows the weekday and the date.
- The value is formatted the way the tile would show it, with the item's state
  pattern and the mapping of a Switch or Selection.

See [LCD Backlight Dimming](configuration.md#lcd-backlight-dimming) for the
colours and the transition.

## Example

Example sitemap (`oheztouch.sitemap`):

```
sitemap oheztouch label="OhEzTouch Test"
{
    Switch      item=OHEZTOUCH_Switch
    Selection   item=OHEZTOUCH_Switch mappings=[OFF="Off", ON="On"]
    Selection   item=OHEZTOUCH_Select mappings=["SEL1"="Selection 1", "SEL2"="Selection 2", "SEL3"="Selection 3"]
    Default     item=OHEZTOUCH_Player
    Default     item=OHEZTOUCH_Rollershutter

    Text label="Submenu" icon="settings"
    {
        Setpoint    item=OHEZTOUCH_Number label="Setpoint"  minValue=-10 maxValue=10 step=0.5
        Slider      item=OHEZTOUCH_Number label="Slider"    minValue=-10 maxValue=10 step=1
        Text        item=OHEZTOUCH_Number label="Text"
        Colorpicker item=OHEZTOUCH_Color
    }
}
```

Items for the example sitemap:

```
String          OHEZTOUCH_Select        "Selection"         <fan>
String          OHEZTOUCH_String        "String"            <text>
Switch          OHEZTOUCH_Switch        "Switch"            <switch>
Number          OHEZTOUCH_Number        "Number [%.1f °C]"  <temperature>
Color           OHEZTOUCH_Color         "Color [%s]"        <colorlight>
Player          OHEZTOUCH_Player        "Player"            <receiver>
Rollershutter   OHEZTOUCH_Rollershutter "Rollershutter"     <blinds>
```

## Icon sizes

The firmware has a built-in set of classic icons (see
[icon-set](icon-set.md)), so the panel does not fetch them from the server,
whatever size the server's files have. The panel fetches only the icons the
built-in set does not have: your own icons in `$OPENHAB_CONF/icons/classic/`,
and the classic icons that are not in the set. The default set holds 203 of
the 396 classic icons.

For such an icon:

- The PNG file can be up to 12288 bytes. A larger file is refused, and the
  tile shows no icon.
- The picture can be any size. The panel halves it until it is 32 px, as
  long as both sides are even.
- The PNG is decoded in the receive buffer, behind the file itself. A small
  file leaves more of the buffer to the decode, and the decode then needs
  less heap. A 64x64 RGBA icon of 2 KB needs about 10 KB of heap; the same
  picture in a file of 12 KB needs about 20 KB.
- The tile keeps the icon with 16 colours, in the format of the built-in set
  (576 bytes). Line art keeps its look. A photo or a smooth gradient loses
  colours.

So keep your own icons small. A 32x32 icon is the cheapest. Remove metadata
such as colour profiles with ImageMagick:

```bash
convert my_icon.png -strip my_icon.png
```

## Test fixtures

`test/openhab/` holds sitemaps and items for testing against a real server.
See [doc/openhab-fixtures.md](openhab-fixtures.md).
