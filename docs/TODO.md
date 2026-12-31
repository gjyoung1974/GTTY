# gtty: open items

Reviewed 2026-11-15 at `0d27bd1` (v0.3.2 plus the merges up to #36). The unit
tests pass (26 of 26; the seven integration tests are opt-in and were skipped).
Sections 2 and 5 were worked through on 2026-12-05 (47 unit tests by then);
sections 1 and 6 and the small items of 4 and 5 later the same day.

This file has no front matter on purpose: `tools/build_wiki.py` and
`docs/_config.yml` leave it out of the manual.

## 1. Open issues

- [x] **#157 CW receive decoder** (2026-12-31, `feat/cw-receive`): section 10.
- [ ] **#60 Wideband IQ source** (PipeWire IQ, SoapySDR, TCI) for the spectrum
      and the Skimmer. The only issue open on GitHub; not started.
- [x] #35, #31, #7, #14 and the umbrella #6 are closed on GitHub. What they
      left unconfirmed on the air is in section 7.
- [x] **#32 Radio's built-in decoder on single-port Icoms.** Both models are in
      `docs/decoders.md`. Still unverified from #15: line breaks in a QTC series
      on the IC-7610 (section 7).
- [ ] **Delete the branch `feature/channel-sim-soft-voter`** (2026-11-21, no
      pull request). Its HF channel simulator and benchmark and its changes
      to the vote's noise gate are on `main` (section 3); its soft decisions
      in the voter measured no better than the majority and were dropped.
      `feature/best-guess-below` is merged (#70, #71) and can be deleted too.

## 2. Documentation that no longer matches the code

- [x] `docs/ARCHITECTURE.md`, MatchedFilterDemod section, and the README
      benchmark table named the old Fast and Narrow engines. Both now describe
      Normal and Flutter, with numbers from 2026-12-04 (see Measurements in
      `docs/ARCHITECTURE.md`).
- [x] `docs/ARCHITECTURE.md`, Threads: said the XML-RPC accept loop serves
      "one connection at a time". It now says what `xmlrpc_server.cpp` does
      (every connection on one thread, one request handled at a time) and
      lists the threads that were missing: spot feed, cluster, the radio's
      decode port, callbook, the logbook forwarders, PSK Reporter's resolver.
- [x] `docs/ARCHITECTURE.md` did not cover the newer parts. "Around the
      modem" now has the radio decode port, the separate PTT port, sideband
      following, trailing-noise separation, line breaks, RX highlighting, the
      waterfall's noise floor, the spot feed, the cluster client, the fllog
      and Xlog forwarders and the keyring.
- [x] `docs/development.md` step 6 referred to tables in this file. It now
      points at `docs/ARCHITECTURE.md`.
- [x] `README.md`: title, Layout and the name ("gtty" for the program
      throughout; GTTY is only the repository) corrected.
- [x] `README.md` repeated large parts of the manual (FT-710 setup,
      GridTracker, FSK notes, macOS notes, the benchmark). It is now an
      overview of 112 lines that links to the manual page for each subject.
- [x] `data/io.github.gtty.metainfo.xml.in`: description rewritten, a help
      URL added, the release entry has a description. `appstreamcli validate`
      passes. The `<screenshots>` block was already there.
- [x] The release description in the metainfo was text in a template, the same
      for whatever version was built. `cmake/GttyReleases.cmake` now writes the
      `<releases>` from git: the version being built with the subjects of the
      commits since the tag before it (merges, tests, CI, docs and chores left
      out; marked a development release between tags), then the ten tags
      before it with their dates and release pages. A release still needs only
      its tag. CI validates the result with `appstreamcli`.
- [ ] A build from a source tarball (no git) gets one release entry that points
      at the release page, with no list of changes.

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
      Added 2026-12-26 to `tools/bench_rtty.py`, from recordings that were
      lying unused: a clean 850 Hz test tape with a known text (the scorer
      now takes a whole transcript, `--ref-file`), and two ten-minute
      captures of two steady tones, which are not RTTY and should print
      nothing. Neither is a second station on the air. Four more files
      (`random170`, `random850`, `Afsk22msPerBit`, `spiceaudio`) are a random
      bit stream at 45.45 baud with no start or stop bits: no use for a
      character error rate.
  - [x] On the test tape the ML engine garbled the first fifteen characters
        of the line after the heading (`THE QUICK BROWN` came out as
        `TGTD))/+'492,`). The cause was the character period being learned too
        slowly, as in `test_ml` on a clean signal with one stop bit; with that
        fixed the tape is read without an error (2026-12-27).
  - [x] **The recordings were run again** on 2026-12-27 with the changes of
        2026-12-26 (the ML engine's two filters, one tone alone in all four
        engines, B's Selective preset): Measurements in `docs/ARCHITECTURE.md`
        and the table in `docs/decoders.md`. 40 m as it was, 20 m a little
        better, nothing printed on the two steady tones.
- [x] **HF channel simulator and benchmark** (`core/dsp/hf_channel`,
      `tests/bench_channel.cpp`, `gtty-cli channel`): error rate per engine on
      the ITU-R F.1487 channels, the same on every run. See
      `docs/development.md`.
- [x] **In contest traffic the best guess was far behind the Correlator
      alone**: the ML engine, which can carry a character alone, carried the
      noise after each transmission into it, and nothing separated one
      transmission from the next. A and B now count as one witness, it takes
      two witnesses to start a transmission, what one witness reads without
      being sure of it waits for a sound decision, a transmission ends after
      three characters without one, and a space follows it.
      `bench_channel --seeds 4`, 2026-12-05, 2,200 characters per point:
      white noise at +6 dB 16.4 % to 1.8 % (Correlator 5.8 %), mid-latitude
      moderate fading at +6 dB 18.6 % to 6.1 % (9.4 %); ahead of every single
      engine at all 60 points, where it was at 13. The W6IWI recordings:
      2.2 % to 2.0 % and 0.9 % to 0.8 %. Needs on-air confirmation.
- [ ] **In continuous text at -6 and -3 dB on the fading channels the best
      guess is up to five points behind the ML engine** (mid-latitude
      moderate at -6 dB: 40.7 % against 35.9 %), and the new gate cost up to
      2.4 points there: a stretch that only the ML engine reads is taken for
      the end of the transmission. The mean over all points is unchanged
      (15.5 %).
- [ ] **From the comparison with fldigi's receiver** (2026-12-26, Against
      fldigi's receiver in `docs/ARCHITECTURE.md`). Done: the ML engine's long
      filter, its reading of one tone alone, B as the narrow engine. Open:
  - [ ] On the three fastest-fading channels at +6 and +10 dB the ML engine
        and the best guess are about a point worse than before: the long
        filter is in use until the start and stop bits have shown that the
        short one reads better.
  - [ ] The best guess still trails the ML engine at -9 to -3 dB in
        continuous text (55.0 % against 50.7 % at -9 dB), the item above
        this one; it is where fldigi is still ahead of the best guess at 5
        of 70 points. A, B and the Correlator are 3 dB and more behind the ML
        engine there, so it reads alone and the gate takes that for the end
        of the transmission. Halved on 2026-12-27 by voting on the cube of
        the confidence (at -6 dB 33.5 % to 31.9 % against the ML engine's
        30.4 %, at -3 dB 20.3 % to 18.9 % against 18.1 %; ahead of it from
        0 dB up). What is left is the gate's price: letting the ML engine
        carry a character alone at a strength of 0.3 gained 0.2 points in
        text and cost 1.8 in contest traffic, where it prints noise after
        each transmission.
  - [x] Contest traffic on the high-latitude disturbed channel was worse
        with the ML engine's long filter (28.2 % to 29.1 %). 27.5 % with the
        vote on the cube of the confidence; single points are still up to
        3 points worse than before the long filter (+3 dB, three seeds).
  - [ ] What is known about the text, first step done: in figures a digit
        is believed before a rare sign where engines disagree
        (`Voter::prior`, 14.1 % to 13.8 %). Open: the same inside the ML
        engine, on its soft bits, and words (callsigns from MASTER.SCP, the
        shape of an exchange) in place of single characters. Blank and the
        figures shift as unlikely were tried and cost more than they gave.
  - [ ] A one-bit filter in the Correlator (0.5 bit now) with an acceptance
        score of 0.36 read weak signals better (its mean error in continuous
        text 35.1 % to 31.3 %) and strong ones in contest traffic worse (8.7 %
        to 13.1 % at +10 dB); the best guess gained and lost the same. Not
        taken. Two filters as in the ML engine might give both.
  - [x] A, B and the Correlator did not read a signal with one tone gone.
        They do since #127 (their ATC goes over to each tone against half its
        own level when the levels have stayed apart, and AFC keeps to a tone
        that is there). With the space tone 30 dB down at 0 dB in white noise:
        A 4.2 %, B 1.0 %, the Correlator 7.5 %, the ML engine 0.5 %, the best
        guess 0.1 %, fldigi 44.3 %.
  - [ ] The benchmark holds a tone down steadily (`--tone-down`). A fade
        that sweeps over one tone and back would be the truer test, and no
        recording here has one.
  - [ ] fldigi shapes its AFSK: two oscillators, each keyed through a sinc
        low-pass (`SymbolShaper`, 150 baud), so the envelope dips at each
        transition and the amplifier has to be linear. MMTTY band-passes a
        hard-keyed tone instead (envelope ripple about 4 %). gtty does neither
        (power beyond 500 Hz from the middle: -40 dB, -70 dB with MMTTY's
        filter). It also has pseudo-FSK (a keying tone on the right channel),
        which gtty has not.
  - [ ] fldigi's AFC is not better than gtty's; its signal search
        (`searchUp`, `searchDown`: the next pair of peaks a shift apart in the
        spectrum) is something gtty has only in the Skimmer.
  - [ ] Not from fldigi, and what would put gtty past every decoder of its
        kind: a decision over the sequence of characters and not one at a
        time. The shift state, the unshift on space and what a callsign or a
        contest exchange can look like (MASTER.SCP is already loaded) are
        known beforehand, and none of the engines uses any of it.
- [ ] **Contest support**, first part done: a contest is set under
      Preferences → Contest (three known by name: CQ WW RTTY, CQ WPX RTTY,
      ARRL RTTY Roundup; any other by its Cabrillo name), with the exchange
      sent (`<XCHG>`), a dupe check that keeps to the contest, the claimed
      score, Cabrillo export, and the N1MM Logger+ UDP broadcasts (AppInfo,
      RadioInfo, contactinfo). Still to do:
  - [x] Multipliers and scoring, from a country file (`cty.dat`, read by
        `core/log/cty.cpp`): the claimed score of the three contests in the
        window, in the Cabrillo log and in the N1MM packets, and the country
        of a call in the info label and the Skimmer list. The rules were
        read on the sponsors' pages on 2026-12-23.
  - [ ] The country file reader was written from the format as remembered
        and tried on a cut made by hand: country-files.com refuses
        programs, so neither its format page nor a real `cty.dat` was read
        here. Load a real one and look up a dozen calls. For the same
        reason gtty does not fetch the file itself; ask AD1C before adding
        that.
  - [ ] Scoring leaves out: the off-time and band-change rules, the
        24 hours of a single operator in the Roundup, separate serial
        numbers by band for multi-transmitter WPX entries, and what CQ WW
        gives for a QSO with a station at sea (taken as no points).
  - [ ] Show the country and the new multipliers in the band map as well,
        and fill the zone in Exch rcvd from the country file in CQ WW.
  - [ ] Enter-sends-message and automatic exchange grab.
  - [ ] More contests by name (BARTG, WAE RTTY, NAQP RTTY, JARTS, Makrothen):
        their Cabrillo names and QSO lines have to be read from the
        sponsors' pages first.
  - [ ] The N1MM contest names (`CQWWRTTY`, `CQWPXRTTY`, `ARRLRTTY`) are
        from memory; the packet layout was checked against N1MM's manual
        (External UDP Broadcasts, read 2026-12-23). No listening program
        has been tried, and none is known to refuse `<app>GTTY</app>`.
  - [ ] Cabrillo export from `gtty-cli`, which would also let a test read
        the file the window writes.
- [x] **Wavelog upload** directly (#83, with LoTW and QRZ.com; what is left of
      it is in section 4). Cloudlog itself is not done: Wavelog's older API is
      Cloudlog's, so it may work as it is, but nobody has tried.
- [ ] **Flatpak** packaging and a Flathub submission (needs the metainfo
      items in section 2).

## 4. Logbook

The logbook can add, list recent QSOs, search by call, check dupes and export
ADIF. Missing:

- [ ] A logbook window: browse, search, edit and delete QSOs. Today a
      mistake in a logged QSO can only be fixed in the SQLite file.
- [ ] ADIF import, so an existing log gives worked-before and dupe status.
- [ ] Export of a selection (date range, contest) instead of the whole log.
- [ ] Online logbooks (LoTW through TQSL, QRZ.com, Wavelog; Wavelog suggested
      by Michel) are written and tested against stand-ins only. Still to do:
      a first real upload to each (see section 7); TQSL's exit statuses and options were
      checked against ARRL's command-line page on 2026-12-05 and agree;
      QRZ.com's `RESULT=AUTH` is still from memory (their page refuses
      automated readers: read it in a browser); whether Wavelog's older API reports a duplicate
      is not known; Wavelog could take a whole batch in one request; the
      station location could be picked from `GET /api/v2/station`; no
      download of confirmations; eQSL and Club Log are not there.
- [ ] World Radio League (#100, suggested by KG5EIU) is written from its
      OpenAPI description (API 1.1.0, read 2026-12-22) and tested against
      stand-ins; only the shape of its `401` answers was seen from the real
      service. Still to do: a first real upload (section 7). A long run from
      the menu goes one QSO a request and waits out the 60-a-minute limit;
      its ADIF import (`POST /v1/imports`) would take a whole log at once
      but answers for the file, not for each QSO. The logbook is typed by
      name; it could be picked from `GET /v1/logbooks` in Preferences.
- [ ] Retry for QSOs that could not be forwarded. If the logbook program is
      unreachable the QSO stays in gtty only and the operator has to export it
      by hand.

## 5. Code health

- [ ] **The codec2 engine** runs on a copy of an FSK modem that has lost its
      home. codec2 2.0.0 (December 2026) removed the modem, Homebrew moved to
      2.0.0 on 2026-12-31 and the macOS build broke; as a stopgap gtty now
      builds the files from horusdemodlib in `src/core/modem/horus_fsk` (its
      README lists the two local changes) and no longer links libcodec2.
      Decide what the engine should be: keep the copy and follow
      horusdemodlib, send the leak fix and the per-tone output upstream, or
      replace it with a decoder that fails differently from the in-house
      engines (minimodem's or fldigi's demodulator were looked at;
      liquid-dsp's `fskdem` has no symbol timing of its own). It does not
      vote by default, so dropping it is an option too.

- [x] **Split `src/gui/main_window.cpp`** (3,429 lines). It is seven files
      of the same class by subject, the largest 1,080 lines, with
      `main_window_impl.h` as their shared private header; the table is in
      `docs/development.md`. The code was moved, not rewritten.
- [x] **XML-RPC method dispatch moved into `src/core`**
      (`net/fldigi_rpc.cpp`) behind the `FldigiHost` interface, which the
      window implements. `tests/test_fldigi_rpc.cpp` calls every method
      against a stand-in.
- [ ] `gtty-cli` could now serve loggers headless: it needs a `FldigiHost`
      of its own on top of `Receiver` and `Transmitter`.
- [x] **Callbook password** is kept in the system keyring (libsecret on
      Linux, Keychain on macOS) and taken out of the configuration file; the
      file remains the fallback when no keyring answers
      (`src/gui/secret_store.cpp`). Tried on Linux against a private GNOME
      Keyring: migration from the file, reading back at the next start, and
      the message when the keyring has no such password.
- [ ] The macOS Keychain half of `secret_store.cpp` has not been compiled or
      run: no Mac here. The macOS CI job will build it; storing and reading a
      password needs trying on a Mac.
- [x] Changing the callbook username (or the service) takes the old account's
      password out of the keyring. Not when another profile is loaded: its
      account is its own. Two profiles with the same account share the one
      entry, so changing it in one leaves the other to ask for it again.
      Compiled, not tried by hand against a keyring.
- [ ] The QRZ.com logbook key (kept per callsign) and the Wavelog key (per
      site address) are still left behind when the call or the address changes;
      so is the World Radio League key (per callsign).
      Left so on purpose for the first: a second call's key is worth keeping.
- [x] **Unit tests added** for `log/adif`, `log/logbook` and `log/grid`
      (`test_log`), `transmitter` (`test_transmitter`: AFSK text and echo,
      stop, abort, Tune, CW ID, PTT events), `dsp/resampler`, `dsp/spectrum`
      and `audio/wav_file` (`test_dsp_io`) and `rig/fsk_keyer`
      (`test_fsk_keyer`, the UART method on a pty). They found two bugs, both
      fixed: after an abort the rest of the RTTY character that was cut short
      went out at the start of the next transmission, and `writeWavFile`
      wrapped samples above full scale round instead of clipping them.
- [ ] `rig/fsk_keyer` timing on a real port is not tested: a pty takes any
      baud rate and keeps no time, and has no DTR or RTS. `test_fsk_keyer`
      checks that the UART method keeps time itself on such a port (#111);
      the rate on the line and the bit-bang timing still need a serial port
      (or a loopback adapter and a logic analyser).
- [x] `Logbook::isDupe` and `Logbook::find` compare without regard to case in
      SQL (`COLLATE NOCASE`), so a caller cannot get it wrong.
- [x] **Sanitizer builds**: `-DGTTY_SANITIZE=address` (ASan, UBSan, leaks)
      and `-DGTTY_SANITIZE=thread`. All unit tests pass under both (47 and 40
      of them; the GTK text test is left out under TSan), with nothing found
      in gtty's code. What other libraries do is named in `tests/lsan.supp`
      and `tests/tsan.supp`. A `sanitizers` job in the workflow runs both.
- [x] The `sanitizers` CI job passes on the x86_64 runner (both, in #85).
- [ ] The window has had one session under ASan and UBSan (receive on a
      virtual sound device, mode changes, XML-RPC calls: nothing found).
      Transmit, the dialogs and a rig have not been through it.
- [ ] **Translations**: no gettext; every string in the interface is English
      in the source. Left open on purpose. It means marking some hundreds of
      strings across `src/gui` (many are built by concatenation and would
      have to become format strings first), a `po/` directory in the build
      and the packages, and then someone to translate: worth starting when a
      translator asks, not before.

## 6. CI and packaging

Written on 2026-12-05. What is ticked has run on GitHub's runners (#85).
Since 2026-12-28 (#142) the two macOS jobs run on the project's own Mac, a
self-hosted runner; a pull request from a fork still runs on GitHub's.

- [x] **macOS arm64: `test_ml` and `test_olivia` failed** in the `test-macos`
      job, on `main` as well. The tests' noise came from
      `std::normal_distribution`, which libc++ and libstdc++ compute
      differently, so limits measured on Linux were tried against another
      noise on macOS. `GaussianNoise` in `tests/rtty_sim.h` is the same
      everywhere, and bit for bit what libstdc++ gave, so no number measured on
      Linux moved.
- [x] `test_fsk_keyer` failed now and then under riscv64 emulation: it gave a
      queued character 300 ms to arrive. It waits for the character now.
- [x] `brew update` not answering for a tap no longer fails the macOS jobs, and
      a newer push cancels the run before it (not on `main` or a tag).
- [x] **Integration tests in CI.** `tlf_integration`, `cqrlog_integration`,
      `log_forwarding`, `online_logs` and `spot_feed` run on every push in the
      `test` job, under Xvfb with `rigctld` and PulseAudio's null output (a
      runner has no sound card, and without one the AFSK transmitter never
      gets through a message); a skipped one fails the job. The two Not1MM
      tests run nightly in `.github/workflows/integration.yml` with Not1MM
      from PyPI.
- [x] The nightly workflow runs: all seven pass on the runner. Its first run
      failed in `not1mm_gui` on Not1MM 26.12.3, which names its exchange boxes
      as N1MM does (`window.fields`); the test finds them either way.
- [x] **`test_text_append` in CI**: the `test` job runs ctest under `xvfb-run`
      and fails if this test reports "skipped".
- [x] `test_secret_store` runs in CI, in the `test` job's D-Bus session with a
      `gnome-keyring-daemon` unlocked for it and an empty data directory, and
      fails the job if it reports "skipped".
- [ ] **macOS Intel**: not built or tested in CI, and no `.dmg` is built
      (arm64 only). Left as it is.
- [ ] **macOS signing and notarization**: the app is unsigned, so the first
      launch needs Control-click, Open, or `xattr`. Needs an Apple Developer
      ID and its certificate as repository secrets.
- [x] **lintian** fails the `deb` job on errors and warnings
      (`--fail-on error,warning`); all eight packages pass it. The desktop
      entry gained the `Keywords` lintian asked for.
- [x] **AppImage Hamlib** moved from 4.6.2 to 4.7.2 (released 2026-06-21);
      the x86_64 and aarch64 AppImages build with it.

## 7. Needs on-air or hardware confirmation

- [ ] Uploads to LoTW (a real TQSL with a certificate, with and without a
      passphrase), to a QRZ.com logbook, to a Wavelog site (a `wl2_`
      token and an older key) and to World Radio League (the default
      logbook, and one given by name).
- [ ] Line breaks in a QTC series from the IC-7610's own decoder (#15, #32).
- [ ] The space before end-of-transmission noise (#14) on real signals: a
      fade of two or more characters can add one.
- [ ] Middle-click paste from the receive panes (#7) failed on one Wayland
      setup with GTK 4.24; a selection that reaches the end of the text grows
      as characters arrive, which may be the cause.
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
- [ ] The PSK and Olivia work of 2026-12-05, by hand in the window and on
      the air: the header-bar warning with a rig in RTTY, the IMD figure
      against another program's on the same signal, the PSK Skimmer on a busy
      14.070, QPSK31 with a station running fldigi (both sidebands), Olivia
      and Contestia on LSB, the click snap and tone display on real signals,
      the Olivia band buttons, and the macro set changing with the mode.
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
ADIF as PSK31, the XML-RPC modem calls, `gtty-cli --psk31`). Done on
`feat/psk-olivia-todo` (2026-12-05), on simulated signals and in the window on
a virtual sound device; none of it on the air:

- [x] **Rig mode warning** in the header bar for as long as the rig is in RTTY
      or CW with no rig mode on TX set; it also says when no audio output is open.
- [x] **Keying method warning**: said once, in a toast, when an audio mode is
      chosen or keyed with FSK or CAT text keying set for RTTY.
- [x] **Preferences**: carrier, AFC range, postamble, and an audio level apart
      from the AFSK level (a configuration saved before keeps the AFSK level).
- [x] **Macros per mode**: a second set of twelve for PSK, Olivia and Contestia.
- [x] **`modem.get_id`** answers fldigi's number for the mode (4.2.13's
      `globals.h`).
- [x] **`gtty-cli encode --psk31`**, and `--psk63`, `--qpsk31`, `--qpsk63`.
- [x] **IMD readout** under the phase scope.
- [x] **Waterfall zoom**: 2x, 4x, 8x around the cursor.
- [x] **Stray characters before a signal**: a carrier detect on the preamble,
      or on a signal that reads, closed by the postamble.
- [x] **Cluster filter** follows the mode (RTTY, PSK, or Olivia and Contestia
      by name).
- [x] **PSK Skimmer**: a decoder on every signal found in the spectrum.
- [x] **PSK63** (2026-12-04): the PSK modem takes its symbol rate from the mode
      (`kModemTable` in `modem_mode.h`); PSK125 would be one more row.
- [x] **QPSK31** and QPSK63, following the rig's sideband.

Open:

- [ ] **QPSK against fldigi.** The convention (code, phase steps, sideband) is
      from reading fldigi's source; no fldigi signal has been decoded and
      fldigi has not decoded gtty's. Olivia was checked with fldigi's classes
      in a harness; the same could be done for `psk.cxx`.
- [ ] **QPSK's carrier detect costs 3 to 4 dB** against BPSK in white noise
      (a few characters lost at the start at -5 dB SNR, unreadable at -9 dB).
      A gate that reads the Viterbi decoder's path metric would do better
      than one on the phase quality.
- [ ] **PSK Skimmer**: a decoder arrives a second or two after a signal does,
      so the start of a first transmission is missed; a few seconds of audio
      kept back and replayed into a new decoder would catch it. Not measured
      on a crowded band or for CPU with 24 decoders running.
- [ ] **Keying warning** is once per session; the IMD figure has no S/N shown
      with it.

## 9. Olivia

Receive and transmit work in seven modes (2026-12-04: 4/125, 4/250, 8/250,
8/500, 16/500, 16/1000, 32/1000; block code, modulator, demodulator, Mode
control, band-wide cursor, logging and ADIF, the XML-RPC modem calls,
`gtty-cli --olivia`). Done on `feat/psk-olivia-todo` (2026-12-05), on simulated
signals and against fldigi's classes; none of it on the air:

- [x] **Band frequencies**: a column of its own in Preferences → Bands, with
      the 8/250 calling frequencies as dial frequencies (signal 1500 Hz up)
      and its own memory. 6 m is a guess from where 16/500 is spotted.
- [x] **Lower sideband**: tones turned over on receive and transmit while the
      rig is in LSB or PKTLSB (`--lsb` in gtty-cli).
- [x] **Stray blocks on noise in the 4-tone modes**: a signal must score for
      three blocks running. Eight hours of noise: 4/125 49 → 9 stray blocks,
      4/250 70 → 12, 8/250 10 → 0, with no loss at -16 dB.
- [x] **Preferences**: search range, edge tones, and the hold (two blocks,
      one or none).
- [x] **Waterfall**: a click lands on the middle of a signal's band, and a
      tone display takes the scope's place.
- [x] **The block in progress when the transmitter is keyed** is printed if
      half of it is in and it reads clearly.
- [x] **Contestia**, the same seven combinations.
- [x] **`gtty-cli encode`** for PSK, Olivia and Contestia.
- [x] **Macros per mode** and the cluster filter. The Skimmer is PSK's and
      RTTY's only.

Open:

- [ ] **Contestia's strays**: with blocks half as long it prints more on noise
      than Olivia (28, 47 and 3 stray blocks in eight hours for 4/125, 4/250
      and 8/250).
- [ ] **A transmission of fewer than three blocks** is never confirmed and so
      not printed with the full hold (six seconds in 8/250; a real one is
      longer, with its edge tones not counted).
- [ ] **Less hold, more noise**: how many strays the one-block and no-hold
      settings print has not been measured.
- [ ] **An Olivia Skimmer** is not planned: the modes are too many to try at once.
- [ ] **Band frequencies** are from published lists (2026-12), not from
      listening; 40 m differs by region (7.0715 here, 7.0385 also used).

## 10. CW

From issue #157 (2026-12-31, `feat/cw-receive`): the Mode
control's **CW**, decoded by the engine of cwsweep (`src/core/modem/cwsweep`,
its commit `7e9bd9f`) behind `CwDemod`, which prints the station nearest the
cursor. With it: a tone setting and band frequencies of its own, speed in the
AFC readout, sending through the rig's keyer over CAT, a K1EL WinKeyer or as a keyed audio tone, ADIF and Cabrillo
`CW`, the cluster filter, fldigi's modem name and number, `gtty-cli --cw`
(decode, listen, and a test signal from encode). On simulated signals only.

- [ ] **On the air.** Nothing of it has been tried on a receiver: hand-sent
      CW, a contest pile-up, a narrow CW filter, the rig in CW against a
      sideband for the logged frequency (section 7's kind of item).
- [ ] **The rig's pitch.** With the rig in CW the logged frequency takes the
      *Tone* setting for the rig's CW pitch. Hamlib can read the pitch of many
      rigs (`RIG_LEVEL_CWPITCH`); read it instead of asking.
- [ ] **CW Skimmer.** The engine reads every station in the passband already;
      only the one under the cursor is printed. The others, with the
      callsigns cwsweep's `callsign.cpp` finds, belong in the Skimmer list, on
      the waterfall and in the spot feed.
- [x] **A tuning display** in place of the empty scope: the keying envelope of
      the station being read (`CwKeyScope`, `XyScope::Mode::Keying`), with
      Speed and Pitch controls under it.
- [ ] **The scope from the decoder**: its dits and dahs as the engine decides
      them, in place of a circuit of the scope's own.
- [x] **Sending CW**: through the rig's keyer over CAT (Hamlib `send_morse`),
      a K1EL WinKeyer (`WinKeyer`, asked for in #157), or as a keyed audio
      tone (`CwModulator`).
- [ ] **Sending on the air.** None of them has keyed a transmitter, and the
      WinKeyer code has met only the simulator written from K1EL's manual
      (`tests/winkeyer_sim.h`). The keyer's
      pacing is counted, not read from the rig: Hamlib's `rig_wait_morse`
      or the rig's buffer state would say when it has finished.
- [ ] **The WinKeyer on Windows** (`winkeyer_win.cpp` is a stub, as
      TinyFSK's is), its paddle mode, sidetone, weight and PTT lead and tail
      as settings, and following its speed pot.
- [ ] **A key line on DTR or RTS.**
- [ ] **Prosigns in sent text** (`<AR>`, `<SK>`, `<KN>`), as the decoder
      prints them.
- [ ] **One Morse table.** `cw.cpp` (the CW ID) and `cwsweep/morse.cpp` each
      have their own; the CW ID's has no prosigns.
- [ ] **Keeping `cwsweep/` in step** with cwsweep: the two differences are in
      its README. Send `ChannelInfo::idleSec` upstream.
