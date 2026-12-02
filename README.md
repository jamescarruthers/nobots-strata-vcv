# Nobots Strata for VCV Rack

A VCV Rack 2 version of the Nobots Strata multi-channel sequencer: eight stored
voltages read by three independent channels. Each channel has its own clock,
reset, direction, random, start and length controls, and its own CV level.

![panel](res/Strata.svg)

## Controls

### Steps (left)

| Control | Function |
|---|---|
| Fader 1–8 | Stored voltage for the step |
| Toggle | Left (×) mute: the step plays but sends no gate. Centre (↺) skip: channels jump over the step. Right (●) on. |
| RGB LED | Shows which channels point at the step: red = channel 1, green = channel 2, blue = channel 3 |

### Per channel (middle and right)

| Panel | Spec | Function |
|---|---|---|
| CLK jack | J1 | Clock. In Gate mode every gate clocks the channel. In CV mode it sets the speed of an internal clock; unpatched it reads 5 V. |
| CLK DIV knob | K1 | Gate mode: left of noon divides (÷2 … ÷8), right multiplies (×2 … ×8). CV mode: internal clock rate, 0.25–16 Hz with 2 Hz at noon. |
| DIV jack | J2 | Added to the CLK DIV knob: −5 V to 0 V divides, 0 V to +5 V multiplies |
| RST jack | J3 | Trigger. Returns to the start step. |
| DIR toggle | S2 | Up forward, middle ping-pong, down reverse |
| DIR jack | J4 | When patched, overrides the toggle: high = forward, low = reverse |
| START knob | K2 | Start step, 1–8 |
| START jack | J5 | Added to the knob, 5 V / 8 per step |
| RND STRT jack | J6 | Gate. While high the channel picks random steps within start + length. |
| RND STRT toggle | S3 | Random mode on/off |
| LENGTH knob | K3 | Sequence length, 1–8 (or 9–16) |
| LENGTH jack | J7 | Added to the knob, 5 V / 8 per step |
| OUT trimmer | K4 | CV output level |
| SCALE jack | — | Voltage control of CV output level: 0 V silent, 10 V full. Unpatched = full. |
| CV jack | J8 | Voltage of the current step |
| GATE jack | J9 | Gate for the current step |

The two switches the panel has no room for are in the right-click menu, per
channel:

- **Clock input** (S1): Gate or CV.
- **Length range** (S4): 1–8 or 9–16 steps. Lengths over 8 wrap round the eight
  stored voltages.

The menu also sets the **step voltage range**: 0–5 V (default), 0–10 V or ±5 V.

## Behaviour details

The specification leaves some points open. This is how the module handles them.

- **Output mixing.** An unpatched CV output is added into the next channel's CV
  output, and an unpatched gate output is OR-ed into the next channel's gate
  output. Leave channels 1 and 2 unpatched and channel 3's CV jack carries the
  sum of all three.
- **Normalling.** Channel 2's CLK and RST inputs follow channel 1 when unpatched,
  and channel 3's follow channel 2. The clock passed down is the undivided one,
  so in CV mode channel 1's internal clock can drive all three channels, each
  with its own divide/multiply.
- **Reset timing.** A clock arriving within 1 ms of a reset plays the start step
  rather than moving past it. The first clock after loading also plays the start
  step.
- **Gate length.** Gates last half the step period, measured from the incoming
  clock (after divide/multiply). Until two clocks have arrived, gates last 10 ms.
- **Random** never repeats the current step and never lands on a skipped step.
- **All steps skipped.** The channel holds its last voltage and sends no gates.

## Example patch

[`examples/strata-demo.vcv`](examples/strata-demo.vcv) uses Strata with Rack's
free Fundamental modules:

- An LFO at 4 Hz clocks channel 1. Channels 2 and 3 take the same clock
  through the normalling.
- Channel 1 (red) runs at half speed through all eight steps: a bass line on
  VCO 1 and VCF 1.
- Channel 2 (green) ping-pongs over steps 3–7: a lead line on VCO 2.
- Channel 3 (blue) picks random steps at quarter speed and moves VCF 1's cutoff.
- Both pitch lines are quantised to C minor pentatonic. Step 4 is muted and
  step 7 skipped.
- The two voices go through VC Mixer, whose CV inputs the envelopes drive,
  then a delay synced to the clock.

Open it with File > Open, then choose an output device on the Audio module.
`tools/make_example.py` generates it.

## Building

You need the [VCV Rack SDK](https://vcvrack.com/manual/PluginDevelopmentTutorial) 2.x.

```bash
make RACK_DIR=/path/to/Rack-SDK
```

```bash
make RACK_DIR=/path/to/Rack-SDK install
```

### Releases

`.github/workflows/build.yml` builds the plugin for Linux, Windows and both Mac
architectures on every pull request and every push to `main`. The built
`.vcvplugin` files are attached to each workflow run.

To publish a release, set `version` in `plugin.json`, merge to `main`, then push
a matching tag:

```bash
git tag v2.0.0
```

```bash
git push origin v2.0.0
```

The workflow builds all four platforms, checks that the tag matches
`plugin.json`, and creates a GitHub release with the four files attached.

### Tests

`test/strata_test.cpp` drives the module without a GUI and checks step order,
skip and mute, direction, ping-pong, random, start/length CV, clock
divide/multiply, the CV-mode clock, normalling, output mixing and reset timing.

```bash
make -C test run RACK_DIR=/path/to/Rack-SDK
```

## Panel artwork

`tools/make_panel.py` generates `res/Strata.svg`, the component graphics in
`res/components/` and `src/layout.hpp`. The C++ widget positions come from that
header, so panel and controls cannot drift apart. Rack's SVG renderer cannot draw
text, so the script converts every label to paths.

The panel typeface is Brother 1816, a commercial font. The font files are not in
this repository; put them in `tools/fonts/` (git ignores that folder). Without
them the script falls back to Ubuntu (Ubuntu Font Licence).

```bash
pip install fonttools
```

```bash
python3 tools/make_panel.py tools/fonts
```
