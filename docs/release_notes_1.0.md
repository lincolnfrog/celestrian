# Celestrian 1.0

> Status: **draft** (2026-12-31) — the text for the GitHub release. It
> describes the app with PRs 21 to 26 in it.

Celestrian is a loop recorder that grows into a song. There is no tempo
to set and no click: play something, and its length becomes the bar that
everything else locks to.

**Record.** Press `R` and play. Trim the first loop and it sets Q, the
grid for the rest. If it was eight bars long, say so, and Q is one bar.
Record a whole drum kit as one take, line its mics up, and let Pocket
find the best loop in a long take.

**Shape.** Loop any part of a take, cut it, or let it play once per
cycle. Keep every take and build the best one out of pieces. Undo
everything.

**Play.** A built-in synth with eight dials and an arpeggiator locked to
your loop. Your own VST3 plugins, and Audio Units on macOS. Compressor,
EQ and echo on every track and group.

**Arrange.** Lay the parts out in the sequencer, or switch Record on and
perform the song on the pads; it plays back as you played it.

**Finish.** One master control for level, tone and glue, a loudness
report, and a bounce to WAV that matches what you heard.

## Getting it

- **macOS 12 or later**, Apple Silicon or Intel: unzip, drag Celestrian
  to Applications.
- **Windows 10 or later**, 64-bit: run the installer. An interface with
  an ASIO driver gives you all its inputs at once.

Use headphones or an interface, and run the latency calibration in
Preferences before your first overdub.

## Know before you start

- A session opens only at the sample rate it was recorded at. Celestrian
  tells you which one to set.
- Celestrian keeps the project on disk as you work, in the projects
  folder shown in Preferences.
- Tracks through plugins that add delay are not lined up with the others
  on playback.

Celestrian is free software under the AGPLv3.
