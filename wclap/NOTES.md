# amsynth

WCLAP port of [amsynth](https://github.com/amsynth/amsynth) 2.0.1, Nick Dowell's virtual analog synthesizer (GPL-2.0-or-later). It is not
an official build.

Build: `scripts/build-port.sh ../amsynth` in `circuit-forge`. No submodules are needed. `wclap/processor.cpp` makes a JUCE plugin of the
synthesizer, the original has none: its plugin formats are written by hand. The 41 parameters have the numbers of its VST2 version, and
the state is its text.

## The editor

The original's own, with its default skin and the 28 banks with 3482 presets. It works on a stand-in processor; values, preset name,
settings and tuning go through the state and the kit's bridge. The banks that a user saves, and which parameters are locked, are kept by
the module and shared between its instances. JUCE's system font is DejaVu Sans here.

## What was changed

- `module.wasm` knows no banks, they are only in the editor: MIDI program changes and bank select do nothing. The original read files for
  them on the audio thread.
- Tuning files (.scl, .kbm) are kept in the state with their text, not only their path.
- A tuning can't silence the synth any more: keys far below the middle one got a pitch of infinity. A file with an empty scale or
  with lines that can't be read is refused, "2" means 2/1, and a keyboard map that fails changes nothing.
- A new tuning or MIDI channel ends the notes that are held, their ends could get lost. So does a reset or a new sample rate.
- Damaged states and banks: values that aren't numbers, unknown parameters, texts that end too early, too many presets. They
  crashed, hung or silenced the original.
- System messages of MIDI are left out: their data was read as notes. "Reset all controllers" (CC 121) lets go of the sustain pedal.
- "All sound off" and a reset clear the whole reverb.
- Creating a bank loaded the current preset again, with everything changed since lost. A bank needs a name now, one without mixed up the menu.
- Nothing is allocated while playing.

## What differs from the original

- No MTS-ESP: it needs a library outside the plugin.
- The menu to assign MIDI controllers is only in the original's standalone version. The default assignment works: CC 1, 5, 7, 71 to 75, 91.
- An LFO with sample & hold and a speed of 0 Hz holds its value, as on ARM. On Intel the original takes a new one with every sample.
- The noise comes from 32-bit random numbers, as in the original's Windows version. Their generator (`src/core/synth/NoiseSource.h`) is
  written anew from a specification, as the original's came from the internet without a licence.
- The reverb is made for at most 192 kHz, above that it gets smaller.

Some presets are named after instruments of others. The names only describe the sound.
