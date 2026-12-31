---
title: Development
nav_order: 17
---

# Development

## Source layout

| Directory | Contents |
|---|---|
| `src/core` | GUI-independent library: Baudot codec; the RTTY modulator, demodulators, decoder bank and voter; the PSK and Olivia/Contestia modems; the CW decoder and the cwsweep engine it runs on (`modem/cwsweep`); both Skimmers; PortAudio engine; Hamlib wrapper, FSK keyer, serial PTT and the radio's decode port; logbook, ADIF, callsign and SCP tools; macros; cluster and callbook clients; WSJT-X UDP, the XML-RPC server and the fldigi method table, the click feed for contest loggers, the logbook server clients, the spot feed and PSK Reporter; TX/RX orchestration |
| `src/cli` | `gtty-cli` |
| `src/gui` | The GTK4/libadwaita application: main window, Preferences dialog, waterfall, XY scope, settings and configurations, the keyring |
| `tests` | ctest unit tests, one program per area (`tests/CMakeLists.txt` lists them), `tests/integration`, gtty driven by other programs' own client code, and two benches: `bench_channel` and `tinyfsk_sim` |
| `tools` | `bench_rtty.py`, the decoder benchmark on recordings, and `bench_reference.py`, a second opinion on the same recordings from a reference program (`tests/bench_channel.cpp` is the one on simulated channels) |
| `packaging` | Man pages, Debian changelog and copyright, AppImage build script |
| `data` | Desktop entry, AppStream metainfo, icon |
| `docs` | This manual and the architecture notes |

The main window is one class in several files, split by what the code is for; `main_window_impl.h` is their shared private header and lists them:

| File | Contents |
|---|---|
| `main_window.cpp` | Construction, the 30 Hz tick and its events, settings and configurations, the receive panes' text |
| `main_window_ui.cpp` | Building the widgets, actions, shortcuts, CSS |
| `main_window_tx.cpp` | Transmit, macros, Tune, CW ID, the rig filter controls |
| `main_window_log.cpp` | The log row, picking words from the panes, callbook, ADIF export |
| `main_window_sidebar.cpp` | Skimmer list, band map and cluster, spot feed, PSK Reporter |
| `main_window_rpc.cpp` | The XML-RPC server and the window as the fldigi methods see it (`FldigiHost`) |
| `main_window_gridtracker.cpp` | WSJT-X UDP (GridTracker2), fllog and Xlog forwarding |
| `main_window_upload.cpp` | Uploads to LoTW (TQSL), QRZ.com, Wavelog and World Radio League |

What a logger can ask over XML-RPC is in `src/core/net/fldigi_rpc.cpp`, not in the window: a new method goes there, with a line in `tests/test_fldigi_rpc.cpp`, and reaches the window through `FldigiHost`.

## Building and testing

See [Installation](installation.md#building-from-source) for the dependencies. Then:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

`tests/integration/test_not1mm.py` checks gtty against [Not1MM](https://github.com/mbridak/not1mm): it starts a private gtty and a Hamlib dummy radio behind `rigctld`, then drives them with Not1MM's own fldigi and rigctld client classes (F-key messages, the `^r` return to receive, PTT, QSY in both directions). It needs a Not1MM checkout (`NOT1MM_SRC`, or `../not1mm`), a display, and `rigctld` for the radio tests (`RIGCTLD`, or `libhamlib-utils`). Run it directly, or with `GTTY_INTEGRATION=1 ctest --test-dir build -R not1mm`; otherwise ctest reports it as skipped.

`tests/integration/test_tlf.py` does the same for [TLF](https://github.com/Tlf/tlf). TLF is a C program, so the test repeats the sequence of fldigi calls from TLF's `src/fldigixmlrpc.c` instead of loading its code: sending a message, Escape, a new message replacing one that is going out, the log frequency in kHz, QSY, auto-QSY and reading the receive text. Run it with `GTTY_INTEGRATION=1 ctest --test-dir build -R tlf`.

Four more tests cover programs and services that cannot be loaded or installed for a test run, each by repeating the relevant part of the program's source (named in the test's header) rather than a reading of the protocol:

- `test_cqrlog.py`: gtty polled as [CQRLOG](https://github.com/ok2cqr/cqrlog)'s fldigi remote polls it: one HTTP/1.0 connection per call, the answer cut out of the reply between `<value>` and `</value>`, the date, time and frequency formats it expects, and a second logger holding a connection open at the same time. `-R cqrlog`.
- `test_log_forwarding.py`: a QSO is logged in gtty and the *QSO Logged* and *Logged ADIF* datagrams are read with the readers of [QLog](https://github.com/foldynl/QLog), [KLog](https://github.com/ea4k/klog) and [WaveLogGate](https://github.com/wavelog/WaveLogGate); the `log.add_record` call is received by a server that reads it as QLog's fldigi interface does. `-R log_forwarding`.
- `test_contest.py`: gtty is started with a contest set and the N1MM Logger+ UDP broadcasts on, and a QSO is logged. The AppInfo, RadioInfo and contactinfo datagrams are parsed with an XML parser and checked field by field, and the logbook must hold the QSO with the contest's name and exchange. It runs on macOS too, where there is no `DISPLAY` to look for.
- `test_spot_feed.py`: a station calls CQ in RTTY on a virtual sound device with the Skimmer and the spot feed on, and cluster clients that parse as TLF (fixed columns), Not1MM and QLog do must each get the spot, once. Needs `pactl` and `paplay`. `-R spot_feed`.
- `test_online_logs.py`: three QSOs are logged in gtty with LoTW, QRZ.com, Wavelog and World Radio League set to upload each QSO, against the same kind of stand-ins as `test_log_upload` (below): one that every logbook accepts, one that every logbook refuses and one they say they have already. It checks what each stand-in was sent and what the logbook file notes as uploaded. Here the stand-ins repeat the services' documented answers, not a program's source. `-R online_logs`.

`tests/integration/test_not1mm_gui.py` goes one step further and plays an operator: it starts Not1MM's real main window (off-screen, with an empty configuration and log of its own) beside gtty in the modem-only view and types into it. It sets the frequency and mode, calls CQ with F1, plays an answering station into gtty as RTTY audio, sends the call and exchange with F2 and F3, and logs the QSO with Enter, checking gtty and Not1MM's log at each step. It additionally needs a Python that can import Not1MM and PyQt6 (`NOT1MM_PYTHON`, or the uv or pipx tool environment) and, for the received audio, `pactl` and `paplay`.

CMake options: `GTTY_BUILD_GUI` (default ON), `GTTY_BUILD_TESTS` (default ON), `GTTY_KEYRING` (default ON: the callbook password in the system keyring) and `GTTY_SANITIZE` (below). libcurl, libcodec2, libpulse and libsecret are picked up when present.

`test_log_upload` runs the uploads to LoTW, QRZ.com, Wavelog and World Radio League against stand-ins it brings itself: a shell script in place of `tqsl` and an HTTP server on a local port. No test talks to the real services, and none should: a test QSO in LoTW cannot be taken out again. To try the window against a stand-in, `[qrz_logbook] url=` in a configuration file points the QRZ.com upload somewhere else and `[wrl] url=` the World Radio League upload (there are no fields for them in Preferences), and the TQSL program and the Wavelog address are settings anyway.

Two unit tests are opt-in or need something of the machine. `test_secret_store` writes to the keyring of whoever runs it, so it runs only with `GTTY_TEST_KEYRING=1`, best in a session of its own (the command is in the file's header). `test_fsk_keyer` drives the UART keyer on a pseudo-terminal and `test_text_append` needs a display; each says so and is skipped where it cannot run.

The same commands build on Linux and on macOS. Platform differences are confined to two places: `src/core/rig/fsk_keyer.cpp` (custom serial baud rates and bit-bang timing) and `src/core/net/socket_compat.h` (the Linux-only `SOCK_CLOEXEC`/`SOCK_NONBLOCK` socket flags and `MSG_NOSIGNAL`). Keep new platform code in those files rather than spreading `#ifdef`s.

### Sanitizers

A sanitizer build is a build directory of its own:

```
cmake -S . -B build-asan -DGTTY_SANITIZE=address      # AddressSanitizer, UBSan, leak detection
cmake --build build-asan
LSAN_OPTIONS=suppressions=$PWD/tests/lsan.supp ctest --test-dir build-asan

cmake -S . -B build-tsan -DGTTY_SANITIZE=thread -DGTTY_BUILD_GUI=OFF
cmake --build build-tsan
TSAN_OPTIONS=suppressions=$PWD/tests/tsan.supp \
  setarch "$(uname -m)" -R ctest --test-dir build-tsan -E 'test_text_append|test_xyscope'
```

The two suppression files name only what other libraries do: fontconfig and GTK keep memory for the life of the process, and Hamlib's `rig_open()` races with its own threads over a debug buffer. `setarch -R` switches address-space randomisation off for the run; ThreadSanitizer cannot map its memory with the randomisation recent kernels use. `test_text_append` and `test_xyscope` are left out under ThreadSanitizer: they are single-threaded and run inside GTK, which is not instrumented. The `sanitizers` job in `.github/workflows/build.yml` runs both on every push.

The two macOS jobs, `test-macos` and `macos-app`, run on the project's own Mac (a self-hosted runner labelled `macOS`, `ARM64`) for a push, a tag and a pull request from a branch of this repository; a release's disk image is built there, so a release waits for that machine to be online. A pull request from a fork runs on GitHub's macOS runner instead: its code is somebody else's, and a self-hosted runner is a machine it would stay on.

In CI the `test` job runs the unit tests under `xvfb-run`, so `test_text_append` has a display, and then the integration tests that need no other program (`tlf_integration`, `cqrlog_integration`, `log_forwarding`, `online_logs`, `spot_feed`), with `rigctld` and with PulseAudio's null output as the sound device; there a skipped test fails the job. The two Not1MM tests need a Not1MM installation and run nightly in `.github/workflows/integration.yml`, which can also be started by hand (`gh workflow run integration`).

## Packaging

`.github/workflows/build.yml` builds and tests on Debian 13 on every push (in a `debian:trixie` container: GitHub has no Debian runners), builds `.deb` packages for Debian 13 and Ubuntu 24.04, 25.04 and 25.10 on amd64 and arm64, builds x86_64 and aarch64 AppImages with Hamlib 4.7.2, and attaches everything to the GitHub release when a `v*` tag is pushed.

The `deb` job runs `lintian` on each package and fails on an error or a warning; a tag that is accepted goes into an override with its reason. The `test` job validates the metainfo with `appstreamcli` and the desktop entry with `desktop-file-validate`.

Locally: `cd build && cpack -G DEB` makes a `.deb`; `packaging/build-appimage.sh` makes an AppImage.

## Windows (experimental)

gtty builds for 64-bit Windows 10 and 11 with MinGW-w64, either in an MSYS2 UCRT64 shell
or cross-compiled from Linux. It is experimental: nobody has yet transmitted with it, and
the serial code in particular (FSK keying, PTT) has been run only as far as Wine goes.
The `windows` CI job builds a `.zip` and an unsigned installer on every push and keeps
them as artifacts of the run; a release publishes them when that job passed, and goes
out without them when it did not.

What differs from Linux and macOS is kept in a few places:

- `src/core/net/socket_compat.h`: Winsock in place of BSD sockets. The network code
  calls `net::closeFd()`, `net::pollFds()` and `net::lastError()`, which are `close()`,
  `poll()` and `errno` everywhere else.
- `src/core/rig/*_win.cpp`: the serial ports, in files of their own beside the POSIX
  ones. A change to the keying loops in `fsk_keyer.cpp` has to be made in
  `fsk_keyer_win.cpp` too. Windows opens a COM port for one user at a time, so
  `serial_win.cpp` shares one handle between the keyer, the PTT line and the decode port.
- `src/core/log/run_program_win.cpp` (starting TQSL) and `src/gui/secret_store_win.cpp`
  (the Credential Manager).

From Linux (Debian 13 or Ubuntu 24.04 and later):

```
sudo apt install g++-mingw-w64-ucrt64 zstd zip nsis wine
packaging/fetch-win-sysroot.py        # MSYS2's builds of the libraries, into ~/.cache/gtty/win-sysroot
packaging/build-win-hamlib.sh         # Hamlib, which MSYS2 does not package
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-ucrt64.cmake
cmake --build build-win
ctest --test-dir build-win            # under Wine
packaging/build-winzip.sh             # build-win/gtty-<version>-windows-x64.zip
packaging/build-wininstaller.sh       # ...-setup.exe (NSIS, unsigned)
```

If the linker says that `libstdc++.a` has no index, the distribution's package was made
without one: `sudo x86_64-w64-mingw32ucrt-ranlib $(dirname $(x86_64-w64-mingw32ucrt-g++ -print-file-name=libstdc++.a))/*.a`,
once. The serial-port tests need pseudo-terminals and are left out of a Windows build.

In MSYS2, install the packages the `windows` job in `.github/workflows/build.yml` lists,
then the same commands without the toolchain file and without `fetch-win-sysroot.py`.

## Version numbers

No version number is written in the sources. Every build takes its version from git (`cmake/GttyVersion.cmake`) and reports it in the About dialog, `gtty --version`, `gtty-cli --version`, the XML-RPC `fldigi.version` call, the WSJT-X heartbeat sent to GridTracker, both man pages, the package version and the AppStream metadata:

| Built from | Reported version | Package version |
|---|---|---|
| The tag `v0.2.8` | `0.2.8` | `0.2.8` |
| Three commits after it | `0.2.8-3-g1a2b3c4` | `0.2.8+3.g1a2b3c4` |
| A checkout that cannot see any tag (a shallow clone) | `1a2b3c4` | `0.0.0+g1a2b3c4` |
| A tree with uncommitted changes | any of the above with `-dirty` | with `+dirty` or `.dirty` |

To release, tag the commit `vMAJOR.MINOR.PATCH` and push the tag; nothing else needs editing. The release entries of the AppStream metadata come from git as well (`cmake/GttyReleases.cmake`): the version being built is described by the subjects of the commits since the tag before it, without their `feature:` or `fix:` prefix and leaving out merges and commits marked `test:`, `ci:`, `docs:`, `chore:`, `build:` or `style:`, so a commit subject is also a line a user may read in a software centre. The version is checked again on every build, so a build made after a new commit or tag picks it up.

A source tarball made by `git archive` or downloaded from GitHub carries its version in `.git_archival.txt`. Where neither git nor that file is available, set `GTTY_VERSION_OVERRIDE` (a `-D` option to CMake or an environment variable) to the version to report.

## Contributors in the About window

The Credits page of the About window lists the people in the `AUTHORS` file at the top of the sources: `[Developers]` for everybody with a commit, `[Thanks]` for ideas, reports and testing. Each line is shown as it is written, so a callsign or a GitHub name can stand beside the name. `cmake/GttyAuthors.cmake` writes the lists into `gtty_authors.h` on every build; the file is in the sources and not read from git, so a build from a source archive shows the same names.

`tools/check_authors.py --always` fails when a name with a commit (or named in a `Co-authored-by` line) is missing. CI runs it as the ctest test `authors_current`; elsewhere that test reports "skipped", since a distribution's packaging repository has commits of its own. Somebody who has committed under two names gets a line under `[Aliases]`. Programs named as co-authors are left out: the list is of people.

## Tuning the decoders on your own recordings

`tools/bench_rtty.py` decodes recordings with known content and reports the character error rate per engine.

1. **Record.** `gtty-cli record out.wav --in <device> --seconds 600` captures raw audio. WebSDR recordings (16-bit WAV) work directly. For SDR I/Q files add `--iq --center 1000` on the decode side.
2. **Find the tones.** Read mark and shift off the waterfall, or run `gtty-cli decode file.wav --mark 2125 --shift 170` and look at the reported AFC.
3. **Pick a reference.** A beacon or a station repeating a fixed line gives a character error rate; anything else gives framing-error counts only. Count how often the line was sent (`--lines N`) to get the error rate over the whole transmission, lost lines included. When the transmission is not one line repeated (a bulletin, a test tape), write all of it to a file and pass `--ref-file` instead of `--ref` and `--lines`.
4. **Run all engines:**

   ```
   python3 tools/bench_rtty.py --file rec.wav --mark 2125 --shift 170 \
       --ref "THE QUICK BROWN FOX ... DE W6IWI" --lines 54 -- --engines all
   ```

5. **Vary one thing at a time.** Matched filters: `--mode normal|selective|flutter` or `--filter-bits F --window 0|1 --atc-tau S`. Correlator: `--corr-edge F --corr-accept F`. The ML engine's thresholds are the `Tuning` struct in `src/core/modem/ml_demod.h`. All engines: `--afc-gain G`, `--no-atc`, and `--squelch Q` to see what the GUI slider would discard. Runs are independent, so launch several in parallel and prefer the setting that helps the weak recording without hurting the strong one.
6. **Make it the default.** The presets live in `applyDecoderMode()` in `src/core/modem/decoder_bank.cpp`; correlator thresholds and other defaults in `DemodConfig` in `src/core/modem/rtty_demodulator.h`. Update the comments there and the tables in `docs/decoders.md`, `docs/ARCHITECTURE.md` and the README, then run `ctest`.
7. **Check the noise.** A setting that prints more in a fade also prints more when nobody is sending. Decode a few minutes of band noise (`sox -n -r 8000 noise.wav synth 600 whitenoise vol 0.3 sinc 300-2700` will do) and count the characters.
8. **Know the scorer.** It reports two figures. **CER** is the edit distance (substitutions, deletions, insertions) between everything the decoder printed and the whole transmission, over the transmission's length; it needs `--lines`, and what is printed before the first line and after the last is not counted. **printed** scores line by line and only the lines the decoder printed at all, so a decoder that prints nothing in a fade loses nothing there: use it to compare with measurements made before December 2026, not to rank decoders. Short recordings are dominated by the lock-up at the start; use at least a few minutes.

The scorer can also score another program's output: `tools/bench_rtty.py --score-file mmtty.txt --ref "<beacon text>" --lines N`.

## A second opinion on the same recordings

An error rate means little without an established decoder's on the same audio. `tools/bench_reference.py` plays the recordings into fldigi, which is what an RTTY operator on Linux is most likely to have, and scores what its receive pane holds with the same two figures:

```
python3 tools/bench_reference.py --out /tmp/reference-text      # the built-in list
python3 tools/bench_reference.py --file rec.wav --mark 2125 --shift 170 \
    --ref "THE QUICK BROWN FOX ... DE W6IWI" --lines 54
```

It is a yardstick for work on gtty's decoders, not a ranking of programs. fldigi runs here on a handful of recordings with settings nobody tuned for them, and it is a general-purpose program that does a great deal more than RTTY; gtty also speaks its XML-RPC and reads its macro tags, and owes it both. Keep that in mind before quoting a figure anywhere.

Each recording gets an instance of its own, with an empty configuration directory (yours in `~/.fldigi` is not read or written), on an Xvfb display, listening to a temporary PulseAudio / PipeWire null sink that `paplay` plays the recording into. The receive text is read over XML-RPC and saved under `--out`. It runs in real time: the recordings play side by side, so the built-in list takes as long as its longest recording, 39 minutes. I/Q recordings are left out.

The program runs with its defaults and the squelch off. `--squelch LEVEL`, `--no-afc` and `--set KEY=VALUE` (any entry of `fldigi_def.xml`, `RTTYBW=90` for one) change that; say which were used with any figure. gtty's default tone pair has space above mark and fldigi's the other way round, so the script turns **Rv** on for it.

It needs fldigi built with PulseAudio (`--program` or `$BENCH_PROGRAM` if it is not on the path), `pactl`, `paplay`, `sox` for `--limit` and `--start`, and Xvfb. Without root, `apt-get download xvfb && dpkg -x xvfb_*.deb ~/.cache/gtty/xvfb` puts Xvfb where the script looks. `--show` uses the desktop instead and opens a window for each recording.

Recordings are looked for under the source tree (`resources/`, not in git) and then in the directory `$GTTY_RECORDINGS` names; `bench_rtty.py` does the same.

## Measuring the decoders on a simulated HF channel

Recordings show what a decoder does on one band on one evening. To compare two versions of a decoder the conditions have to be the same both times, and that takes a channel simulator. `src/core/dsp/hf_channel.h` implements the Watterson model used for HF modem tests: two paths of equal power, each fading independently (Rayleigh, Gaussian Doppler spectrum), the second delayed against the first, with white noise added for a signal-to-noise ratio stated in 3 kHz. The profiles are the conditions of ITU-R F.1487; the mid-latitude ones are the "good", "moderate" and "poor" channels of CCIR 520.

`build/tests/bench_channel` sends contest traffic through each channel at several signal-to-noise ratios and prints the character error rate of engines A and B, the Correlator, the ML engine and the best guess:

```
build/tests/bench_channel                                   # every profile, a few minutes
build/tests/bench_channel --profiles awgn,mid-moderate --snr -6,0,6 --seeds 4
build/tests/bench_channel --scenario contest --detail       # error breakdown
build/tests/bench_channel --profiles mid-moderate --snr 0 --seeds 1 --messages 8 --show
```

- `--scenario text` is one long transmission; `contest` is short transmissions with noise between them, which also counts what is printed when nobody is sending. The default runs both.
- The error rate is the edit distance between the text sent and the text printed, over the length of the text sent. Each seed is another stretch of fading and noise; with the default three seeds a point is about 1,650 characters, so differences under a point or two are not significant. Raise `--seeds` before believing a small one.
- `--detail` adds, for the Correlator and the best guess, the rate with shift errors forgiven and with spaces ignored as well, which shows how much of the loss is not in the bits.
- `--tone-down mark|space --by DB` takes one of the two tones down before the channel (30 dB without `--by`): a selective fade that stays on one tone, or a notch or a filter edge in the receiver. The fading profiles take both tones down together most of the time and do not show what a decoder does on one tone alone.
- `--show` prints the text sent and what each column printed; `--csv` writes one line per point and engine.

It is not run by `ctest`: it measures, it does not pass or fail. Run it with the same arguments before and after a change to the decoders or the vote.

`gtty-cli channel in.wav out.wav --profile mid-moderate --snr 0` puts any recording through the same channel, for listening, for the waterfall, or to hand the same file to another program and score its output with `tools/bench_rtty.py --score-file`.

## Keying a simulated TinyFSK adapter

`tests/tinyfsk_sim.h` is the TinyFSK 1.1.0 sketch (K0SM) on a pseudo-terminal: its own functions line for line, run on a simulated clock with what the board gives them. That is the UART (a receive buffer of 63 that overflows, bytes in and out at 9600 baud), the half-bit timer, the EEPROM, the boot loader that is deaf for a while after a reset, and the PTT and FSK pins. A receiver on the FSK pin reads the characters back, so a test can ask what a printer would have shown and not only what the adapter was told. `tests/test_tinyfsk_keyer.cpp` runs the keyer and the transmitter against it under `ctest`, with the adapter's clock ten times fast.

`build/tests/tinyfsk_sim` is the same adapter at its real speed, for `gtty-cli` or the window to key (the reset when the port is opened has been tried on Linux only):

```
build/tests/tinyfsk_sim --link /tmp/tinyfsk --wav keyed.wav
build/src/cli/gtty-cli tinyfsk /tmp/tinyfsk --text "RYRY DE N0CALL 599 001 K"
build/src/cli/gtty-cli decode keyed.wav          # after Ctrl-C in the simulator
```

In the window: **Preferences > Transmit**, method **TinyFSK (serial)**, and the port as **FSK serial device**. Nothing is transmitted: there is no radio on the other end. For each transmission it prints the time, the codes keyed, the characters the sketch took and the characters the receiver printed from the pin:

```
[    2.475] PTT on
[    8.395] PTT off after 5.920 s: 35 codes (7 shifts, 0 idles); lead 150.0 ms, first start bit 0.75 bits, shortest stop 1.24 bits
    took     "RYRY DE N0CALL 599 001 001 K"
    printed  "RYRY DE N0CALL 599 001 001 K"
```

- `--wav FILE` writes the FSK pin as AFSK audio (mark 2125 Hz, space 2295 Hz; `--mark`, `--shift`), which `gtty-cli decode` and other programs read. The pauses between transmissions are cut to half a second.
- `--radio-mark-low` is a radio that takes LOW as mark, for **Invert FSK polarity**. Without it, text keyed with the polarity inverted prints as garbage, as it would on the air.
- `--eeprom FILE` keeps the speed and polarity between runs, as the adapter's EEPROM does.
- The board resets each time the port is opened and spends `--boot-ms` (1500) in its boot loader; `--no-reset` is a board with that disabled. `--silent` is an adapter that writes nothing back, and `--at-once` delivers what is written to its serial buffer with no 9600 baud in between.
- `--codes` prints every Baudot code as it is keyed, and `--speedup N` runs the adapter's clock faster.

Two things in its output are the firmware's and not gtty's. The first start bit of a transmission is between half a bit and one bit long, because the sketch's timer runs on through the 150 ms it waits after keying PTT; a receiver that times from the start bit's edge sees it as a short stop after the first code. And PTT drops as the last stop bit ends: the sketch's 25 ms tail comes after it has let go.

What the simulator does not have: the levels and edges of real pins, a USB serial chip's buffering, and what an AVR does when the sketch writes outside its arrays. The send buffer's counter is one byte, so 256 characters waiting in the adapter lose all of them; the simulator counts that, and the keyer never has more than 32 waiting.

## Architecture

The [architecture notes](ARCHITECTURE.md) describe the signal path, each demodulator, the voter, the skimmer and the measurements behind the defaults. The open items are in `docs/TODO.md` in the repository.

## This manual

The manual is Markdown under `docs/` and is published to the [GitHub wiki](https://github.com/gjyoung1974/GTTY/wiki), which is the page the Help item in the application opens. Each page has a front-matter block with its title and `nav_order`; the title becomes the wiki page name and `nav_order` sets its place in the sidebar. Links between pages use relative `.md` paths, so the pages also read correctly in the repository.

`tools/build_wiki.py` converts the pages (page links, images and the `{: .note }` style callouts) and the `wiki` workflow pushes the result to the wiki whenever `docs/` changes on `main`. Edit the files in `docs/`, not the wiki: pages edited on the wiki are overwritten by the next run. To preview the generated pages locally:

```
python3 tools/build_wiki.py /tmp/gtty-wiki
```

## License

gtty is free software under the GNU General Public License, version 3 or later.
