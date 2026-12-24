# Morse core

Portable part of `native/macos/MorseCode.swift`, `MorseWorkspace.swift` and `MorseSidetone.swift`: alphabet, three speeds, keyer, words and delivery, tape snapshot, side tone; from `MorseInputBarView.swift` only the sizes, the words and the positions on the sweep line.

The platform supplies key events with a monotonic time in seconds, one timer for `Workspace::NextDeadline()` (then `Advance(now)`), a redraw about 30 times a second while `Animating(now)`, storage for the speed id, delivery, and an audio device. Give the workspace's sound callback to `Sidetone::Handle`; the audio callback calls `Sidetone::Render`. The two may run on different threads. Open the device on the first sound and close it `kIdleShutdown` seconds after the last one.

`KeyUp` must see every key-up, also when the focus has moved, or a tone could stay on.

`fixtures/morse_mac.json` is written by the Swift source itself: 900 random steps through the real workspace, every code up to seven symbols, the characters left to the Buffer, and side tone samples at 44.1 and 48 kHz.

Kept as on the Mac: Backspace on a finished word opens it again, and Return alone does not close such a word; the next letter and pause do.

Test: `g++ -std=c++17 -I<nlohmann> morse_core_tests.cpp morse_core.cpp && ./a.out fixtures/morse_mac.json`
