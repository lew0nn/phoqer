# PHOQER development notes

PHOQER is a released C++17/JUCE 8 MIDI instrument. The project separates a
framework-neutral synthesis engine from its JUCE host and editor adapters.

## Architecture

`PhoqerEngine` owns eight voices (plus the ones KYRAX's NITRO adds), sample-accurate MIDI dispatch, character
selection, room processing, output gain with a lookahead limiter, and lock-free telemetry.
It has no JUCE dependency. `PhoqerAudioProcessor` translates JUCE audio, MIDI, parameters,
and state into that core without allocation or string lookup in the sample-processing path.

## Synthesis

Voices use formant-wave-function (FOF) synthesis. Each formant is built from grains
triggered once per fundamental period, where a grain is a damped sinusoid with a
raised-cosine attack skirt. A grain is run as a complex rotation with a decaying radius,
never as a call to `sin` and `exp`.

Bandwidth is the only pole parameter, so Q is never a coefficient and the resonator is
stable at any Q, however narrow a formant is made.

Grains overlap heavily: a 34 Hz bandwidth decays over about 66 ms, so at 640 Hz roughly 43
grains would sound at once. Holding that many oscillators is unnecessary. Once a grain leaves its
attack skirt it is a pure exponential sharing the band's pole, and the recursion is linear,
so every tail-phase grain sums into one accumulator per band. Only grains still inside the
skirt need their own state, and eight slots cover the whole keyboard. The tail is a
recursion rather than a buffer, so it is never truncated.

A narrow formant only speaks when a harmonic lands inside it, so each band carries a
`harmonicLock` weight that pulls its centre onto a harmonic of the played note. The
harmonic is chosen once per note, so the formant never hops between overtones while the
pitch moves.

All three characters are data: `Source/Core/CharacterPreset.h` holds one
table entry per character with five formant bands, pitch contour, ADSR, noise ratio,
jitter, shimmer, period-doubling probability, wobble, flutter and onset shape, derived
from measurements of the reference recordings and then tuned by ear. Adding a character
is a table entry.

Note lifetime belongs to the amplitude envelope alone. A held key, or the sustain pedal,
sustains indefinitely; the modes (`modeMotion` in `SealVoice.cpp`) only move pitch,
level, vowel and attack inside the note, in time with the host tempo. Each voice
captures its character preset at note-on, so changing CHARACTER affects only new notes and
never cuts a held one.

The editor uses APVTS attachments for controls. A 60 Hz timer reads the waveform ring,
meter atomics, and normalized face telemetry. The audio callback never calls UI,
filesystem, or message-thread code.

Stable parameter IDs are `boom`, `air`, `bark`, `vowel`, `space`, `tide`, `detune`,
`output`, `character`, `behavior`, `glide`, `attack`, `release`, `honkSpeed`, `barkSpeed`, `room`, `roomLength`,
`roomTone`, `roomWidth` and `roomDuck`. The standalone app adds `standaloneTempo`,
`metronomeEnabled`, `metronomeVolume`, `metronomeBeats`, `metronomeAccent`, `metronomeSound` and
`countIn`; these are not automatable and presets never touch them. Sessions saved before a
parameter existed load it at its default. The `space` ID is displayed as REVERB. CHARACTER
0 is BURP, the default. Visual
identity is derived from `character` and is not stored as an independent parameter.

## Rooms

CAVE is the engine's own reverb (`FdnSpace`), sample for sample what older sessions were made with. The other rooms are
`RoomReverb`: a tail of shaped noise made in code, no recordings, played by `RoomConvolver`, which spreads its transforms
over many small steps so that no block costs much more than another. A new tail is made on a
background thread. For another room, the old one fades out first and the new one then hears the sound fade in.

The pictures in `resources/ui/Rooms` are packed by `PHOQERRoomPack` and read by `RoomFiles.h` and `DotCode.h`. `RoomMotion`
moves them, and `Pace.h` decides when AUTO turns the movement down. `PHOQERRoomLab` measures the rooms' level and cost.

## Validation

`Source/` holds only what ships in the plugin; every check, study and test tool lives in `Tests/`.

Build and run `PHOQERCoreSanity` for offline engine checks. It asserts, among other
things, that all three characters are audible and sonically distinct, that the five modes differ,
that a held note still sounds after nine seconds and stops after release, and that the
sustain pedal holds a released key until the pedal comes up.

`PHOQERSoundPrint --check Tests/SoundPrints.txt` fails when the sound changes: it renders
every built-in voice in every mood on fixed notes and compares level and eight tone bands, frame by frame,
within 0.01 dB (0.05 on Apple Silicon, which rounds differently). After a sound change has been approved by ear, `--write` stores the new prints.

`PHOQERLevels --check Source/Voice/LevelTables.h` fails when a mood is more than 0.5 dB louder or quieter
than CALL (BS.1770 K-weighted, loudest 400 ms, notes 48/55/62 at the defaults); `--write` rewrites the
built-in rows from the measurement.

`PHOQERPerformanceSanity` checks chords and ALL NOTES OFF, GLIDE (timing, and that chords don't glide), the pitch-bend endpoints, smoothing
completion, and the limiter's stereo ceiling and reported latency across the sample-rate and
block-size matrix. The lookahead limiter keeps its smoothed attack but bounds the gain by the
outgoing delayed sample, so an abrupt transient cannot overshoot the ceiling.

With `PHOQER_BUILD_VISUAL_ACCEPTANCE=ON`, `PHOQERPluginChecks` checks session recall, editor
reopening, that preset files cannot change OUTPUT, GLIDE in presets and old sessions, that the
standalone-only settings are not automatable, MIDI overflow, PANIC, all notes off and all sound off per channel, that closing never waits for a room or hangs on a busy processor, that a room change under a held note makes no click, RELEASE, the speeds of HONK and BARK, the rooms, and the metronome (timing across
rates and block sizes, tempo changes, volume, sounds, accent, and a count-in that REC does not record); given an output
folder it also runs the 160-case preset audit and exports WAV excerpts. With
`PHOQER_BUILD_HOST_CHECKS=ON`, `PHOQERVst3HostChecks <bundle> <report.json>` loads the built
VST3 in a JUCE host and checks MIDI controllers, stop messages per channel, ATTACK, playing while the window and the knobs move,
recall, instance isolation, editor recreation, host tempo and a 300-case character/mode/rate/block
matrix. On a Mac, `AudioUnit:Synths/aumu,Phqr,Lwnx` as the bundle runs the first three on the AU. Neither replaces listening in a real DAW.

Validate the complete VST3 bundle with Steinberg's validator before distributing it. Test
VST3 and Standalone at 44.1, 48, 88.2, and 96 kHz with block sizes including 32, 64, 128,
512, and 1024.

The build directory must not contain parentheses. JUCE's Windows binary-data
generator is passed through MSBuild command files and fails with exit code 9009 otherwise,
which affects the plugin targets but not `PHOQERCoreSanity`. The source folder itself may
contain them.

## Licensing

Original PHOQER material is `AGPL-3.0-only`. JUCE 8.0.17-security is used under its AGPLv3 option.
Third-party components retain their own notices; see `THIRD_PARTY_NOTICES.md` and
`vendor/JUCE/LICENSE.md`.
