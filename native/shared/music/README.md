# Music core and sound

`music_core` is the portable part of `native/macos/BufferMusicTheory.swift`, `BufferMusicRhythm.swift`, `BufferMusicSession.swift` and the key routing of `BufferMusicPlugin.swift`: keyboard map, chord names, drum patterns and fills, two loop tracks, tempo, meter, transposition. It receives keys and time and returns events. `music_synth` plays those events; it replaces `BufferMusicAudio.swift` (AudioKit). There is no third-party synthesizer.

## What the platform supplies

- Key events by place on the keyboard, named as in W3C `KeyboardEvent.code` (`KeyQ`, `Digit1`, `Semicolon`), with a monotonic time in seconds. `KeyRouting` says which ones the focused panel keeps.
- On the event `Start`: open the audio device, then `Session::AudioReady(now)` or `AudioFailed(reason)`. On `Stop`: close it.
- `Session::Advance(now)` every 3 ms while `NeedsTimer()`, on the thread that also handles the keys.
- After every call, `TakeEvents()`, each one to `Synth::Post`. The device's callback calls `Synth::Render`; it may be another thread.
- The bytes of `native/macos/Resources/Music/Black_Pearl_4_LV2.sf2` for `DrumKit::Load`. The kit is by Glen MacArthur and Robin Gareus, CC BY-SA 3.0 with an exception for music made with it: ship `AVL-README.txt` with it and do not change the samples under the same name.

## Sound

The electronic voice is generated as on the Mac. The sampler's envelope, filter, velocity, pan and interpolation, the limiter's look-ahead and recovery, and the loudness of the room were measured on the Mac's own audio units and rebuilt. Known differences:

- The room is a different algorithm with the same length and energy, so single echoes differ; one held tone can be a few decibels louder or softer.
- Far above full level Apple's limiter goes below its 0.9 ceiling; this one stays at it.
- A voice that is cut (Escape, choke, more than 32 notes) fades for 3 ms.
- `DrumKit` reads only what this kit file uses; loops, envelopes and tuning of other SoundFonts are ignored.

## Tests

`fixtures/music_mac.json` is written by the Swift source itself: seven random sessions, all patterns and fills, every set of notes that has a chord name. `fixtures/music_sound_mac.json` holds samples recorded from the Mac's sampler and the generated waves.

    g++ -std=c++17 -I<nlohmann> music_core_tests.cpp music_core.cpp && ./a.out fixtures/music_mac.json
    g++ -std=c++17 -O2 -I<nlohmann> music_synth_tests.cpp music_synth.cpp music_core.cpp && ./a.out fixtures/music_sound_mac.json ../../macos/Resources/Music/Black_Pearl_4_LV2.sf2

The kit path is optional; without it the comparison of the real drums is skipped.
