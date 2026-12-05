# gtty: open items

Reviewed 2026-11-15 at `0d27bd1` (v0.3.2 plus the merges up to #36). The unit
tests pass (26 of 26; the six integration tests are opt-in and were skipped).

This file has no front matter on purpose: `tools/build_wiki.py` and
`docs/_config.yml` leave it out of the manual.

## 1. Open issues

- [ ] **#35 Shift/Tones menu.** Both parts are on `main`: the "Shift/Tones"
      label (#36) and `onShiftTonesChosen` closing the popover. Confirm the
      popover stays open when gtty sets the drop-downs itself (profile load,
      tones following the shift), then close the issue.
- [ ] **#31 `log.get_frequency`.** Changed in #34 to return the mark
      frequency in kHz. Tested against the TLF-style integration test and a
      dummy rig only. Waiting for zcsahok to confirm with TLF and a real radio.
- [ ] **#7 Copy from the receive panes.** Copy and Ctrl+C work. Select and
      middle-click (primary selection) fails only on df7cb's setup (Wayland,
      GTK 4.24). Waiting for the `GDK_DEBUG=clipboard` log. One lead to check
      without it: a selection that reaches the end of the text grows as new
      characters arrive.
- [ ] **#14 Space before end-of-transmission noise.** Implemented in #19,
      tested on simulated signals only. Needs on-air feedback about missing or
      extra spaces (a fade of two or more characters can add one).
- [x] **#32 Radio's built-in decoder on single-port Icoms.** The original
      IC-7300's *USB Serial Function* makes its one USB port either CI-V or RTTY
      decode; the IC-7300MKII has two ports like the IC-7610 (df7cb, from the
      MKII manual). Both are in `docs/decoders.md`. Still unverified from #15:
      line breaks in a QTC series on the IC-7610.
- [ ] **#6 Umbrella issue.** Every item has been split out. Close it once #7
      and #14 are settled. #12 and #13 (highlighting) are closed but were never
      confirmed on the air.

## 2. Documentation that no longer matches the code

- [x] `docs/ARCHITECTURE.md`, MatchedFilterDemod section, and the README
      benchmark table named the old Fast and Narrow engines. Both now describe
      Normal and Flutter, with numbers from 2026-12-04 (see Measurements in
      `docs/ARCHITECTURE.md`).
- [ ] `docs/ARCHITECTURE.md`, Threads: says the XML-RPC accept loop serves
      "one connection at a time". `xmlrpc_server.cpp` serves many connections
      on one thread, and `test_cqrlog.py` depends on that.
- [ ] `docs/ARCHITECTURE.md` does not cover the newer parts: the radio decode
      port, trailing-noise separation, RX highlighting, line-break handling,
      the noise floor behind the waterfall, the spot server, the cluster
      client, the fllog client, sideband following and the separate PTT port.
- [x] `docs/development.md` step 6 referred to tables in this file. It now
      points at `docs/ARCHITECTURE.md`.
- [ ] `README.md`: the title reads "for the Linux and macOS"; the Layout
      section describes `docs` as "architecture notes" and lists four test
      areas where there are 26 tests; "Gtty" and "gtty" are both used.
- [ ] `README.md` repeats large parts of the manual (FT-710 setup,
      GridTracker, FSK notes, macOS notes). Cut it down to an overview that
      links to the manual, so there is one copy to keep current.
- [ ] `data/io.github.gtty.metainfo.xml.in`: the description says "for the
      Linux desktop", there is no `<screenshots>` block and the release entry
      has no description.

## 3. Roadmap features

Carried over from the roadmap in `docs/ARCHITECTURE.md`; apart from the
decoder items, none of this is started.

- [ ] **Comparative benchmark** against MMTTY and 2Tone on shared off-air
      recordings. The recordings and gtty's own numbers exist (Measurements in
      `docs/ARCHITECTURE.md`). Still to do: play each recording into MMTTY and
      2Tone on Windows, save what they print, and score it with
      `tools/bench_rtty.py --score-file TEXT --ref "..." --lines N`.
- [x] **Maximum-likelihood character decoder** for deep fades: `MlDemod`,
      slot 3 of the bank. On the W6IWI recordings the vote went from 4.3 % to
      2.2 % (40 m) and from 1.4 % to 0.9 % (20 m).
- [ ] **Decoder test set**: the ML engine's thresholds were chosen on two
      recordings of one beacon. Add recordings of other stations: selective
      fading, a strong neighbour, hand-typed contest exchanges.
- [ ] **Contest support**: contest definitions (exchange templates,
      multipliers, scoring), Enter-sends-message, automatic exchange grab,
      Cabrillo export, N1MM-style UDP broadcast.
- [ ] **Cloudlog / Wavelog upload** directly, not only through the WSJT-X UDP
      forwarding.
- [ ] **Flatpak** packaging and a Flathub submission (needs the metainfo
      items in section 2).

## 4. Logbook

The logbook can add, list recent QSOs, search by call, check dupes and export
ADIF. Missing:

- [ ] A logbook window: browse, search, edit and delete QSOs. Today a
      mistake in a logged QSO can only be fixed in the SQLite file.
- [ ] ADIF import, so an existing log gives worked-before and dupe status.
- [ ] Export of a selection (date range, contest) instead of the whole log.
- [ ] Retry for QSOs that could not be forwarded. If the logbook program is
      unreachable the QSO stays in gtty only and the operator has to export it
      by hand.

## 5. Code health

- [ ] **Split `src/gui/main_window.cpp`** (2,820 lines, the next largest
      source file is 514). Natural pieces: the XML-RPC method dispatch, the
      WSJT-X/GridTracker glue, the band map and cluster pane, the skimmer
      list, the macro editor, the log row.
- [ ] **Move the XML-RPC method dispatch into `src/core`** behind an
      interface. It then gets unit tests without a display, and `gtty-cli`
      could serve loggers headless.
- [ ] **Callbook password** is stored in plain text in
      `~/.config/gtty/profiles/<name>.conf` and is copied when a configuration
      is cloned. Move it to the system keyring (libsecret on Linux, Keychain
      on macOS), with the file as a fallback.
- [ ] **Unit tests are missing** for `log/adif`, `log/logbook`, `log/grid`,
      `transmitter`, `dsp/resampler`, `dsp/spectrum`, `audio/wav_file` and
      `rig/fsk_keyer` (UART pacing and bit-bang timing, testable on a pty).
- [ ] **Sanitizer builds** (ASan, UBSan, TSan) are described in
      `docs/development.md` but not run anywhere. The receiver, keyer, Hamlib
      poller and XML-RPC threads make a TSan run worthwhile.
- [ ] **Translations**: no gettext; every string in the interface is English
      in the source.

## 6. CI and packaging

- [ ] **Run the integration tests in CI.** All six are skipped unless
      `GTTY_INTEGRATION=1`. `cqrlog_integration`, `tlf_integration` and
      `log_forwarding` need only gtty, a display (xvfb) and `rigctld`, so they
      can run on every push. The Not1MM and spot-feed tests need a Not1MM
      checkout and PulseAudio; a nightly job is enough for those.
- [ ] **`test_text_append` in CI**: it needs a display and returns "skipped"
      without one, so check whether the Ubuntu job runs it; if not, run ctest
      under `xvfb-run`.
- [ ] **macOS Intel**: no `.dmg` is built (arm64 only), and the x86_64 build
      and test job runs only on a manual workflow run.
- [ ] **macOS signing and notarization**: the app is unsigned, so the first
      launch needs Control-click, Open, or `xattr`.
- [ ] **lintian** runs with `|| true`. Read the current output, fix what is
      real and let the rest fail the job.
- [ ] **AppImage Hamlib** is pinned to 4.6.2; check for a newer release when
      new rigs matter.

## 7. Needs on-air or hardware confirmation

- [ ] RX highlighting of CQ, 599, the exchange and run-together callsigns
      (#12, #13) in a contest.
- [ ] UART FSK at 45.45 baud on macOS with CP210x and CDC-ACM adapters; the
      README says some drivers refuse the rate, without a list.
- [ ] DTR/RTS bit-bang jitter on a loaded machine, measured rather than
      estimated, on Linux and macOS.
- [ ] CAT text keying on the rigs named in the README (K3, K4, KX3, TS-890).
- [ ] Rig filter width and IF shift on rigs other than the IC-7610 (#8, #33).
- [ ] PSK31 receive (branch `feat/psk31`) off-air on the FT-710 in USB or
      DATA-U: so far it has decoded simulated signals only.
- [ ] PSK31 in the window, by hand: switching **Mode** between RTTY and PSK31
      while receiving, a click on the waterfall landing on the centre of the
      signal clicked near (the snap is unit-tested, not tried in the GUI), the
      band buttons going to the PSK31 frequencies, and the two new entries in
      Preferences (Transmit → PSK31, Bands → In PSK31).
- [ ] PSK31 transmit on the air: so far it has gone into a virtual sound
      device only, where gtty-cli decodes it. With the FT-710 in DATA-U: PTT
      and the lead time, the drive level with **Tune** (no ALC), a report or
      an IMD reading from another station, **Net** against a station a few Hz
      off, and the rig mode on TX being put back afterwards when one is set.

- [ ] PSK63 off-air and on the air, as for PSK31 above: it has decoded and sent
      simulated signals only.
- [ ] Olivia off-air and on the air. It decodes fldigi's transmitter class and
      fldigi's receiver class decodes it, in all seven modes, on simulated
      signals; no signal from a radio has been through it. To try: copy of a
      weak station against fldigi on the same audio, the click and the search
      range on a crowded waterfall, the two-block delay in a real QSO, a
      transmission into a dummy load at the rig's rated duty cycle, and a
      report from a station running fldigi.

## 8. PSK31

Receive and transmit work (2026-11-29, `feat/psk31`: Varicode, BPSK31
demodulator and modulator, Mode drop-down, single cursor with click snap, phase
scope, one receive pane, band buttons and rig mode on TX per mode, logging and
ADIF as PSK31, the XML-RPC modem calls, `gtty-cli --psk31`). Open:

- [ ] **Rig mode warning**: gtty says the rig is in RTTY when switching to
      PSK31 and when starting to transmit, in a toast. Keep it in the header
      bar while it holds, also when the rig changes mode later.
- [ ] **Keying method warning**: with FSK or CAT text keying set for RTTY,
      PSK31 still goes out as audio and says nothing about it. Say once that
      the rig has to take audio.
- [ ] **Preferences**: the default carrier (1500 Hz), the AFC range (fixed at
      20 Hz) and the postamble length have no setting; the transmit level is
      the AFSK level.
- [ ] **Macros per mode**: the same twelve macros serve both modes. RTTY
      macros are upper case and open with a line break, which PSK31 sends as
      typed.
- [ ] **`modem.get_id`** over XML-RPC answers 0 in both modes; fldigi's
      numbers for RTTY and BPSK31 are not looked up yet.
- [ ] **`gtty-cli encode --psk31`**, to make test recordings without the
      test helper in `tests/psk_sim.h`.
- [ ] **IMD readout** beside the phase scope, measured while the other station
      idles.
- [ ] **Waterfall zoom** or a longer FFT. The 4096-point FFT (about 3 Hz bins)
      resolves a PSK31 signal, which is some ten pixels wide at the default
      range; a zoom would make tuning by eye easier.
- [ ] **Stray characters before a signal** with the squelch off (as in RTTY).
      fldigi opens its DCD on the preamble of reversals; the same would do here.
- [ ] **Cluster "RTTY only" filter** should follow the mode.
- [ ] **PSK Skimmer**: decoders across the passband, like fldigi's signal
      browser, feeding the Skimmer list, the waterfall labels and the spot feed.
- [x] **PSK63** (2026-12-04): the PSK modem takes its symbol rate from the mode
      (`kModemTable` in `modem_mode.h`); PSK125 would be one more row.
- [ ] **QPSK31**: rarely heard, and it needs the right sideband.

## 9. Olivia

Receive and transmit work in seven modes (2026-12-04: 4/125, 4/250, 8/250,
8/500, 16/500, 16/1000, 32/1000; block code, modulator, demodulator, Mode
control, band-wide cursor, logging and ADIF, the XML-RPC modem calls,
`gtty-cli --olivia`). Open:

- [ ] **Band frequencies**: Olivia uses the PSK presets and their memory.
      Olivia has calling frequencies of its own; give it a column in
      Preferences → Bands once they have been checked against current use.
- [ ] **Lower sideband**: the tones are not turned over when the rig is on
      LSB, so nothing decodes there. PSK's "rig in the wrong mode" warning is
      all the user gets.
- [ ] **Stray blocks on noise in the 4-tone modes**, about one in ten
      minutes with the squelch at 0. Two characters per block give the score
      little to go by; a higher threshold for those modes costs sensitivity.
- [ ] **Preferences**: the search range (a quarter of the bandwidth), the
      edge tones before and after a transmission and the two-block hold have
      no setting.
- [ ] **Waterfall**: no snap to the signal on a click, and nothing shows
      which tones are in use. A tone display in place of the scope would
      help tuning by eye.
- [ ] **What was held when the transmitter is keyed** is printed at once
      (`OliviaDemod::finish`), but a block still being received is lost.
- [ ] **Contestia** is Olivia with a 6-bit character set and a shorter
      block: `olivia.cpp` would take the block length and scrambling code as
      parameters.
- [ ] **`gtty-cli encode`** for PSK and Olivia (the tests use the modulators
      directly).
- [ ] **Macros per mode**, the cluster filter and the Skimmer: as for PSK31
      above.
