# Bimba-Tune

Hard-tune vocal plugins (VST3, Windows x64) for FL Studio: Bimba-Tune, Bimba-Key and Bimba-Tone.
Open source under the AGPL-3.0; pull requests welcome, see `CONTRIBUTING.md`.

## Install with the setup file

Download `Bimba-Setup.exe` from <https://github.com/2cey/bimba-plugins/releases/latest> and run it.
Windows warns about an unknown publisher (the file is not code signed): click **More info**, then
**Run anyway**. It installs all the plugins. With **Update the plugins automatically** ticked, a
background task checks every few hours and installs new versions by itself with administrator
rights, never while FL Studio
has a plugin loaded. Uninstall from Windows **Installed apps**.

## Release a new version

```powershell
powershell -ExecutionPolicy Bypass -File release.ps1 1.0.1 -Publish
```

It builds, tests, makes the installer, signs it and uploads it. Back up
`%USERPROFILE%\.bimbatune-signing\private-key.xml`: installed copies only accept releases signed
with it. Anyone who gets that file can push programs to every installed copy.

## Install in FL Studio

1. Copy the `Bimba-Tune.vst3` folder from `build\BimbaTune_artefacts\Release\VST3\` to
   `C:\Program Files\Common Files\VST3\` (Windows asks for admin permission).
2. In FL Studio: **Options > File settings > Manage plugins**.
3. Turn on **Verify plugins**, then click **Find installed plugins**.
4. On your vocal mixer track, click an empty effect slot and pick **Bimba-Tune**.

## Quick start

- The default preset is **MAX ROBOTIC**: Speed 0 ms, Amount 100%, Vocal Chain 100%.
- Set the key with the **KEY** badge. A wrong key is the usual reason it sounds wrong.
- Deep voice: set **Voice Range** to **Low voice**. Mid voice cannot follow notes under 100 Hz.
- **LIVE** for recording (10.5 ms latency on Mid, 14.8 ms on Low). **QUALITY** for mixdown (80 ms,
  compensated by FL).
- Double-click resets a knob. Ctrl-drag moves it finely.

## Vocal chain

One plugin on the raw vocal track: noise gate, flanger, two EQs, de-esser, compressor, loudness glue,
ping-pong delay and limiter, after the tune. No distortion effect. **VOCAL CHAIN** (under the MAX
badge) sets how much; 0% is plain hard tune. **GATE**, **FLANGER** and **DELAY** are on the left.
The delay follows the project tempo.

**LEARN VOICE:** click it, then play or record 10 seconds of the take with some pauses. It sets the
gate from your background noise, the level from how loud you are, the voice range from your pitch
and a small EQ correction. Click it again for a new microphone or room.

Remove your own EQ, compressor, limiter and delay from the mixer slot, or they act twice.

## Bimba-Key (key, BPM and detune)

A second plugin, `build\BimbaKey_artefacts\Release\VST3\Bimba-Key.vst3`, installed the same way.
Put it on the beat's mixer track and press **LISTEN** (first result after 5 seconds, stops by itself at 8),
or drop the beat's WAV or MP3 on it. It shows the key, two other likely keys, the BPM with its half
and double, and the detune in cents from A440 (type that into Bimba-Tune's **Detune**). The audio
passes through unchanged.

## Bimba-Tone (centre a whole vocal)

A third plugin, `build\BimbaTone_artefacts\Release\VST3\Bimba-Tone.vst3`, installed the same way.
It does what FL's NewTone does with snap to scale, variation and transition at zero and centre at
maximum: every sung note is held dead flat and note changes are instant.

1. Drop your whole vocal file on the plugin, or click **OPEN VOCAL**.
2. Pick the key and scale. Click any note button to turn that note off or on.
3. **PLAY** previews it. **HEAR ORIGINAL** switches to the dry take.
4. Drag **DRAG TO PLAYLIST** into the playlist, at the same start as the dry vocal. The result has
   the same length. A plain click shows the file in Explorer instead.

Exports go to `Documents\Bimba-Tone` and are never overwritten. **Voice range** works as in
Bimba-Tune: Low voice reaches 70 to 350 Hz. It adds no tone, reverb or compression.

## Find the key of a beat

Either drop the beat's WAV or MP3 onto the plugin, or route the beat to the sidechain (below),
play it and click **LEARN KEY**. It listens for 12 seconds and offers three keys with a confidence
figure. Nothing changes until you click one. It can also set Detune to match the beat's tuning.

If dropping a file does nothing, turn on **Accept dropped files** in the plugin window's
wrapper settings.

## Sidechain the beat

1. Put Bimba-Tune on the vocal mixer track.
2. Select the **beat** mixer track.
3. Right-click the send switch at the bottom of the **vocal** track and pick
   **Sidechain to this track**.
4. In the Bimba-Tune window open the wrapper settings (gear icon) > **Processing** >
   **Connections**.
5. Right-click the second input (the sidechain) and pick the beat track.

## Lock the pitch with MIDI

1. In the Bimba-Tune wrapper settings, set **MIDI > Input port** to a number, for example 1.
2. In the Channel Rack add **MIDI Out**, and set its **Port** to the same number.
3. Draw notes in the MIDI Out piano roll. While a note is held, the voice goes to that note.

## Record with low latency

1. **Options > Audio settings**: pick your interface's own **ASIO** driver and a small buffer
   (128 or 256 samples). FL Studio ASIO adds latency.
2. On the vocal mixer track, choose your microphone in the **Input** menu.
3. Keep Bimba-Tune in **LIVE** mode and remove other plugins that report latency while recording.
4. The **Recording Pickup** selector in front of the Input menu decides what gets recorded:
   post-effects keeps the tune on the take, the direct input keeps it dry.
5. Arm the track and record.

## Presets

| Preset | What it does |
|---|---|
| MAX ROBOTIC | Instant snap, no humanize |
| Wide Hook | Instant snap plus Wide 60% |
| High Formant | Formant +4 |
| Deep Demon | Formant -5, octave-down voice |
| Harmony Stack | 3rd up, 5th up, octave down, Wide 35% |
| Slightly Human | Speed 35 ms, Humanize 40% |

Every preset puts Vocal Chain at 100%. Presets leave key, scale, range, mode, gains and the learnt
voice alone.

## Build from source

Needs Visual Studio (or Build Tools) with C++, and internet access on the first build (JUCE is
downloaded). One command:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

It builds both plugins with Standalone apps, the command-line renderer and the test programs, then
runs the tests. The renderer: `build\Release\bimbarender.exe in.wav out.wav --key C --scale minor`.

## Known problems

- **Key detection is a guess.** On 13 beats whose key was in the file name, the first suggestion
  was right 7 times and one of the three was right 10 times. Check by ear.
- **Wide and harmony settings are not measured from the references.** No doubles or harmonies
  could be detected in the reference stems, so those defaults were set by design.
- **Note changes measured 22 ms on a real take**, against 20 ms for an instant step through the
  same measurement. The references read 2 to 14 ms.
- **Breathy, creaky or very quiet parts pass through untuned.** On one real take 95% of held
  frames landed within 5 cents.
- **Changing Voice Range or Live/Quality while audio runs** leaves a short gap.
- A dropped beat file is read while the window waits, up to about the first 90 seconds.
- **Tempo can read double or half.** A 92 BPM beat reads 184. Bimba-Key shows both.
- **The tempo finder expects a steady beat** and was tested on synthetic drums and the named beats.
- Windows x64 only.

## Privacy of references

Reference audio stays in `references/` (ignored by git). None of it is in the plugin, presets or
build.
