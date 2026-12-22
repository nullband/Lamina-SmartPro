# Lamina for the TrimUI Smart Pro

A floor-based path sequencer: draw lines on a dot grid, place notes and gates, and pulses travel along them to play. Floors stack, linked by rings. Built-in 16-channel synth.

![screen](docs/screen.png)

## Please read first: shared as-is

A hobby project given away to use, learn from and change. **No support, no updates, no promise it will work on your device.** The code is open so you can fix it and share your own version. Please don't expect replies to questions or requests.

## Install

Made and tried on the **TrimUI Smart Pro running Knulli**. Other handhelds are untested.

1. Download the zip from the **Releases** page and unzip it.
2. Copy `Lamina_iOS.sh` and the `lamina_ios` folder into `/userdata/roms/ports/` on the card.
3. Refresh the Ports list and start it.

Build it yourself: `./build.sh` (computer, for trying it) or `./build.sh arm` (handheld). Needs SDL2, plus zig for the handheld.

## Buttons

| Buttons | What it does |
|---|---|
| D-pad / left stick | move the cursor (the stick moves freely, for freehand) |
| A | hold, move and let go to draw; tap to place the current tool |
| B | erase (hold B and move) |
| L1 / R1 | previous / next tool |
| L2 / R2 | floor down / up (R2 on the top floor offers a new floor) |
| L1 + R1 | stack view (D-pad turns it, A resets) |
| X | the tool's option (R2 + X second option, L2 + X clear walls) |
| Y | undo (Y + X redo) |
| Start | play / stop |
| Select | patches (L2 + Select: mixer) |
| Menu | setup: timing, pitch, channel and sound |
| L2 + R2 + Start | quit |

`examples/` has four demo songs.

## ON AIR

**Menu > Go live on NULLBAND** sends the synth's sound live to [NULLBAND](https://nullband.org), a public, anonymous stream. **Anyone can hear it.** It asks before going live.
