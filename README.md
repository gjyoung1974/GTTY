# GTTY: amateur radio RTTY / PSK modem and terminal

### for PC and Mac (Linux, macOS™, and experimentally on Windows™)

gtty is a GTK4/libadwaita RTTY modem and terminal that supports contest loggers.
It builds and runs natively on Linux and on macOS.      

A Windows build exists and is experimental: see [Windows](#windows-experimental) below.

**User manual: <https://github.com/gjyoung1974/GTTY/wiki>** (source in [`docs/`](docs/index.md), also reachable from Help in the application menu or **Ctrl+F1**).

## Why another RTTY Terminal?  
I wanted to get into RTTY, & I live in Linux. The choices are limited! Fldigi is excellent suide and covers dozens of modes, but as a general-purpose multimode program its RTTY workflow is a compromise, and its GTK 2 interface is showing its age. The programs RTTY contesters actually reach for, MMTTY, 2Tone and Gritty, are Windows only, and running them under Wine with a sound card and a serial port is not something I wanted to depend on.

gtty implements GTK4/libadwaita interface that looks/feels modern.  It includes dark mode; a contest-style layout with band buttons, macros and the log row always in view (off by default); a new demodulator written from the published MMTTY design rather than a port of someone else's code. 

I'm working with the ideas that make the Windows tools great: several decoders run in parallel each with a vote on their output, a "Gritty-style" correlator, & a skimmer that decodes the whole pass-band at once. 

True FSK keying can be done via an ordinary USB serial adapter, TinyFSKs support has been added,  it supports Hamlib rig control, & GridTracker and XML-RPC logger integration.  Integration was important: a terminal that does not fit into the rest of the station likely won't get used.

![gtty in dark mode decoding a 20 m RTTY band: waterfall with the shaded tone window and Skimmer callsigns, the crossed-bananas tuning scope, two decoder engine panes over the best-guess vote pane with highlighted callsigns, the Skimmer list of stations found across the passband in the sidebar, band buttons, macros, the log entry row, the control row with the Shift and Tones drop-downs and the version in the status line](docs/screenshot.png)

The modem-only view (**Ctrl+M**) is for when a contest logger drives gtty: the band buttons, macros and log row are put away. gtty then takes fldigi's place as the RTTY modem for [Not1MM](https://github.com/mbridak/not1mm) and [TLF](https://github.com/Tlf/tlf): the logger keeps the log, the F-key messages and the band map, and gtty decodes and keys the transmitter. Setup guides: [Using gtty with Not1MM](docs/integrations.md#using-gtty-with-not1mm), [Using gtty with TLF](docs/integrations.md#using-gtty-with-tlf).

![gtty in the modem-only view: the waterfall with Skimmer callsigns, the crossed-bananas tuning scope, two decoder engine panes over the best-guess vote pane, the transmit pane, the control row and the Skimmer sidebar, without the band buttons, macros or log row](docs/screenshot-modem.png)

## What it does

- **Several RTTY decoders in parallel** on the same audio, each in its own pane: two
  MMTTY-style matched-filter decoders, a Gritty-style character correlator, a
  maximum-likelihood decoder that keeps its timing through fades, and optionally
  libcodec2's FSK demodulator. A **best-guess pane** decides each character by a
  confidence-weighted vote of the engines. [Decoders](docs/decoders.md)
- **Skimmer**: every RTTY (or PSK) signal in the passband decoded at once, listed with
  callsign and frequency; click one to tune to it.
- **PSK31, PSK63, QPSK, Olivia and Contestia** besides RTTY, on the Mode control.
  [Tuning](docs/tuning.md)
- **CW receive**: the station under the cursor decoded at any speed, with the engine of
  [cwsweep](https://github.com/gjyoung1974/cw-sweep). gtty does not send CW.
  [Tuning](docs/tuning.md#cw)
- **Waterfall, spectrum and XY tuning scope**, click or drag to tune, AFC, notch
  filters. [The main window](docs/main-window.md)
- **Transmit** by AFSK audio, true FSK through a serial UART (45.45 baud, 5N2) or a
  DTR/RTS line, or the rig's own CAT text keyer; Tune, CW ID, TX monitor.
  [Transmitting](docs/transmitting.md)
- **Hamlib rig control**: frequency and mode, PTT, the rig's filter width and IF shift,
  band buttons. [Rig control](docs/rig-control.md)
- **Logging**: SQLite logbook, ADIF export, dupe check, Super Check Partial, callsign
  highlighting, click a word to fill the log row, QRZ.com and HamQTH lookups, uploads to LoTW (through
  TQSL), the QRZ.com logbook, Wavelog and World Radio League.
  [Logging](docs/logging.md)
- **Macros** on F1 to F12 with fldigi's tags, Auto CQ. [Macros](docs/macros.md)
- **Works with the rest of the station**: an fldigi-compatible XML-RPC server for TLF,
  Not1MM and CQRLOG; GridTracker2 and loggers over the WSJT-X UDP protocol; fllog, QLog
  and Xlog; a telnet spot feed of what the Skimmer hears; PSK Reporter; a DX cluster
  band map. [Integrations](docs/integrations.md), [DX cluster](docs/cluster.md)
- **Contest loggers**: Not1MM and TLF send their messages through gtty, share the rig
  through rigctld, and show the Skimmer's spots in their own band maps. An experimental
  click feed reports the words you double-click to
  [Contest Logger](docs/integrations.md#contest-logger-click-feed-and-literal-transmit).
  [Not1MM](docs/integrations.md#using-gtty-with-not1mm),
  [TLF](docs/integrations.md#using-gtty-with-tlf)
- **Configurations**, as in WSJT-X: named, complete sets of settings for a contest, a
  second rig or a portable station. [Configurations](docs/configurations.md)

## Installing

Packages are attached to each [release](https://github.com/gjyoung1974/GTTY/releases):
`.deb` for Debian 13 and Ubuntu 24.04, 25.04 and 25.10 (amd64 and arm64), AppImages for
x86_64 and aarch64, a `.dmg` for macOS on Apple silicon, and an experimental
`.zip` and installer for 64-bit Windows.
[Installation](docs/installation.md) has the details for each, the serial-port and
audio permissions, and the macOS notes.

## Building from source

On Debian 13 or Ubuntu 24.04 and later:

```
sudo apt install build-essential cmake ninja-build pkg-config \
     libgtk-4-dev libadwaita-1-dev libhamlib-dev portaudio19-dev \
     libfftw3-dev libsamplerate0-dev libsndfile1-dev libsqlite3-dev \
     libcurl4-openssl-dev libcodec2-dev libpulse-dev libsecret-1-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
./build/src/gui/gtty
```

On macOS, with Homebrew: `brew install cmake ninja pkg-config gtk4 libadwaita hamlib
portaudio fftw libsamplerate libsndfile codec2`, then the same four commands.
[Installation](docs/installation.md#building-from-source) says which dependencies are
optional and how to build the `.app`.

### Windows (experimental)

gtty also builds for 64-bit Windows 10 and 11 (MinGW-w64, in an MSYS2 UCRT64 shell or
cross-compiled from Linux). This port is experimental:

- The Windows version is highly experimental. It has not been field tested at all.  
  The serial code (FSK keying, PTT) has only been tried under Wine on Linux.
- Releases carry a `.zip` (unpack and run `gtty.exe`) and an installer. Neither is
  signed, so Windows SmartScreen warns before running them. A release whose Windows
  build failed in CI has no Windows files.
- Expect rough edges, and please report what you find.

[Development](docs/development.md#windows-experimental) has the build steps.

## First steps

[Quick start](docs/quick-start.md) goes from a sound card to a first QSO.
[Rig control](docs/rig-control.md) and [Transmitting](docs/transmitting.md) have worked
examples for particular radios, the Yaesu FT-710 and FTDX10 among them, and the notes on
FSK keying. [Troubleshooting](docs/troubleshooting.md) is where to look when something
stays silent.

`gtty-cli` runs the modem without the window: it encodes and decodes recordings, listens
to a sound card, and reads a rig. [gtty-cli](docs/gtty-cli.md)

```
gtty-cli encode "CQ CQ DE N0CALL" cq.wav
gtty-cli decode cq.wav
```

## Layout

```
src/core     the modem and everything else without a window: codecs, demodulators,
             decoder bank and voter, PSK and Olivia, Skimmers, audio, Hamlib, keying,
             logbook, network clients and servers
src/cli      gtty-cli
src/gui      the GTK4/libadwaita application
tests        unit tests (ctest), and integration tests that drive gtty with other
             programs' own client code
tools        the decoder benchmark and the script that builds the wiki pages
packaging    man pages, Debian files, AppImage, macOS app and Windows scripts
data         desktop entry, AppStream metainfo, icon
docs         the user manual, the architecture notes and the list of open work
```

[Development](docs/development.md) describes the source and the tests;
[Architecture notes](docs/ARCHITECTURE.md) the signal processing, with the decoders'
measured error rates on off-air recordings; [TODO](docs/TODO.md) what is still open.

## Contributing

Bug reports, off-air recordings, reports from radios and platforms that have not been
tried, documentation fixes and code are all welcome. [Contributing](CONTRIBUTING.md)
says what to put in a report and what a pull request needs.

## License

GPL-3.0-or-later.
