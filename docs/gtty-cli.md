---
title: gtty-cli
nav_order: 14
---

# gtty-cli

`gtty-cli` is a command-line tool built on the same modem as the GUI. It encodes text to a WAV file, decodes recordings and live audio, records audio, lists devices and Hamlib rigs, and reads a rig's frequency. It is the tool for testing a setup and for comparing decoder settings on a recording with a known text.

```
gtty-cli encode|decode|listen|record|channel|devices|rigs|rig|tinyfsk [options]
gtty-cli --version
```

## Commands

| Command | What it does |
|---|---|
| `encode "TEXT" out.wav` | Write an AFSK RTTY WAV file of the text, with two LTRS before and one after, and 0.2 s of silence at each end |
| `decode in.wav` | Decode a recording with every enabled engine and print each engine's text and statistics, then the vote |
| `listen` | Decode live audio from an input device to standard output until Ctrl-C |
| `record out.wav` | Capture live audio to a WAV file for `--seconds` (10 by default) |
| `channel in.wav out.wav` | Pass a recording through a simulated HF channel: fading and noise |
| `devices` | List PortAudio devices with their index, host API, channel counts and default sample rate |
| `rigs [filter]` | List Hamlib rig models, optionally those whose manufacturer or name contains the filter |
| `rig --model N --device DEV` | Open the rig, wait briefly and print frequency, mode, filter width and PTT state |
| `tinyfsk <dev> --text STR [options]` | Send text directly through a TinyFSK v1.1.0 adapter (9600 8N1) for testing or scripting. It keys the transmitter the adapter is wired to, so `--text` has to be given. `--baud 45\|50\|75`, `--invert`, `--abort` (end the transmission after 1.5 s, dropping the rest) |
| `--version` | Print the version: the git tag the program was built from, or the tag and commit |

## Examples

```
gtty-cli encode "CQ CQ DE N0CALL" cq.wav        # make an AFSK RTTY WAV
gtty-cli decode cq.wav                          # decode it with every engine
gtty-cli devices                                # find the input device index
gtty-cli listen --in 7                          # decode live audio from device 7
gtty-cli record out.wav --in 7 --seconds 600    # record ten minutes of the band
gtty-cli rigs yaesu                             # Hamlib model numbers for Yaesu
gtty-cli rig --model 1049 --device /dev/ttyUSB0 --serial-baud 38400
gtty-cli tinyfsk /dev/ttyUSB0 --baud 45 --text "RYRY DE N0CALL K"   # this transmits
gtty-cli decode --iq --center 1000 sdr.wav      # a stereo I/Q SDR recording
gtty-cli decode psk.wav --psk31 --carrier 1437  # a PSK31 recording, carrier at 1437 Hz
gtty-cli decode ol.wav --olivia 8/250           # an Olivia 8/250 recording centred on 1500 Hz
gtty-cli decode cw.wav --cw --tone 650         # the CW station at 650 Hz in a recording
gtty-cli encode "CQ DE N0CALL" cw.wav --cw --wpm 25   # a CW test signal
gtty-cli encode "CQ de N0CALL" p.wav --psk31    # a PSK31 WAV, carrier at 1500 Hz
gtty-cli encode "CQ de N0CALL" c.wav --contestia 8/250 --carrier 1200
```

Decoding a recording prints one block per engine:

```
== A (chars 612, framing errors 3, AFC -4.2 Hz) ==
THE QUICK BROWN FOX ...
== B (chars 605, framing errors 9, AFC -4.1 Hz) ==
...
== Vote (chars 610, framing errors 0, AFC 0 Hz) ==
...
```

## Options

An option gtty-cli does not know is an error (exit status 2), not a file name. Options take their value as the next argument: `--squelch 0.4`, not `--squelch=0.4`.

### Signal

| Option | Meaning | Default |
|---|---|---|
| `--baud B` | Baud rate | 45.45 |
| `--shift HZ` | Shift | 170 |
| `--mark HZ` | Mark tone | 2125 |
| `--reverse` | Space below mark | off |
| `--stop N` | Stop bits for encoding: 1, 1.5 or 2 | 1.5 |
| `--rate HZ` | Sample rate for encoding, listening and recording | 48000 |
| `--ustty` | US-TTY character set instead of ITA2 | ITA2 |
| `--usos`, `--no-usos` | Unshift on space, or not | unshift on |

### Decoder

| Option | Meaning |
|---|---|
| `--no-afc`, `--no-atc` | Switch AFC or ATC off |
| `--squelch Q` | Squelch threshold 0..1, as the GUI slider |
| `--mode normal|selective|flutter` | Preset for the matched-filter engines |
| `--filter-bits F` | Matched filter length in bit periods |
| `--window 0|1` | 0 boxcar, 1 Hann |
| `--atc-tau S` | ATC time constant in seconds |
| `--bit-window F` | Fraction of the bit period integrated around each bit center |
| `--afc-gain G` | Fraction of the measured error applied per character |
| `--corr-edge F`, `--corr-accept F` | Correlator start/stop cell threshold and acceptance score |
| `--engines all` | Run every engine, including the codec2 comparison decoder |
| `--start S`, `--limit S` | Decode only from `S` seconds in, for `S` seconds |
| `--quiet` | Print statistics only, not the text |

### Input and output

| Option | Meaning |
|---|---|
| `--in N`, `--out N` | PortAudio device index from `gtty-cli devices`; `--in` also takes a device name as `devices` prints it, e.g. `server:alsa_input.usb-…` for a PipeWire/PulseAudio input |
| `--seconds N` | Recording length |
| `--iq` | Treat a stereo file as I/Q baseband (an SDR recording) |
| `--psk31`, `--psk63`, `--qpsk31`, `--qpsk63` | PSK instead of RTTY, for `encode`, `decode` and `listen`. The RTTY options do not apply; `--no-afc` and `--squelch` do |
| `--olivia T/BW`, `--contestia T/BW` | The same for Olivia or Contestia, by tones and bandwidth: `4/125`, `4/250`, `8/250`, `8/500`, `16/500`, `16/1000` or `32/1000` |
| `--cw` | CW instead of RTTY, for `decode` and `listen`: the station nearest `--tone` is read. `--no-afc` (the station has to be within 15 Hz of the tone, not 50) and `--squelch` apply. With `encode` it writes a test signal, keyed at `--wpm`; gtty itself does not transmit CW |
| `--tone HZ` | CW: the audio frequency of the station to read, or of the test signal (700) |
| `--wpm N` | CW `encode`: the speed of the test signal in words per minute (20) |
| `--lsb` | The audio is from, or for, the lower sideband: Olivia's and Contestia's tones and QPSK's phase steps are turned over |
| `--carrier HZ` | Audio frequency of the PSK carrier, or of the middle of the Olivia signal (1500). A PSK signal has to be within a quarter of its symbol rate of it (about 8 Hz in PSK31), an Olivia signal within a quarter of its bandwidth |
| `--center HZ` | Audio frequency the I/Q center is shifted to (default a quarter of the sample rate) |

### Rig

| Option | Meaning |
|---|---|
| `--model N` | Hamlib model number |
| `--device DEV` | Serial port or `host:port` |
| `--serial-baud N` | Serial speed |
| `--debug` | Hamlib trace output |

{: .note }
Close the GUI before running `gtty-cli rig`: only one program may use the CAT port. Alternatively run `rigctld` and use model 2 in both.

### Channel simulator

`gtty-cli channel in.wav out.wav` passes a recording through a simulated HF channel (two fading paths, then noise).

| Option | Meaning | Default |
|---|---|---|
| `--profile KEY` | Channel condition; `gtty-cli channel` alone lists them | `mid-moderate` |
| `--snr DB` | Signal-to-noise ratio in 3 kHz; no noise is added without it | none |
| `--seed N` | Another seed gives another stretch of fading and noise | 1 |

## Benchmarking decoder settings

`tools/bench_rtty.py` in the source tree runs `gtty-cli decode` over recordings with known content and reports the character error rate per engine, so settings can be compared on real signals. See [Development](development.md#tuning-the-decoders-on-your-own-recordings). `bench_channel` in the build tree does the same on simulated fading channels, where the conditions repeat exactly: see [Development](development.md#measuring-the-decoders-on-a-simulated-hf-channel).
