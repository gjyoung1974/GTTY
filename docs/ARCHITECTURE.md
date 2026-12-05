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
                                          │     ├─ 1 MatchedFilterDemod "B" (Flutter preset)
                                          │     ├─ 2 CorrelatorDemod (joint-timing character correlator)
                                          │     ├─ 3 MlDemod (maximum-likelihood characters, timing kept through fades)
                                          │     └─ 4 Codec2Demod (libcodec2 FSK; optional, off by default)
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
2. Each baseband is filtered by a one-bit-long FIR (boxcar = true matched filter
   for rectangular FSK; Hann = better adjacent-signal rejection).
3. Envelopes are normalized by per-tone peak followers (ATC, ~250 ms). The
   decision variable is `d = m/mpk − s/spk` in [−1, 1].
4. Asynchronous framing: a mark→space transition opens a character; each bit is
   decided from the mean of `d` over the middle third of the bit period; the start
   bit is verified at its center and the stop bit must be mark, else the character
   is dropped (framing error counter).
5. AFC: the instantaneous frequency of whichever channel carries the tone is
   averaged over strong bits and the LOs are moved by 35 % of the error per
   character, clamped to ±afcRange. Works for signals within ~±1 baud of the
   filters per step, iterating out to the range limit.
6. Quality = EMA of |d| at bit centers, where a clean tone reads about 1 with ATC
   on or off; the squelch slider (0..1) gates output below it. The correlator's
   quality is its correlation score on the same scale, so one slider fits all engines.
7. Scope points are the two filtered channels re-modulated to their tone
   frequencies (classic mark-X / space-Y crossed-ellipse display).

Measured in `tests/test_modem.cpp`: error-free at 10 dB SNR (3 kHz noise
bandwidth), a few errors at 3 dB, 40 Hz offset pulled in by AFC, clean at
48 k / 44.1 k / 8 k input rates, 75 baud / 850 Hz reverse.

Tuned on off-air recordings with `tools/bench_rtty.py` (2026-11-08): a Hann
window did far better than a boxcar on a 40 m beacon with deep QSB (the boxcar
lost 30 % and more), and bit integration over the middle third of the bit was
best. The filter lengths and ATC time constants that came out of it are the
presets under Decoder modes below; the bank runs Normal and Flutter.

### Transmit (src/core/transmitter.cpp)

Text → `BaudotEncoder` (LTRS/FIGS insertion, unshift-on-space mirrored from the
receiver) → one of:

- **AFSK**: `RttyModulator` generates phase-continuous FSK with fractional bit
  timing and 4 ms envelope ramps; runs inside the PortAudio output callback.
- **FSK UART**: `FskKeyer` sets the port to 45/50/75/100 baud 5N2 — termios2
  `BOTHER` on Linux, the `IOSSIOSPEED` ioctl on macOS — and writes the 5-bit
  codes. Pacing is by `TIOCOUTQ` where the driver reports a queue depth (Linux)
  and by `tcdrain()` where it does not (macOS), so echo and
  end-of-transmission track the real keying either way.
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

## fldigi-compatible XML-RPC (src/core/net/xmlrpc_server.cpp)

A small HTTP/1.1 server with a hand-written XML-RPC parser and serializer
(string, int, double, boolean, base64, array, struct, nil). The handler runs on
the server thread, so the GUI bridges each call onto the GTK main loop with
`g_idle_add` and waits on a future (3 s timeout). Received text is kept in a
growing string so `text.get_rx(start, len)` offsets stay stable within a session.

## Threads

- PortAudio input/output callbacks (real-time; lock-free rings only).
- Receiver DSP thread.
- Hamlib poller (mutex around every `rig_*` call).
- FSK keyer thread (UART pacing or bit-banging).
- GTK main thread polls `EventQueue` at 30 Hz and drives `Transmitter::tick()`.
- XML-RPC accept loop (one connection at a time, keep-alive honored).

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

1. Front end: complex mixers at mark and space and one-bit Hann filters, computed
   16 times a bit into a ring. A bit is read as mark envelope minus space envelope
   at the instant it ends. There is no ATC: nothing is compared with a level from
   before the fade. (Weighting the tones by their amplitudes, the textbook
   metric under selective fading, did worse on both recordings and was dropped.)
2. Character: the start bit must be space, the stop bit mark; the likeliest of the
   32 codes is the sign of each data bit. Score = sum over the seven bits;
   quality = score over the energy in them, about 0.2 on noise and 1 on a clean
   signal at any level.
3. Timing: the next character is expected one character period after the last.
   The period starts at 7.5 bits and follows the signal (7 to 8). Instants within
   0.6 bit of the expected one are scored, less 1.5 bits of score per bit of
   distance, and the best is taken however weak. With a stop bit of 1.5 bits or
   more, the half bit after the first stop bit counts in the timing too: without
   it a run of blanks reads nearly as well one bit late, as the letter T.
4. Doubt: a character whose start or stop bit reads wrong, or with a quality under
   0.35, does not move the timing and is held back. A sound one after it prints
   what was held (a fade); twelve in a row, or start and stop bits that read at
   random for a while (their running fit under 0.25), end the transmission and
   drop them.
5. Pause: a mark at 0.4 of the signal's level where the start bit should be means
   the sender paused (typing by hand, or a machine stretching a stop bit, as DWD
   does). The engine then waits for the next start edge like any teleprinter. A
   fade does not look like that, so it keeps the timing.
6. Framing: text like RYRY, or a run of blanks, reads well in more than one
   framing. When a character is doubtful after at least three in step, and for
   the first five after every search, the start and stop bits of the last five
   characters are tried at every other instant of the period; a framing that fits
   0.6 or better and 0.4 better than the one in use is taken. The same check on
   what was received before picks the framing when the receiver is tuned to a
   signal in mid-transmission.
7. Noise: one character out of nothing (quality 0.65 or more) is held until a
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
| 40 m W6IWI, 14 min, weak with deep QSB | 5.4 % | 6.7 % | 3.3 % | 2.1 % | 2.2 % |
| 20 m W6IWI, 39 min, fades | 1.5 % | 1.8 % | 1.8 % | 0.8 % | 0.9 % |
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

What these numbers do not show: both off-air recordings are of one station, sent
by machine with blanks between the lines, and the ML engine's thresholds were
chosen on them. Selective fading that takes out one tone for seconds, a strong
neighbour and a station typing by hand in a contest are not in the set; MMTTY
and 2Tone have not been run on it.

### Voter (src/core/modem/voter.cpp)

Every engine emits `CodeEvent{code, valid, confidence, sample}` where `sample`
is the input-clock index at which the character ended. Codes within half a
character period of each other form a group (one vote per engine). A group is
decided once the slowest voting engine's latency plus 0.75 character has passed:
the code with the largest confidence sum wins; a lone opinion with confidence
below 0.2 (squelched) is dropped. The merged stream has its own Baudot shift
state and is the GUI's primary text (GridTracker, XML-RPC, session file).

The ML engine's confidence counts three times (`Voter::setWeight`, set in
`Receiver::rebuildVoter`). In a fade it is the one engine still reading, and one
vote in four was lost to the noise gate or to two engines wrong in the same way:
with a weight of one the vote gave 3.1 % and 1.0 % on the W6IWI recordings, with
three 2.2 % and 0.9 %, with five 2.1 % and 0.9 % but six characters on ten minutes
of noise instead of one. The gate's strength is the larger of the plain and the
weighted mean of the agreeing confidences, so the ML engine can carry a character
alone, and its silence takes nothing from what the others agree on.

### Codec2Demod (src/core/modem/codec2_demod.cpp)

libcodec2's FSK demodulator is synchronous, so it runs at twice the baud rate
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

`kModemTable` has one row per mode: its kind (RTTY, PSK or Olivia), the names it goes by
in the window, over XML-RPC (fldigi's) and in ADIF, and the parameter that sets it apart
from the other modes of its kind (the PSK symbol rate; Olivia's tones and bandwidth). The
Mode control, the settings file, `modem.get_names` and the ADIF export read the table, so
a mode whose modem exists is added as a row. PSK and Olivia are the "audio modes": tuned
by one audio frequency, sent as audio through a `TextModulator`, one decoder on the
primary slot.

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
   it. `finish()` prints what is held (end of a recording, keying).

Measured in `tests/test_olivia.cpp` on simulated signals: OLIVIA 8/250 error-free at
-12 dB SNR (3 kHz noise bandwidth), 32/1000 at -10 dB; four minutes of noise print
nothing. Against fldigi 4.2.13's transmitter and receiver classes (not part of the tests):
every mode decodes in both directions, and in noise gtty's decoder makes about as many
errors as fldigi's on the same signal, fewer in most of the cases tried. The 4-tone
modes print a stray block on noise about once in ten minutes. The decoder takes under
1 % of a core.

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
