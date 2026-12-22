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

## First five minutes

**Make a sound**

1. Start it. A demo may open: press **Start** to hear it, and Start again to stop.
2. For an empty patch press **Select**, move down to **New**, press **A**.
3. The tool bar is along the top and **Draw** is selected. Hold **A**, press **Right** eight times, let go. That is a path.
4. Press **R1** once (**Pulse**). With the cursor on the end of the path, press **A**. A ring marked `1/1` appears: a pulse starts there every bar.
5. Press **R1** twice (**Note**). Move left along the line and press **A** on a couple of dots.
6. Press **Start**. The pulse runs along the path and plays each note it crosses.

Higher on the grid is a higher pitch. A pulse that reaches a loose end stops there; join paths into loops and junctions to keep it going.

**The tools** (L1 / R1 to pick, A to place, X for the tool's option)

| Tool | What it does |
|---|---|
| Area | drag a box: set the active part of the floor, make walls, or select and copy (X switches) |
| Tile | drag a box to fill it with a path pattern (X pattern, R2 + X size) |
| Draw | hold A, move, let go. X: straight or freehand |
| Pulse | a repeating start point. A again changes the rate: 1 bar, 2 beats, 1 beat, 1/2, 1/4, 2 bars, 4 bars, then removes it |
| Bang | a one-off start: when play starts, or only when you fire it |
| Note | a note on a dot the path passes through. A again removes it |
| Chord | the same, playing a chord (X picks which) |
| Gate | changes a pulse as it passes (X picks the type, see below) |
| Link | a ring that joins this floor to another at the same dot. Draw a path through that dot on both floors |
| Switch | what a junction does: take turns, straight on, or random |
| Erase | remove anything (B also erases, from any tool) |

**Gates:** Block stops the pulse. Bounce turns it back. Door opens and shuts in time. Delay holds it. Chance lets some through. Every 2nd/3rd/4th/8th passes only those. Hold to the beat or bar makes it wait. Transpose and Octave shift its notes, Louder and Softer its volume. Portal jumps it to another portal. Lets 1/2/4/8 through then closes. Flip-flop passes every other one.

**Next:** press **Menu** for pulse speed, key, scale, tempo and the sound of each floor. **R2** on the top floor adds a floor. Save from **Select**.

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
