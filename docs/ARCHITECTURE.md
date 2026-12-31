---
title: Architecture notes
nav_order: 18
---

# gtty architecture

## Why we wrote the modem ourselves

There is no reusable Linux library at the level of the Windows RTTY engines hams
consider modern (MMTTY, 2Tone, Gritty). fldigi's modem is good but is application
code (GPLv3, tied to fldigi's framework); minimodem is a program; libcodec2 and
liquid-dsp provide synchronous M-FSK demodulators without start/stop framing.
So gtty uses libraries for primitives (FFTW, libsamplerate, PortAudio, Hamlib,
libsndfile, SQLite) and owns the RTTY-specific DSP, which is what makes parallel
decoders, the maximum-likelihood character decoder and skimmer-style decoding possible.

## Signal path

```
sound card ──PortAudio──▶ SPSC ring ──▶ Receiver thread
                                          │ libsamplerate → 12 kHz
                                          ├─▶ SpectrumAnalyzer (4096-pt, Blackman-Harris) ─▶ waterfall
                                          ├─▶ DecoderBank
                                          │     ├─ 0 MatchedFilterDemod "A" (Normal preset)
                                          │     ├─ 1 MatchedFilterDemod "B" (Selective preset)
                                          │     ├─ 2 CorrelatorDemod (joint-timing character correlator)
                                          │     ├─ 3 MlDemod (maximum-likelihood characters, timing kept through fades)
                                          │     └─ 4 Codec2Demod (codec2's FSK modem; off by default)
                                          │           │ chars per engine + CodeEvent{code, confidence, end sample}
                                          │           ▼
                                          │       Voter ──▶ "best guess" text slot (= bank.size())
                                          └─▶ Skimmer: MatchedFilterDemod every step across the passband
                                                      │ chars / scope / status / skimmer text
                                                      ▼
                                                  EventQueue ──▶ GTK main loop (30 Hz poll)
```

### MatchedFilterDemod (src/core/modem/matched_filter_demod.cpp)

1. Two complex mixers translate the mark and space tones to baseband.
2. Each baseband is filtered by a boxcar or Hann FIR (boxcar = true matched filter
   for rectangular FSK; Hann = better adjacent-signal rejection). Sliding complex
   sums compute the same window in constant work per sample, including for Skimmer.
3. Envelopes are normalized by per-tone peak followers (ATC, ~250 ms). The
   decision variable is `d = m/mpk − s/spk` in [−1, 1]. When the two levels have
   stayed apart (6 to 14 dB, over 0.6 s), each tone is read against half its level
   and counted by that level instead, so that one tone alone is read on or off and
   the noise of the missing one is not brought up to full scale (`AtcDecision` in
   `rtty_demodulator.h`, after W7AY's ATC and what MMTTY's does).
4. Asynchronous framing: a mark→space transition opens a character; each bit is
   decided from the mean of `d` over the middle third of the bit period; the start
   bit is verified at its center and the stop bit must be mark, else the character
   is dropped (framing error counter).
5. AFC: the instantaneous frequency of whichever channel carries the tone is
   averaged over strong bits and the LOs are moved by 35 % of the error per
   character, clamped to ±afcRange. A tone more than 12 dB below the other is not
   measured: with one tone gone the AFC otherwise follows what is left in its
   filter, 20 to 60 Hz off the signal. Works for signals within ~±1 baud of the
   filters per step, iterating out to the range limit.
6. Quality = EMA of |d| at bit centers, where a clean tone reads about 1 with ATC
   on or off; the squelch slider (0..1) gates output below it. The correlator's
   quality is its correlation score on the same scale, so one slider fits all engines.
7. Each engine keeps scope points from its own two filtered channels, but the
   tuning scope is fed by `ScopeTube` (`core/dsp/scope_tube.h`) in the receiver:
   two broad resonators on the mark and space tones, which follow the first
   engine's AFC, give the mark-X / space-Y crossed ellipses of a terminal unit.

Optional experimental spectral acquisition looks for two consistent, unambiguous
tone peaks in the AFC range before phase tracking. It is off by default: a
neighbour can be mistaken for the wanted pair. It has not been assessed off-air.

Optional experimental delayed normalized LMS removes predictable carriers ahead of
RTTY decoding. It is off by default because it can remove the wanted signal. The
filter operates on the Skimmer and waterfall too. It has not been assessed off-air.

Measured in `tests/test_modem.cpp`: error-free at 10 dB SNR (3 kHz noise
bandwidth), a few errors at 3 dB, 40 Hz offset pulled in by AFC, clean at
48 k / 44.1 k / 8 k input rates, 75 baud / 850 Hz reverse.

Tuned on off-air recordings with `tools/bench_rtty.py` (2026-11-08): a Hann
window did far better than a boxcar on a 40 m beacon with deep QSB (the boxcar
lost 30 % and more), and bit integration over the middle third of the bit was
best. The filter lengths and ATC time constants that came out of it are the
presets under Decoder modes below; the bank runs Normal and, since 2026-12-26,
Selective (Flutter before: see Against fldigi's receiver below).

### Transmit (src/core/transmitter.cpp)

Text → line wrap, when a column is set → `BaudotEncoder` (LTRS/FIGS insertion,
unshift-on-space mirrored from the receiver) → one of:

- **AFSK**: `RttyModulator` generates phase-continuous FSK with fractional bit
  timing and 4 ms envelope ramps; runs inside the PortAudio output callback.
- **FSK UART**: `FskKeyer` sets the port to 45/50/75/100 baud 5N2 (5N1 for one stop bit) — termios2
  `BOTHER` on Linux, the `IOSSIOSPEED` ioctl on macOS — and writes the 5-bit
  codes. Pacing is by the clock, one character ahead of the UART at most: a
  write returns when the driver has the byte, and a USB adapter or a UART's
  FIFO takes a whole message at once, after which `TIOCOUTQ` reads empty and
  `tcdrain()` returns with the text still going out. Those two are used as
  well, for a port that is slower than the clock says. Echo and
  end-of-transmission track the real keying this way; by the queue alone the
  transmission ended, and PTT dropped, on the first characters (issue #111).
  An FTDI chip cannot send that frame at all (eight data bits for five, and an
  FT232R no slower than 183 baud, while `ftdi_sio` accepts both settings), so
  `open()` refuses the method on a port whose sysfs driver is `ftdi_sio`.
- **FSK DTR/RTS**: bit-banged against absolute `steady_clock` deadlines, so the
  sleeps cannot accumulate drift.
- **CAT text**: 24-character chunks through Hamlib `rig_send_morse` (`KY`).

PTT via Hamlib (`rig_set_ptt`, CAT or DTR/RTS line). Graceful stop drains the
queue, sends a trailing LTRS, drops PTT and restores the rig mode.

## GridTracker2 / WSJT-X UDP (src/core/net/wsjtx_udp.cpp)

Hand-rolled QDataStream encoder/decoder (big-endian, magic `0xadbccbda`,
schema 2). Outgoing: Heartbeat, Status, Decode, Clear, QSO Logged, Logged ADIF,
Close. Incoming: Reply, Halt TX, Free Text, Clear, Close. RTTY text is free
form, so the GUI shapes each heard callsign into a WSJT-X-looking message
(`CQ CALL GRID` or `MYCALL CALL GRID`) that GridTracker's parser understands;
grids are picked up from the same RTTY line when present. Non-blocking UDP
socket polled from the GTK tick; no extra thread.

## PSK Reporter (src/core/net/psk_reporter.cpp)

IPFIX (RFC 7011) over UDP as described at pskreporter.info/pskdev.html: a
receiver options template (callsign, locator, software) and a sender template
(callsign, frequency, mode, information source, flowStartSeconds), sent in the
first three batches and hourly after. Spots are de-duplicated per call and MHz
for five minutes and batched every five minutes, split to stay under 1400
bytes. The GTK tick drives it; the host is resolved on a detached thread so a
slow resolver never blocks the UI.

## fldigi-compatible XML-RPC (src/core/net/xmlrpc_server.cpp, fldigi_rpc.cpp)

A small HTTP/1.1 server with a hand-written XML-RPC parser and serializer
(string, int, double, boolean, base64, array, struct, nil). One thread serves
every connection side by side (`poll`), keep-alive honoured, and calls the
handler one request at a time.

The methods themselves are `FldigiRpc` (`fldigi_rpc.cpp`): the table of what
CQRLOG, TLF, Not1MM and the others call, answered from whatever implements
`FldigiHost`, about forty questions and actions (the mode, the carrier, the
dial, transmit, the log row). The window implements it
(`src/gui/main_window_rpc.cpp`); `tests/test_fldigi_rpc.cpp` does with a
stand-in, so every method is exercised without a display. The handler runs on
the server thread, so the window bridges each call onto the GTK main loop with
`g_idle_add` and waits on a future (3 s timeout). Received text is kept in a
growing string so `text.get_rx(start, len)` offsets stay stable within a session.

Two methods are gtty's own, both experimental. `gtty.get_contest_clicks` reads
`ContestClicks` (`contest_clicks.cpp`): each double-clicked receive word is
classified as a callsign or an exchange (`contestClickAt`) and appended to a list
of the last 256 clicks,
numbered within a session; a client passes the cursor of its last answer and gets
what was clicked since, so several clients can read the same clicks.
`gtty.transmit_text` sends its argument as literal RTTY text and returns to receive
when it has gone out; it is refused outside RTTY, while transmitting and while
unsent text waits in the TX pane. The formats are in
[Integrations](integrations.md#contest-logger-click-feed-and-literal-transmit).
The server starts listening only when the window has painted its first frame:
before that the main loop can be busy for seconds on a slow machine and a
logger's first call would time out.

## Around the modem

### The radio's own decoder (src/core/rig/rig_decode_port.cpp)

Some Icoms print what their built-in RTTY decoder reads as plain characters on
a serial port. `RigDecodePort` opens that port (8N1, no CAT, read only) on a
thread of its own and hands the text over as one more pane next to gtty's
engines; it does not vote. Opening a serial port raises DTR and RTS, and the
port may be the one that keys FSK or PTT, so `open()` lets go of both lines at
once and this port is opened before the keyer and the PTT port. While gtty
transmits, what the radio sends is read and dropped.

### PTT on a port of its own (src/core/rig/serial_ptt.cpp)

PTT normally goes through Hamlib: CAT, or a DTR/RTS line on the rig's port.
With a PTT port named that is not the rig's port, `SerialPtt` keys the line
itself. Hamlib could, but only as part of an open rig and not with every
backend: NET rigctl takes its PTT method from the rigctld it connects to.
`RigConfig::pttOnOwnPort()` decides which of the two applies, and
`Transmitter::keysPtt()` keys such a line whatever "PTT through the rig" says.
A device without modem lines (a pseudo-terminal) is refused at open with the
reason, not accepted and then silently not keyed.

### Sideband following (src/core/rtty_params.h)

RTTY is received on the lower sideband by convention, mark above space in the
audio. With the rig on USB the tones arrive the other way round. With
"follow the rig's sideband" on, `MainWindow::sidebandSwap()` is true while the
rig reports USB or PKTUSB and `activeRtty()` gives the decoders and the
transmitter the configured tones exchanged (`RttyParams::swappedTones()`); the
rig's own RTTYR is left alone, since the operator chose it. The same header
holds the three conversions everything else uses for "where is this station":
`markRadioFrequency` (dial and audio tone to the radio frequency of the mark,
which is what a spot, the log row and `log.get_frequency` give),
`audioMarkForRadioFrequency` and `dialForMarkRadioFrequency`. In the rig's FSK
modes the dial already reads the mark, so only the AFC offset counts; on a
sideband the whole audio tone does. The audio modes take their sideband from
the rig mode as well: on LSB, QPSK's quarter turns and Olivia's tone numbers
are mirrored (`Transmitter::setAudioReverse`, the demodulators' `reverse`).

### Noise after a transmission (src/core/modem/trailing_noise.h)

When a station stops sending, the decoders go on printing what the band noise
spells, and the first of it lands on the last good word: "DF7CB" becomes
"DF7CBTQX". The engines know how sure they are of each character, so
`TrailingNoise` passes characters through and puts a space where a run of
confident characters turns doubtful. One doubtful character inside a
transmission (a fade, a static crash) must not split a word: the first is held
until the next shows which it was. The receiver runs one per text slot.

### Line breaks (src/core/line_breaks.h)

Stations send CR LF, CR CR LF, a bare CR, a bare LF or LF CR. `LineBreaks`
turns each of those into one line break: printing only on LF runs a CR-only
station's lines together, printing on both gives everyone else blank lines.
One per receive pane, in the window.

### Highlighting received text (src/core/log/rx_highlight.cpp)

`RxHighlighter` is given each finished word and returns the spans to mark:
callsigns, calls known from MASTER.SCP, the operator's own call, CQ, the signal
report and the exchange that follows it. Inside a longer run of characters
("QRZDL1ABCK", noise glued to a call) only calls there is a reason to expect
are looked for (the operator's, the one in the Call field, known ones): any
callsign-shaped stretch would light up in noise. The window turns spans into
text tags; the classifier has no GTK in it and is tested as text.

### The waterfall's noise floor (src/core/dsp/noise_floor.h)

The waterfall is scaled from the noise floor up. A percentile over the whole
slice is wrong when the radio's filter is narrower than the slice: most bins
then hold the filter's stopband and the band noise inside the passband is drawn
as signal. `NoiseFloorTracker` cuts the slice into overlapping blocks about
200 Hz wide, follows each block's level down at once and up only slowly, takes
the blocks near the highest settled level for the passband, and gives the
median of their current levels.

### Spot feed (src/core/net/spot_server.cpp)

gtty as a small DX cluster node: loggers connect by telnet, as to a cluster or
a CW Skimmer, and get a "DX de" line for every station the Skimmer identifies.
`spottableCall` decides what is identified well enough: a complete call that
follows DE or CQ, or is seen twice; `cqCall` picks the station calling CQ when
a channel hears the runner and its callers. Lines are in DXSpider's column
layout, which fixed-column readers such as TLF depend on, and are signed with
the operator's call and "-#". One thread accepts and writes; a client that does
not read is dropped, not waited for.

### DX cluster (src/core/net/cluster_client.cpp)

A telnet client on a thread of its own: logs in, parses "DX de" lines into
`Spot`s, keeps the connection alive and reconnects with back-off. Text from the
node is made fit to show (`toDisplayText`: control characters out, bytes that
are not UTF-8 read as Latin-1). All spots are kept; which of them the band map
shows is decided when it is drawn, by `spotMatchesMode` for the kind of mode in
use, so changing mode does not lose what was heard.

### Contests (src/core/log/contest.cpp, cabrillo.cpp; src/core/net/n1mm_udp.cpp)

A contest is its Cabrillo name. The settings hold the name, the sent exchange (`#` for the serial number) and the date its QSOs count from; `Logbook::setContest()` takes the name and the date, and from then on `isDupe()` asks only about that contest's QSOs on the band. Each QSO is stored with the name in the `contest` column, which `Logbook::open()` adds to a logbook that has none.

`cabrilloLog()` writes the header and one general `QSO:` line for each QSO from `Logbook::forContest()`; the exchange is kept as typed, so a two-part exchange is two columns by its own space. `n1mm::contactInfo()`, `radioInfo()` and `appInfo()` build the XML documents N1MM Logger+ broadcasts, element for element in N1MM's order, and `N1mmUdpSender` sends each as one datagram. `CountryFile` (cty.cpp) reads `cty.dat` and says where a callsign is: a callsign the file names whole first, then the part of a stroked call that says where the station is, then the longest prefix; the WAE-only entities are left out when asked, for ARRL's contests. `scoreContest()` (scoring.cpp) walks the contest's QSOs in order and returns the points and new multipliers of each and the totals. The window scores the whole log again after each QSO, which is a few thousand lookups at most; the N1MM packet and the Cabrillo header take their numbers from that.

### Other logbooks (src/core/net/fllog_client.cpp, xlog_client.cpp)

A logged QSO is handed on the way fldigi hands it: to fllog and QLog as one
XML-RPC call, `log.add_record`, with the QSO as an ADIF record (`adifRecord`,
fldigi style); to Xlog as one "remote data" record on its TCP port. Both go
through a `RecordForwarder`, a queue with a thread of its own, so a logbook
that is slow or switched off never holds up the window; a record that could
not be delivered is reported in the window.

### Online logbooks (src/core/log/log_upload.cpp)

LoTW, the QRZ.com logbook, Wavelog and World Radio League. The requests and
the reading of the answers are plain functions on text (`qrzInsertBody`,
`parseQrzResponse`, `wavelogRequest`, `parseWavelogResponse`,
`wrlContactRequest`, `parseWrlResponse`, `tqslCommand`, `tqslResult`), so
they are tested without a network. Every answer becomes an `UploadResult`:
accepted (taken now, or the logbook had it already), try again later (not
reached, told to wait), or a problem with the setup (key, address, station),
after which the rest of a run is not tried.

- LoTW: gtty signs nothing. The QSOs go into a temporary ADIF file and the
  operator's TQSL is run on it (`runProgram`: fork and exec, no shell, no
  standard input, a time limit); its exit status is the answer.
- QRZ.com: one form POST per QSO, `KEY`, `ACTION=INSERT`, `ADIF`.
- Wavelog: one JSON POST per QSO; a `wl2_` token goes to API v2 with a Bearer
  header, any other key to the older `api/qso`.
- World Radio League: one JSON POST per QSO to `/v1/contacts`, the key as a
  Bearer header. Its own field names, not ADIF, and it refuses a field it
  does not know. `409 DUPLICATE_CONTACT` counts as uploaded; the error's
  `code` decides what an answer means, its `message` is what the operator is
  shown. A logbook given by name is looked up once a run with
  `GET /v1/logbooks`. On `429` with a `Retry-After` of up to 90 s the uploader
  waits and sends the QSO again (60 writes a minute are allowed).

`LogUploader` is the queue, with a thread of its own, started with the first
upload. Its answers reach the window as `LogUploadEvent`; the window notes in
the logbook's `uploads` table (QSO, service) what has gone, and that table is
what *Upload QSOs* reads to find what is still to go. Closing the window ends
a TQSL run in hand; those QSOs stay to be uploaded.

### Passwords and keys (src/gui/secret_store.cpp)

The callbook password, the QRZ.com logbook key, the Wavelog token and the World Radio League key. Kept in the system keyring, not in the configuration file, which gets copied
between machines: the Secret Service through libsecret on Linux, the Keychain
on macOS, keyed by service and username. The configuration records only that
it is there. A password still in a file from an older version is moved over
the first time it is seen; when no keyring answers, it stays in the file and
the window says so once.

## Threads

- PortAudio input/output callbacks (real-time; lock-free rings only).
- Receiver DSP thread.
- Hamlib poller (mutex around every `rig_*` call).
- FSK keyer thread (UART pacing or bit-banging).
- GTK main thread polls `EventQueue` at 30 Hz and drives `Transmitter::tick()`.
- XML-RPC server: one thread for all connections, one request handled at a time.
- Spot feed server: one thread for all its clients.
- DX cluster client, the radio's decode port reader, the callbook lookups and
  each logbook forwarder (fllog, Xlog): a thread each, started when the feature
  is switched on.
- Online logbook uploads: one thread for all three, started with the first upload.
- PSK Reporter resolves its host on a detached thread; the datagrams go out
  from the GTK tick.

What crosses from any of them to the window goes through `EventQueue` or
`g_idle_add`. `tests/` run clean under AddressSanitizer, UBSan and
ThreadSanitizer (docs/development.md).

### Decoder modes (src/core/modem/decoder_bank.cpp)

`applyDecoderMode()` holds the presets for the matched-filter engines, measured
with tools/bench_rtty.py on the W6IWI off-air recordings (CER 40 m / 20 m):
Normal 0.6-bit Hann, 0.3 s ATC (5.4 % / 1.5 %); Selective 1.0-bit Hann, 0.25 s
ATC (7.3 % / 1.4 %, narrower, best on the stronger signal); Flutter 0.5-bit
Hann, 0.3 s ATC, 25 % decision cell (6.7 % / 1.8 %, for flutter paths). Custom
takes the three values from Preferences. Each engine's pane header has the
selector.

All error rates in this file are over the whole transmission (see Measurements
below). Figures from before December 2026, in commit messages and old comments,
counted only the lines a decoder printed and are higher: 9.0 % / 4.3 % for
Normal, for one.

### CorrelatorDemod (src/core/modem/correlator_demod.cpp)

Same front end as the matched filter but with a half-bit filter, producing one
soft decision d(t) per sample into a cumulative-sum ring. For every candidate
start instant (every 1/8 bit) it integrates the central 60 % of each of the seven
bit cells, requires the start cell to read space and the stop cell mark, and
correlates the five data cells with all 32 templates (edge threshold 0.03 and acceptance
score 0.30 per bit on the ±1 soft-decision scale, both tunable through `DemodConfig`
and the CLI). The first
candidate above the acceptance score opens a one-bit refinement window; the strongest
correlation in it wins, and the search resumes seven bits later. AFC averages the
frequency discriminator over the accepted character. Reported end time =
start + 7 bits, so the voter can align it with the other engines.

### MlDemod (src/core/modem/ml_demod.cpp)

The other engines find every character on its own, by a start edge or a
correlation above a threshold. In a deep fade there is neither: the character is
lost, and the next "start" is often a space bit inside a character, so a fade
costs more characters than it lasted. This engine uses what the others ignore: a
machine sends its characters back to back, each a fixed time after the last.

1. Front end: complex mixers at mark and space and two Hann filters on each, 1.5
   bits and 1 bit long, centred on the same instant and computed 16 times a bit
   into rings. The long one has the noise bandwidth of a matched filter (1.5 /
   length, 45 Hz at 45.45 baud) and reads 2 to 3 dB deeper into the noise than the
   one-bit filter the engine had alone until 2026-12-26; the short one follows a
   signal that flutter spreads by tens of Hz, which the long one smears into the
   next bit. Which is in use is decided by the start and stop bits, the two bits
   of a character that are known: how well they read through each filter is
   averaged over the last ten characters or so, and the short filter is used
   while it is 0.03 ahead. That is so on a strong signal with flutter and never
   on noise. (Taking, character by character, the reading with the better
   quality gave the low-SNR gain back and printed noise: the data bits always
   agree with themselves, more so through the wider filter.) The choice is kept
   from one transmission to the next.
2. Bit: mark envelope minus space envelope at the instant the bit is centred in
   the filter. There is no ATC: nothing is compared with a level from before the
   fade. The exception is one tone gone. Each tone's level when on is followed
   (up in a quarter of a bit, down over sixteen bits); when one has stayed under
   half the other for about a second (45 bits), each tone is read against half
   its own level and counts by that level, fully so from 14 dB apart. This is
   the ATC of Kok Chen W7AY, which fldigi applies to every bit. Applied to every
   bit here it costs on the flutter channels, where the levels lag the fades;
   keyed on levels that stay apart it costs nothing there. With the space tone
   20 dB down at +6 dB SNR the engine read 68 % of the characters wrong before
   and 0.4 % after (white noise; 68 % and 8 % with mid-latitude fading on top).
3. Character: the start bit must be space, the stop bit mark; the likeliest of the
   32 codes is the sign of each data bit. Score = sum over the seven bits;
   quality = score over the energy in them, about 0.2 on noise and 1 on a clean
   signal at any level.
4. Timing: the next character is expected one character period after the last.
   The period starts at 7.5 bits and follows the signal (7 to 8): it is the mean
   of the intervals measured between sound characters, from where one was read
   to where the next was, until ten have been seen, and moves a tenth of the way
   per character after that. (It moved a tenth from the first, measured between
   the instants the timing was left at, which lag. With one stop bit the expected
   instant was outside the instants tried by the third character, and the engine
   could settle a bit late: `THE QUICK BROWN` read as `TG G))/+'492,`.) Instants within
   0.6 bit of the expected one are scored, less 1.5 bits of score per bit of
   distance, and the best is taken however weak. With a stop bit of 1.5 bits or
   more, the half bit after the first stop bit counts in the timing too: without
   it a run of blanks reads nearly as well one bit late, as the letter T.
5. Doubt: a character whose start or stop bit reads wrong, or with a quality under
   0.35, does not move the timing and is held back. A sound one after it prints
   what was held (a fade); twelve in a row, or start and stop bits that read at
   random for a while (their running fit under 0.25), end the transmission and
   drop them.
6. Pause: a mark at 0.4 of the signal's level where the start bit should be means
   the sender paused (typing by hand, or a machine stretching a stop bit, as DWD
   does). The engine then waits for the next start edge like any teleprinter. A
   fade does not look like that, so it keeps the timing.
7. Framing: text like RYRY, or a run of blanks, reads well in more than one
   framing. When a character is doubtful after at least three in step, and for
   the first five after every search, the start and stop bits of the last five
   characters are tried at every other instant of the period; a framing that fits
   0.6 or better and 0.4 better than the one in use is taken. The same check on
   what was received before picks the framing when the receiver is tuned to a
   signal in mid-transmission.
8. Noise: one character out of nothing (quality 0.65 or more) is held until a
   second sound one follows it, or a steady mark does.

The thresholds are the `Tuning` struct in `ml_demod.h`. `tests/test_ml.cpp` covers
one, 1.5 and two stop bits, 75 baud, text typed by hand with pauses, a 40 Hz
offset, tuning in during RYRY, steady noise, fades and silence between
transmissions.

### Measurements

`tools/bench_rtty.py`, 2026-12-04. CER is the edit distance between all a decoder
printed and the whole transmission (the W6IWI beacon numbers its lines, so lost
lines count), over the transmission's length.

| | A Normal | B Flutter | Correlator | ML | Vote |
|---|---:|---:|---:|---:|---:|
| 40 m W6IWI, 14 min, weak with deep QSB | 5.4 % | 6.7 % | 3.3 % | 2.1 % | 2.0 % |
| 20 m W6IWI, 39 min, fades | 1.5 % | 1.8 % | 1.8 % | 0.8 % | 0.8 % |
| DWD 50 baud, framing errors | 5 | 3 | 0 | 0 | 0 |
| 10 min of noise, characters printed | 1481 | 1591 | 80 | 0 | 1 |

codec2 gives 9.2 % and 2.3 %. Before the ML engine the vote gave 4.3 % and 1.4 %.

On simulated signals (`tests/test_ml.cpp`, 852 characters sent with diddles, noise
12 dB under the signal in 3 kHz), a fade of 0.4 s every 2.5 s costs:

| Fade depth | Correlator | ML |
|---|---:|---:|
| 15 dB | 77 errors | 0 |
| 25 dB | 183 errors | 77 |

On a steady signal the two are alike down to 0 dB SNR.

Both tables are from before the changes of 2026-12-26 (the ML engine's two
filters and its character period, one tone gone in all four engines, AFC that
keeps to a tone that is there, B as Selective). The recordings again on
2026-12-27, with all of that:

| | A Normal | B Selective | Correlator | ML | Vote |
|---|---:|---:|---:|---:|---:|
| 40 m W6IWI | 5.5 % | 7.3 % | 3.3 % | 2.3 % | 2.1 % |
| 20 m W6IWI | 1.5 % | 1.4 % | 1.8 % | 0.7 % | 0.7 % |
| 850 Hz test tape | 0.0 % | 0.0 % | 0.0 % | 0.0 % | 0.0 % |
| Two steady tones, 2 x 10 min, characters printed | 3124 | 3024 | 20 | 3 | 0 |

The 40 m recording is where it was (ML 2.09 % to 2.26 %, the vote 2.01 % to
2.07 %: a few characters in 5,000), the 20 m one a little better (ML 0.83 % to
0.68 %, the vote 0.84 % to 0.65 %), and the tape, of which the ML engine had the
first fifteen characters of a line wrong, is read without an error: the cause
was the character period, as in `test_ml`. `tests/bench_channel` on the ten
channels, `--seeds 3`, mean over 120 points, before all of it and after: ML
24.5 % to 20.4 %, B 37.8 % to 32.9 %, the best guess 16.6 % to 14.5 %.

### Against fldigi's receiver

The numbers below are from `tests/bench_channel` with one more column: fldigi
4.2.13's RTTY receive path on the same signals, built from an fldigi source tree
by a harness that held part of fldigi's code and is not kept in this repository.
To repeat the comparison, `tools/bench_reference.py` plays recordings into fldigi
itself. 2026-12-26,
`--snr -9,-6,-3,0,3,6,10 --seeds 4`, 2,200 characters per point, mean character
error rate over the ten channels; "before" is `main` at 33da586:

| Continuous text | ML before | ML after | Best guess before | Best guess after | fldigi |
|---|---:|---:|---:|---:|---:|
| -9 dB | 58.2 % | 50.7 % | 62.7 % | 55.0 % | 57.0 % |
| -6 dB | 37.0 % | 31.1 % | 40.1 % | 34.1 % | 41.1 % |
| -3 dB | 22.9 % | 19.0 % | 24.8 % | 21.1 % | 29.9 % |
| 0 dB | 13.3 % | 11.3 % | 14.0 % | 12.1 % | 22.1 % |
| +6 dB | 4.8 % | 4.3 % | 4.3 % | 4.0 % | 14.3 % |
| +10 dB | 2.5 % | 2.3 % | 1.7 % | 1.9 % | 12.6 % |

What fldigi does well, and what was taken from it:

- **Its filter.** A raised cosine in frequency that is zero 64 Hz from the tone,
  with a noise bandwidth of 48 Hz: the matched filter's, with steep skirts. In
  white noise at -9 dB it read 20 % of the characters wrong, gtty's ML engine
  24 % and the three other engines 62 to 75 %; on the slow-fading channels at -9
  and -6 dB it was ahead of gtty's best guess by 2 to 10 points. The ML engine's
  long filter is the answer to that (10.5 % in white noise at -9 dB now). A, B
  and the Correlator still have filters 1.5 to 2.5 times as wide as that.
- **Its ATC**, Kok Chen's, which reads a signal with one tone gone. With the
  space tone 20 dB down at +6 dB it read 7 % wrong where gtty's best guess read
  67 % wrong, carried there by the ML engine. Now 0.4 % and 0.0 %.

Where it falls behind: its filter is 2.9 bits long and its envelope followers
slow, so on the channels with 10 Hz of Doppler spread and more it reads 28 to
43 % wrong at +10 dB where gtty reads 2 to 5 %; it finds every start bit anew
from a hard-limited bit stream, so a fade costs it more characters than it
lasted; and with the squelch off it prints the noise between transmissions (in
contest traffic gtty's best guess is ahead at all 70 points). After the changes
the ML engine is ahead of it by half a point or more at 61 of the 70 points of
continuous text and behind at none, the best guess at 64 and behind at 5 (all
at -9 and -6 dB, where the vote still trails the ML engine).

What the changes cost: on the three channels with the fastest fading, at +6 and
+10 dB, the ML engine and the best guess read about one point worse than before
(text at +10 dB 2.6 % to 3.6 %, contest traffic 4.0 % to 5.0 %): the long filter
is in use until the start and stop bits have shown that the short one reads
better.

What these numbers do not show: both off-air recordings are of one station, sent
by machine with blanks between the lines, and the ML engine's thresholds were
chosen on them. A strong neighbour and a station typing by hand in a contest are
not in the set; one tone taken out is only there as `bench_channel --tone-down`,
a steady 20 to 40 dB and not a fade that comes and goes; MMTTY
and 2Tone have not been run on it.

### Voter (src/core/modem/voter.cpp)

Every engine emits `CodeEvent{code, valid, confidence, sample}` where `sample`
is the input-clock index at which the character ended. Codes within half a
character period of each other form a group (one vote per engine). A group is
decided once the slowest voting engine's latency plus 0.75 character has passed:
the code with the largest confidence sum wins; a lone opinion with confidence
below 0.2 (squelched) is dropped. The merged stream has its own Baudot shift
state and is the GUI's primary text (GridTracker, XML-RPC, session file).

Since 2026-12-27 the vote goes by each engine's weight times the cube of its
confidence, so that an engine that is sure outvotes two that are half sure, and
the ML engine's weight is four. A lone opinion too weak to count by that measure
is left out and no longer counts towards the run of doubtful decisions that ends
a transmission. In figures, a code that reads as BELL, WRU or a sign hardly ever
sent counts a tenth of one that reads as a digit (`Voter::prior`); this weighs
only between engines that disagree. `tests/bench_channel.cpp --seeds 3`, all
profiles, mean character error rate of the best guess: 14.5 % to 13.8 %, no point
more than 0.3 worse; continuous text at -6 dB 33.5 % to 31.9 % (the ML engine
alone 30.4 %), at -3 dB 20.3 % to 18.9 % (18.1 %); contest traffic on the
high-latitude disturbed channel 29.1 % to 27.5 % (28.2 % before the ML engine's
long filter). The W6IWI recordings: 2.07 % to 1.96 % and 0.65 % to 0.68 %. Taking
blank as unlikely as well gave 13.6 % on the bench, where none is sent, and
0.81 % on the 20 m recording, where the station sends them: not used. What
follows is how the weight of three was arrived at before that.

The ML engine's confidence counts three times (`Voter::setWeight`, set in
`Receiver::rebuildVoter`). In a fade it is the one engine still reading, and one
vote in four was lost to the noise gate or to two engines wrong in the same way:
with a weight of one the vote gave 3.1 % and 1.0 % on the W6IWI recordings, with
three 2.2 % and 0.9 %, with five 2.1 % and 0.9 % but six characters on ten minutes
of noise instead of one. The gate's strength is the larger of the plain and the
weighted mean of the agreeing confidences, so the ML engine can carry a character
alone, and its silence takes nothing from what the others agree on. (These figures
are from before the gate below; with it the vote gives 2.0 % and 0.8 %.)

The noise gate counts witnesses, not engines (`Voter::setWitness`). A and B are one
decoder with two filters: a carrier coming up in the middle of a character gives
both the same wrong character, so between them they are one witness, and the
strength of a decision is the mean over witnesses. A transmission starts with a
decision that two witnesses stand behind with a strength of 0.4. Inside one, a
decision is held back when its strength is under 0.2, and also when a single
witness stands behind it with less than 0.4; what is held is printed when a sound
decision follows. More than four held decisions, or three character periods
without a sound one, end the transmission: held decisions that two witnesses
agreed on are printed (its last characters, sent into a fade), the rest is
dropped, and one space is printed. In `finish()` (we are about to transmit) a
witness that has not reported yet is left out of the mean: it is late, not silent.

The single-witness rule is there for the ML engine. After a transmission it reads
on for a few characters at a confidence of 0.25 to 0.5, alone, and with its weight
of three that was enough to print them. `tests/bench_channel --seeds 4`,
2026-12-05, 2,200 characters per point, 60 points (ten channels, -6 to +10 dB):

| Best guess, character error rate | Before | After | Correlator | ML |
|---|---:|---:|---:|---:|
| Contest traffic, white noise, +6 dB | 16.4 % | 1.8 % | 5.8 % | 24.6 % |
| Contest traffic, mid-latitude moderate, +6 dB | 18.6 % | 6.1 % | 9.4 % | 26.2 % |
| Contest traffic, mean of all points | 30.7 % | 18.0 % | 26.5 % | 34.6 % |
| Continuous text, mean of all points | 15.5 % | 15.5 % | 21.0 % | 14.8 % |

In contest traffic the best guess improved at all 60 points and is now ahead of
every single engine at all of them (before: 13). In continuous text it is better at
44 points and worse at 15, by up to 2.4 points, all but two of those at -6 or -3 dB
on a fading channel: there a stretch that only the ML engine reads is taken for the
end of the transmission. Simulated signals and two recordings of one station; not
yet confirmed on the air.

### Codec2Demod (src/core/modem/codec2_demod.cpp)

The FSK demodulator of codec2 1.x, which codec2 2.0.0 removed: gtty builds
the copy in `src/core/modem/horus_fsk` (from horusdemodlib, LGPL 2.1; its
README says what was changed) and does not link libcodec2. It is synchronous, so it runs at twice the baud rate
(Rs = 2 × baud, Ts = 80 samples, 24 symbols per call): every RTTY element is a
whole number of half-bit symbols and codec2's timing tracker can lock. The
soft outputs (mark minus space magnitude per half-bit) go through a small
UART framer. codec2 estimates the tone frequencies itself, which doubles as
AFC. Its frame latency (~0.3 s) is why it does not vote by default.

### Skimmer (src/core/modem/skimmer.cpp)

A `MatchedFilterDemod` (Normal preset, AFC range half a step, squelch ≥ 0.5)
every `step` Hz across the waterfall range. A strong signal also decodes in the
neighboring channels, so at collection time only the channel with the highest
absolute level within one shift reports (ties go to the lower channel). The GUI
merges text per channel, extracts callsigns, shows the RF frequency (dial ±
tone, by sideband) and tunes the main decoders to a clicked entry.

### Modes (src/core/modem/modem_mode.h)

`kModemTable` has one row per mode: its kind (RTTY, PSK, Olivia or CW), the names it goes by
in the window, over XML-RPC (fldigi's) and in ADIF, and the parameter that sets it apart
from the other modes of its kind (the PSK symbol rate; Olivia's tones and bandwidth), the
variant of its modem (QPSK in PSK, Contestia in Olivia) and fldigi's number for it
(`modem.get_id`). The Mode control, the settings file, `modem.get_names` and the ADIF export read the table, so
a mode whose modem exists is added as a row. PSK and Olivia are the "audio modes": tuned
by one audio frequency, sent as audio through a `TextModulator`, one decoder on the
primary slot. CW is tuned and printed the same way. It is sent in one of two ways
(`TxConfig::cwMethod`): as audio through `CwModulator`, a `TextModulator` like the others,
or through the rig's keyer, for which the transmitter takes the CAT text method's path
(`RigControl::sendText()`, Hamlib `send_morse`) with pacing counted in Morse
(`morseSeconds()`). A K1EL WinKeyer (`src/core/rig/winkeyer.cpp`, `TxConfig::CwMethod::WinKeyer`)
takes the same path with a thread of its own on its serial port, which paces the text by
the keyer's echoes and status bytes. The CW ID is not sent in CW, and Tune not by the rig's keyer.

### CW (src/core/modem/cw_demod.cpp, src/core/modem/cwsweep/)

Receiving (issue #157; sending is the transmitter's, above). The decoding is done by the engine of
[cwsweep](https://github.com/gjyoung1974/cw-sweep), the same author's multi-channel CW
decoder, whose core is in `src/core/modem/cwsweep/` as it is there, in its own namespace
(`cw`); the README in that directory lists the two differences. In short: an STFT
channelizer (50 Hz wide, a frame every 5 ms) over the whole passband, a noise floor and
detection per bin, and for each station found a filter matched to its dits with AFC, the
likelihood of key-down per frame for a Rician carrier with the signal level marginalised
(QSB), a timing model of dit length, weight and letter and word gaps fitted as the station
sends, and a beam search over Morse patterns scored by those likelihoods and a weak
character bigram model.

`CwDemod` is what the receiver sees. The engine reads every station from 150 to 4000 Hz;
`CwDemod` passes on the text of one, the channel nearest `CwConfig::toneHz` within
`afcRangeHz` (50 Hz; 15 Hz with AFC off), so that retuning chooses among stations already
being read and resets nothing. It spells the prosigns out, ends the line when the channel
has not keyed for four seconds (`ChannelInfo::idleSec`, looked at every tenth of a second
of audio, so that the text does not depend on how the audio is cut up) and reports the
channel's offset, signal to noise and speed as a `DemodStatus` (`wpm` is CW's).

In the receiver CW is one more decoder on the primary slot. Unlike the others it is not
fed the silence of a transmission: it measures signals against the noise floor. When the
transmitter is keyed, `finish()` prints what the followed station had not yet committed
and marks the history as not to be looked at; on return to receive, and on a change of
mode, `reset()` drops the engine, so nothing begun before is finished after.

A CW Skimmer would be the engine's other channels sent out as `SkimmerTextEvent`s, and its
callsign extraction (`callsign.cpp`, unused so far); sending CW needs a keyed transmit path
(the rig's keyer over CAT, or a WinKeyer), which gtty does not have.

### PSK31 and PSK63 (src/core/modem/psk_demod.cpp)

`Receiver::setMode(RxMode::Psk31)` rests the RTTY bank, the voter and the skimmer
and runs one `PskDemod`, whose text goes to the primary slot. The numbers are PSK31's;
in PSK63 the symbol rate is doubled and every frequency below with it:

1. Complex mixer at the carrier plus the AFC offset.
2. Hann-windowed sinc low-pass (80 Hz) decimating 12 kHz to 500 Hz, 16 samples per symbol.
3. Pulse filter: a raised cosine 1.5 symbols long. The transmitted pulse is two symbols
   long; the shorter filter smears less between symbols.
4. Symbol timing from the envelope, which peaks at the symbol instants and dips wherever
   the phase reverses. The envelope is averaged by clock phase; the phase of its
   fundamental over the symbol period is where the peak sits, and the clock is steered
   by 4 % of that per symbol until the peak is at its wrap.
5. Differential detection: `d = z[k] * conj(z[k-1])`, bit = `Re(d) > 0` (no reversal is 1).
   Bits go into a shift register; "00" ends a character, looked up in the Varicode table
   (`varicode.cpp`).
6. AFC: the phase of `d`, folded to +-90 degrees, is the frequency error (+-7.8 Hz
   unambiguous); 5 % of it is applied per symbol, only while the quality is above 0.2.
7. Quality = `|mean(exp(j * 2 * arg d))|^2`: 1 when every step sits on 0 or 180 degrees,
   near 0 for noise, and not affected by a frequency offset. The squelch gates on it.

Measured in `tests/test_psk31.cpp` on simulated signals: error-free at -5 dB SNR (3 kHz
noise bandwidth), 2 character errors in 261 at -9 dB, offsets of +-6 Hz pulled in; PSK63
error-free at -2 dB, offsets of +-12 Hz pulled in.

On top of that (`tests/test_psk_modes.cpp`):

- **Carrier detect** (`trackDcd`). Text is printed only while a signal is there: the gate
  opens on a run of reversals (a preamble) or on a quality that noise does not reach, and
  closes on the postamble's steady carrier or when the quality has gone. Ten minutes of
  noise print nothing with the squelch off, where they printed some 1900 characters.
- **QPSK**. The modulator runs the Varicode bits through fldigi's convolutional code
  (K = 5, polynomials 0x17 and 0x19) and turns the phase by a quarter turn per symbol
  value; the demodulator makes two soft bits of each phase step and decodes them with a
  Viterbi decoder 32 symbols deep. `reverse` (the lower sideband) mirrors the quarter
  turns. Its squelch gate works on a slow average of the quality, which QPSK gives less
  of: the price is some 3 to 4 dB against BPSK in white noise.
- **IMD** (`measureImd`). Over 32 idle symbols, a Hann-windowed look at the two idle tones
  (half a symbol rate either side of the carrier), their third-order products (1.5) and
  the noise between (1.0). Reported only when the products stand clear of the noise. A
  cubic distortion of known size reads within a tenth of a dB of the calculated figure.
- **PSK Skimmer** (`psk_skimmer.cpp`). Once a second the averaged spectrum is searched
  for humps 6 dB over the noise across one symbol rate; each gets a `PskDemod` on its
  centre (up to 24), which AFC then keeps on the signal. A decoder that has read nothing
  for 12 s is given back. Its text goes out as `SkimmerTextEvent`s carrying the carrier,
  and the window treats them as it treats RTTY's.

### Olivia (src/core/modem/olivia.cpp, olivia_demod.cpp, olivia_modulator.cpp)

The block code (`olivia.cpp`): a block is 64 symbols and carries one 7-bit character per
bit of a symbol. A character is one of 64 Walsh functions or its inverse; its 64 values
are scrambled by a fixed sequence and spread over the block, one per symbol, moving up one
bit position from symbol to symbol. A symbol goes out as one of 2^n tones, Gray coded.
`encodeBlock` gives what fldigi's encoder gives, bit for bit (two vectors are in
`tests/test_olivia.cpp`).

The modulator: each symbol is a tone under a raised-cosine envelope two symbol periods
long, overlapping the next by half; the phase of a new tone is a quarter turn from the old
one where the two cross. Two alternating tones at the band edges lead in and out.

The demodulator, on `Receiver::setMode` to an Olivia mode:

1. Complex mixer at the centre of the band; Blackman-windowed sinc low-pass decimating to
   four times the bandwidth (twice where the rate does not divide).
2. A spectrum four times per symbol: an FFT two symbol periods long under the transmit
   envelope as window, so its bins are half a tone spacing apart.
3. Per symbol a soft value per bit: the tones with the bit clear against those with it
   set, weighted by the square of their power.
4. Nothing marks where a symbol or a block starts, or exactly where the tones are, so
   every candidate is decoded: 4 timings x 64 block starts x the frequency offsets within
   the search range (a quarter of the bandwidth either side, in half tone spacings). A
   decode is a fast Hadamard transform per character; the peak names the character.
5. The score of a block is how far its peaks stand out of the rest of their transforms.
   Noise scores 2.76 on average with a spread of 0.425 / sqrt(characters per block). Each
   candidate's score is averaged over the last few blocks; the best one above 3.5
   deviations is taken for the signal.
6. Its blocks are printed two blocks late, each only if it scores 2 deviations by itself,
   so that a signal found on its second or third block is printed from its first and the
   noise before and after it is not printed. Two blocks in a row below 1.5 deviations end
   it. `finish()` prints what is held (end of a recording, keying), and the block being
   received if half of it is in and it scores 3 deviations.
7. A candidate is taken for a signal only when its last three blocks each scored 2
   deviations: a block's score has a long tail, and one or two lucky blocks of noise could
   carry the average over the threshold. With less hold (`holdBlocks` 1 or 0) the rule
   asks for two blocks or one, so that the start of a transmission is not lost.

Contestia is the same code with `Params::contestia`: blocks of 32 symbols, 6-bit
characters, its own scrambling sequence and character set; noise scores 2.60 with a
spread of 0.48 / sqrt(characters). `reverse` mirrors the tone numbers, in the modulator
and in `softBits`, for the lower sideband. `toneLevels()` gives the tuning display its
bars: what stands out of its neighbours at every half tone spacing, averaged.

Measured in `tests/test_olivia.cpp` on simulated signals: OLIVIA 8/250 error-free at
-12 dB SNR (3 kHz noise bandwidth), 32/1000 at -10 dB; four minutes of noise print
nothing. Against fldigi 4.2.13's transmitter and receiver classes (not part of the tests):
every Olivia mode decodes in both directions, and in noise gtty's decoder makes about as
many errors as fldigi's on the same signal, fewer in most of the cases tried; Contestia
4/125, 8/250, 32/1000 and 16/500 reversed, and Olivia 8/250 and 4/250 reversed, decode in
both directions. In eight hours of noise Olivia 4/125 prints 9 stray blocks, 4/250 12 and
8/250 none; Contestia 28, 47 and 3. The decoder takes under 1 % of a core.

Transmit (`src/core/modem/psk_modulator.cpp`): `Transmitter::setMode()` routes text to a
`PskModulator` as the audio TX source, whatever the RTTY keying method. Each symbol is
held, or reversed through a cosine (amplitude `cos(pi t / T)`), so the envelope is the
sum of raised-cosine pulses two symbols long and the signal stays 31 Hz wide: -58 dB of
the power lies beyond 100 Hz from the carrier in `tests/test_psk31.cpp`. The carrier
ramps up over one symbol, then come the preamble reversals, the queued characters in
Varicode with "00" between them, reversals while idle, and on stop a postamble of steady
carrier and a ramp down.

Click to tune (`src/core/dsp/signal_center.h`): the power-weighted centre of what stands
3 dB above the noise within 40 Hz of the click, refined three times within 25 Hz. The
strongest bin will not do, since an idling signal is two lines with nothing at the carrier.

## Roadmap

1. **Comparative benchmark** against MMTTY and 2Tone on shared off-air
   recordings. `tools/bench_rtty.py --score-file` scores their text with the same
   measure; both are Windows programs and have not been run on the set.
2. **Contest integration**: contest definitions (exchange templates,
   multipliers, scoring), Enter-sends-message, automatic exchange grab, Cabrillo
   export, N1MM-style UDP broadcast, Cloudlog/Wavelog upload.
3. Flatpak packaging (deb and AppImage exist).
