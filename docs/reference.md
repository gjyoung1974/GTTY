---
title: Reference
nav_order: 16
---

# Reference

## Keyboard shortcuts

| Key | Action |
|---|---|
| **F1** to **F12** | Run the macro on that button |
| **Ctrl+T** | Transmit |
| **Ctrl+R** | Return to receive after the queued text has been sent |
| **Esc** | Abort: drop PTT at once and clear the transmit pane |
| **Ctrl+L** | Log the QSO |
| **Ctrl+K** | Clear the receive and transmit text |
| **Ctrl+B** | CW: zero beat the strongest station near the cursor (see [CW](tuning.md#cw)) |
| **Ctrl+M** | Modem-only view: hide or show the band buttons, macros and log row |
| **Ctrl+,** | Preferences |
| **Ctrl+F1** | Open this manual in a browser |
| **Ctrl+Q**, **Ctrl+W**, **Alt+F4** | Quit gtty: aborts any transmission and saves the settings, as the window's close button does |

## Mouse

| Where | Action | Effect |
|---|---|---|
| Waterfall | Left click | Move the tone window to the pointer |
| Waterfall | Click a callsign label | Retune to that station and take the callsign |
| Waterfall | Drag inside the tone window | Slide the window |
| Waterfall | Drag elsewhere | Drag the window center with the pointer |
| Waterfall | Scroll wheel | Nudge the tones by 10 Hz |
| Waterfall | Right click | Retune the rig so the signal lands on the nominal tones |
| Waterfall | Middle click | Place or remove a notch |
| XY scope | Double-click | Move the scope to a window of its own; a double click there, or on the note left in its place, brings it back |
| Receive pane | Click a word | Fill Call, RST R, Exch rcvd or Name |
| Receive pane | Double-click a word | Also report a callsign or exchange to a logger reading the [click feed](integrations.md#contest-logger-click-feed-and-literal-transmit) |
| Receive pane | Right click a word | Offer the word's reading in the other shift |
| Macro button | Right click | Edit the macro |
| Band map, Skimmer list | Click a row | QSY or retune, and take the callsign |
| Band button | Hover | Show the frequency |

## Menu

| Item | Action |
|---|---|
| Preferences | Open the Preferences dialog |
| Configurations | Switch, clone, rename, reset or delete configurations |
| Band map | Show or hide the sidebar |
| Skimmer | Decode the whole passband |
| Detach XY scope | Move the tuning scope to a window of its own, or bring it back |
| Send CW ID | Send the CW identifier now |
| Reset AFC | Return the decoders to the nominal tones |
| Clear RX | Clear the receive panes |
| Clear all text | Clear the receive and transmit panes |
| Clear notches | Remove every notch |
| Logbook… | Open the [logbook window](logging.md#the-logbook-window): search, correct or delete QSOs, and open or start another logbook file |
| Export ADIF… | Write the logbook to an ADIF file |
| Export Cabrillo… | Write the log of the contest set under *Preferences → Contest* as a Cabrillo file |
| Upload QSOs… | Send what LoTW, QRZ.com, Wavelog and World Radio League have not had yet, after asking |
| Help | Open this manual in a browser (**Ctrl+F1**) |
| About gtty | Version and license |

## Preferences pages

| Page | Contents |
|---|---|
| **Audio** | Input and output device, input and output channel |
| **Rig** | Hamlib model, device, speed; PTT method and device, poll interval; filter width on connect; dial frequency without rig |
| **RTTY** | Baud, tone preset, mark and space tones, follow the rig's sideband, stop bits; character set, unshift on space; AFC range, experimental spectral AFC acquisition, experimental adaptive interference filter, Net |
| **Decoders** | Per engine: enabled, pane, vote, mode and custom values; best-guess pane and whether it sits below (default) or above the engine panes; Skimmer, channel step and callsigns on the waterfall; the radio's built-in decoder (serial device and speed) |
| **Transmit** | Keying method, FSK device and polarity, diddle, line wrap, word mode, AFSK level; PTT through rig, rig mode on TX, LTRS preamble, PTT lead; for PSK, Olivia and Contestia their audio level, rig mode on TX, PSK preamble and postamble, Olivia edge tones; for CW its keying (the rig's keyer, an audio tone or a K1EL WinKeyer and its serial port), speed and rig mode on TX; Auto RX and delay, clear TX pane; Auto CQ interval and macro; TX monitor level; CW ID; Tune time-out |
| **Station** | Callsign, name, QTH, grid; logbook, SCP and country file paths; waterfall range and direction; RTTY tuning scope (oscilloscope or lines); font size; timestamps; session file; modem-only view; sidebar on the left; appearance |
| **Cluster** | Host, port, login, commands; only spots of the mode in use, this band, maximum age |
| **Callbook** | Service, username, password, auto-fill |
| **Online logs** | For LoTW, QRZ.com, Wavelog and World Radio League each: upload off, as logged or on request; TQSL program and Station Location; QRZ.com logbook API key; Wavelog address, station location ID and token; World Radio League API key and logbook |
| **Bands** | Dial frequency per band button, for RTTY, for PSK, for Olivia and Contestia, and for CW |
| **Contest** | The contest (its Cabrillo name), the exchange you send and the date its QSOs count from; the header of the Cabrillo log: location, categories, club, operators, name, address |
| **Integration** | WSJT-X UDP (GridTracker, QLog, KLog, Wavelog) host, port and what to exchange; XML-RPC bind address and port; send RX clicks to Not1MM (xdotool, X11 only); logbook server (fllog, QLog) host and port; Xlog host and port; N1MM Logger+ UDP broadcasts host, port and what to send; skimmer spot feed bind address and port; PSK Reporter |

## Defaults

| Setting | Default |
|---|---|
| Baud | 45.45 |
| Mark / space | 2125 / 2295 Hz (170 Hz shift, not reversed) |
| Stop bits (TX) | 1.5 (1 and 2 are the others) |
| Character set | ITA2, unshift on space |
| AFC, ATC | On, range ±60 Hz |
| Net | On |
| Lock | Off (`[rtty] lock_tones`) |
| Squelch | 0 |
| Engine A | Normal; B: Selective; Correlator and ML: on, panes hidden; codec2: off |
| Skimmer | Off, 50 Hz step |
| Keying | AFSK, 50 % level, diddle on, 2 LTRS preamble, 100 ms PTT lead |
| PTT | Through the rig, CAT command |
| Auto RX | Off, 2 s delay; TX pane cleared on RX |
| Auto CQ | F1 every 5 s |
| Tune time-out | 10 s |
| CW ID | Off, 20 WPM, mark tone |
| CW (receive) | Tone 700 Hz (`[cw] tone`); AFC takes a station within 50 Hz |
| CW (transmit) | The rig's keyer over CAT, 20 WPM, rig mode left as it is (`[tx] cw_method`: `rig`, `audio` or `winkeyer`; `cw_keyer_device`, `cw_wpm`, `cw_tx_mode`) |
| Waterfall | 300–3000 Hz, follows the rig's sideband |
| Font size | 12 px |
| Manual dial | 14080 kHz |
| Rig poll | 250 ms |
| Cluster | Port 7300, RTTY only, 30 min |
| GridTracker | 127.0.0.1:2237, off |
| XML-RPC | 127.0.0.1:7362, off |
| Logbook server | 127.0.0.1:8421, off |
| Xlog | 127.0.0.1:7311, off |
| Online logs (LoTW, QRZ.com, Wavelog, World Radio League) | off; TQSL program `tqsl` |
| Skimmer spot feed | 127.0.0.1:7300, off; only stations calling CQ |
| PSK Reporter | off |

## Files

| File | Purpose |
|---|---|
| `~/.config/gtty/gtty.conf` | Which configuration is active |
| `~/.config/gtty/profiles/<name>.conf` | One file per configuration, GLib key-file format |
| `~/.local/share/gtty/logbook.sqlite` | The logbook (SQLite) |
| `~/.local/share/gtty/MASTER.SCP` | Super Check Partial database (download separately) |
| `~/.local/share/gtty/cty.dat` | Country file, for the country of a callsign and the contest score (download separately from country-files.com) |
| `~/.local/share/gtty/sessions/gtty-YYYY-MM-DD.txt` | Daily session files |

## Band table

Band buttons and their default frequencies are listed under [Rig control](rig-control.md#band-buttons). The band of a frequency, used by the dupe check and the integrations, follows the usual amateur allocations from 160 m to 70 cm.

## Signal processing summary

The receive audio is resampled to 12 kHz. A 4096-point spectrum feeds the waterfall. The matched-filter engines mix the mark and space tones to baseband, filter each with a one-bit-long matched filter, normalize the envelopes with ATC, decide each bit from the middle of the bit period, verify the start and stop bits and drop characters that fail framing. AFC averages the instantaneous frequency over strong bits. The correlator matches whole characters against the 32 Baudot templates at every candidate start instant. A voter aligns the engines' characters in time and decides each one by confidence. Details are in the [architecture notes](ARCHITECTURE.md).
