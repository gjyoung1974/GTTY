---
title: Transmitting
nav_order: 7
---

# Transmitting

gtty can key a transmitter four ways. All of them are set up under *Preferences → Transmit*.

## Keying methods

| Method | How it works | Needs |
|---|---|---|
| **AFSK (audio)** | The two tones are generated on the sound card and the rig is used in a data or SSB mode | Audio to the rig, PTT through the rig (CAT, DTR or RTS) or VOX |
| **FSK via serial UART TXD** | The serial port is set to the RTTY baud rate with 5 data bits and 2 stop bits (1 when **Stop bits** is 1), and the characters are sent as serial data. TXD idles at mark | A serial port whose TXD line reaches the rig's FSK input, usually through a transistor or opto-coupler |
| **FSK via DTR** / **FSK via RTS** | The handshake line is switched between mark and space by a timed thread | A serial port whose DTR or RTS line reaches the rig's FSK input |
| **CAT text** | The text is handed to the rig's own keyer through Hamlib (`rig_send_morse`, the `KY` command). In RTTY mode those rigs key FSK from it | Elecraft K3, K4, KX3 or Kenwood TS-890 |
| **TinyFSK** | Text is sent over serial to an adapter running TinyFSK v1.1.0 firmware (`[` TX, `]` RX, `\` abort), which handles Baudot shifting in hardware | A TinyFSK adapter at 9600 8N1 wired to the rig's FSK input (and PTT input if using TinyFSK hardware PTT instead of CAT) |

True FSK gives the cleanest signal because the rig makes the shift itself and audio levels cannot overdrive anything. The UART method has the lowest timing jitter and works with native serial ports and with the USB adapters whose chip can send five data bits at 45 baud (CP210x, PL2303). FTDI chips cannot: they send no fewer than seven data bits, and an FT232R no slower than 183 baud, though the driver takes the settings without a word. On Linux gtty knows an FTDI port and reports the error when it opens it; on macOS and Windows it cannot tell. With an FTDI adapter choose *FSK via DTR* or *RTS*. The interface's transistor normally inverts the signal, which is what rigs expect. For DTR or RTS keying, tick **Invert FSK polarity** if the far end prints garbage. For **TinyFSK**, the adapter runs at **9600 baud (8N1)** and reuses **FSK serial device** and **Invert FSK polarity**; the speed and polarity are sent only when they differ from what the adapter reports. The adapter makes the Baudot codes and the shifts from the text, so the Baudot variant, the LTRS preamble and the diddle setting do not apply; it sends at 45.45, 50 or 75 baud only. `[`, `]`, `\` and `~` are commands to it and go out as `(`, `)`, `/` and `?`. GTTY follows what the adapter writes back: the text is echoed as each character starts, and the transmission ends when the adapter says it has. An adapter that resets when its port is opened (most Arduino boards) needs a few seconds after GTTY starts before it can transmit. **Tune** sends the adapter's idle (LTRS), as it has no steady mark. With **Use TinyFSK hardware PTT** the CW ID is not available, because the adapter cannot key PTT alone.

Enter the port under **FSK serial device** (for example `/dev/ttyUSB1` on Linux, or `/dev/cu.usbserial-XXXXXXXX` on macOS). On Linux your user must be in the `dialout` group; on macOS no group membership is needed.

{: .note }
On macOS the *FSK via UART* method needs a serial driver that accepts the 45 baud RTTY rate. Some CP210x and CDC-ACM drivers refuse it, and gtty reports the error when it opens the port. An FTDI driver takes the rate, but the chip cannot send five data bits (see above). *FSK via DTR* / *RTS* and AFSK work with any adapter.

{: .note }
Many rigs with a built-in USB sound card present two serial ports. One carries CAT; the other provides DTR and RTS that the rig can route to its FSK and PTT inputs. The [FT-710 example](rig-control.md#example-yaesu-ft-710-and-ftdx10) shows a complete setup.

## AFSK levels

**AFSK level** sets the tone amplitude as a percentage of full scale. Start low and raise it until the rig's ALC just begins to move. An overdriven RTTY signal is wide and hard to copy.

AFSK needs the rig in a sideband or data mode (LSB, USB, PKTLSB, PKTUSB). In their RTTY mode most rigs key their own FSK and take no audio, so PTT keys and no power comes out. When RTTY is keyed as AFSK and the rig is in RTTY, or **Rig mode on TX** would put it there, the header bar shows *AFSK in RTTY*.

## Sequencing

- **Key PTT through the rig**: use Hamlib PTT (the method chosen under *Preferences → Rig*). Untick it to rely on VOX or an external keying interface.
- **Rig mode on TX**: the mode to select when PTT is keyed. Leave it empty to leave the rig alone, or choose RTTY, RTTYR, LSB, USB, PKTLSB or PKTUSB. Use RTTY for FSK, a data mode or SSB for AFSK. PSK and Olivia have their own setting in the **PSK and Olivia** group of the same page, with the length of the PSK preamble: see [Tuning](tuning.md#transmitting-psk31-and-psk63).
- **LTRS preamble characters**: letters-shift characters sent before the text to let the far end's decoder lock. Two by default.
- **PTT lead time**: the delay in milliseconds between keying PTT and the first character, so the rig's relays have settled. 100 ms by default.
- **Wrap sent lines at column**: RTTY has no line wrap: a line goes on until a new line is sent, and a mechanical teleprinter prints the rest of a long one on top of itself at the right margin. With a column set, the first space after that many characters is sent as a new line, in text typed by hand, from a macro or from a logger alike. A teleprinter's page is 72 characters wide, so 60 to 65 leaves room for the word that is being sent when the column is reached. 0, the default, sends the text as it is. PSK, Olivia and Contestia are not wrapped.
- **Diddle**: send LTRS while the transmitter is keyed and nothing is queued, so the signal keeps its bit clock and the far end keeps its lock. On by default.

## Typing and sending

Press **Ctrl+T** or the **TX** button to key the transmitter; text typed in the transmit pane then goes out as it is typed. Sent text turns gray. A macro with a `<TX>` tag does the same.

- **Word mode type-ahead** sends only after each space or Enter, so a typo can be fixed before the word is sent. With Auto RX on, a dangling partial word is sent once the Auto RX delay has passed.
- **Ctrl+R** or the **TX** button again finishes sending what is queued and then drops PTT.
- **Esc** or **Abort** drops PTT immediately and clears the transmit pane.
- **Clear text** (**Ctrl+K**) clears the receive panes and the transmit pane. While transmitting only the unsent text is dropped, so the record of what went out stays visible.

Your transmitted text is echoed in red into the Best guess pane and written to the session file.

## CW

In CW the text you type, a macro or a logger's text goes out as Morse, in one of three ways (*Preferences → Transmit → CW → Keying*), whatever the keying method RTTY uses:

- **The rig's keyer (CAT)**, the default. The text goes to the rig's own keyer over CAT (Hamlib's `send_morse`), with the rig in CW: the rig makes the code, its timing and its sidetone. It needs the rig connected and a rig whose Hamlib backend has the command. gtty sets the keyer's speed as each transmission starts, sends the text a couple of dozen characters at a time, and holds PTT for as long as the text takes at that speed: the rig does not report when it has finished. A rig that will not take the speed is asked for its own. **Tune** is not available (the keyer has no steady carrier to give: use the rig's), and **Net** does not apply: the rig sends on its own frequency. The header warns when the rig is not in CW.
  A Yaesu FT-710 is keyed differently, because its keyer is a message memory and its CAT PTT is a key-down in CW: the text is written to CW memory 1 (which it replaces; the radio's *CW MEMORY 1* menu must be TEXT, its default) and played from there, up to 50 characters of whole words at a time, each message when the last has been sent. PTT is not keyed. The radio transmits through its break-in, which gtty turns on for the transmission and puts back as it was.
- **Audio tone.** A tone keyed in the sound device's output, at the cursor's pitch, for a rig on a sideband (not in CW, where it takes no audio). On the upper sideband the signal is on the dial frequency plus the tone, which is where the station you are reading is. It uses the audio level of PSK, Olivia and Contestia; keep the drive below where the ALC moves, or the keying gets hard edges and clicks. **Tune** gives a steady tone.

- **K1EL WinKeyer.** The text goes to a WinKeyer (WK2, WK3, or what speaks their host protocol) on the serial port named under *WinKeyer serial device*, and the keyer keys the rig's key line, with the rig in CW. It is opened when the settings are applied and stays open, in host mode: its own speed pot and standalone settings are then not in force, the paddle is iambic B, and touching the paddle drops what gtty had given it. gtty sets its speed as each transmission starts, keeps about thirty characters ahead of what it is sending, shows each character as the keyer reports it sent, and ends the transmission when the keyer has finished. **Tune** holds the key down. Some punctuation is a prosign to the keyer: `<` or `+` is AR, `>` SK, `=` BT, `(` KN, `[` AS. The keyer's own PTT output works as it is set up in the keyer; gtty keys PTT through the rig as well, if that is on. Not on Windows yet.

**Speed (WPM)** is for all three, 5 to 60. **Rig mode on TX** selects a mode on the rig for the transmission and puts the old one back: CW for a keyer, a sideband or data mode for the tone.

Letters go out in capitals; figures and `/ ? . , = + - @` have codes. A new line is a word gap, and a character without a code is left out. Apart from the WinKeyer's there are no prosigns yet (`=` is BT, `+` is AR). The CW ID is not sent in CW, where your call is in the text.

None of the three has been tried on a transmitter yet: on simulated signals, Hamlib's dummy rig and a WinKeyer simulated from K1EL's manual only.

## After transmitting

- **Auto RX**: return to receive once the transmit buffer has been empty for the **Auto RX delay** (2 s by default). With Auto RX off the transmitter stays keyed, sending diddle, until you press RX, which is what you want when typing a long over by hand. The box in the control row mirrors this setting.
- **Clear the TX pane on return to receive**: on by default.

## Auto CQ

Tick **Auto CQ** in the control row to repeat a macro, F1 by default, with a pause between calls (5 s by default). Both are set under *Preferences → Transmit → Auto CQ*. Auto CQ stops as soon as a callsign is entered in the Call field, whether typed, clicked in the receive text or taken from the Skimmer, the band map or GridTracker, and when a transmission is aborted.

## Tune

The **Tune** button keys the transmitter with a steady mark tone and no text, for setting drive level, ALC and an antenna tuner. It switches off by itself after the **Tune time-out** (10 s by default; 0 keeps it on until you press the button again). With **Net** on, Tune uses the AFC-tracked mark frequency.

## CW identifier

gtty can send your callsign in Morse. **Send CW ID** in the menu sends it at once; **Send CW ID at the end of every transmission** appends it automatically; the `<CWID>` macro tag sends it from a macro. The text (your callsign unless **ID text** is set), speed and, for AFSK, the tone are set under *Preferences → Transmit → CW identifier*. With FSK or CAT keying the ID is sent by keying PTT, which carries the mark tone, so **Key PTT through the rig** must be on. The header bar shows **ID** while it is sent.

## TX monitor

With FSK or CAT keying the sound card output is free, so gtty can play an AFSK copy of the keyed text on it. Set **Monitor level** above zero to hear what you send.

## Net

With **Net** ticked, the transmitter uses the AFC-tracked receive tones, so you reply on the other station's exact frequency. See [Tuning](tuning.md#afc).
