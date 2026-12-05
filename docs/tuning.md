---
title: Tuning
nav_order: 5
---

# Tuning

RTTY is sent as two audio tones, mark and space, 170 Hz apart in the usual amateur convention. gtty's decoders listen at a nominal pair of tones, 2125 Hz mark and 2295 Hz space by default, and AFC lets them follow a signal that is a little off. Tuning is a matter of putting the signal in the tone window, either by moving the window on the waterfall or by retuning the rig.

## Tones, shift and polarity

The tone pair is set by the **Tones** preset behind the **⋮** button in the control row, or directly under *Preferences → RTTY* with the **Mark tone** and **Space tone** fields. Shift and polarity follow from the two tones: with space above mark the signal is "normal"; with space below mark it is "reversed", shown by the **Rev** box in the control row.

Presets:

| Preset | Mark / space |
|---|---|
| 2125 / 2295 (standard) | the default, 170 Hz shift |
| 2125 / 1955 (reversed) | the same tones with space below mark |
| 1275 / 1445 (low, standard) | low tones |
| 1275 / 1105 (low, reversed) | low tones, reversed |
| 2125 / 2975 (850 Hz shift) | wide shift, used by some utility stations |

The **Shift** dropdown, behind the **⋮** button in the control row, offers 170, 200, 425, 450 and 850 Hz and keeps the mark tone. **Baud** offers 45.45 (amateur standard), 50, 75 and 100.

The default tones, mark below space, are how an RTTY signal sounds with the receiver on the lower sideband (LSB, or the rig's RTTY mode), which is the amateur convention. On the upper sideband the audio is mirrored and mark is the higher tone.

With rig control on, gtty follows the rig: while it reports **USB** or **PKTUSB**, mark and space are exchanged for receive and transmit, and a notice says so. The tone pair on the waterfall stays where it is; only the roles of the two tones change. **Rev** is then left for a station that sends reversed. This is what Fldigi does, so the same Rev setting works in both. The rig's own reverse mode (RTTY-R) is not followed, since that is a choice made on the radio. Turn the behavior off with *Preferences → RTTY → Follow the rig's sideband*.

**Rev** exchanges mark and space where they are: the tone pair, and a signal tuned in on it, stay put, and the **Tones** preset keeps its name.

Without rig control gtty cannot know the sideband and assumes the lower one: tick **Rev** yourself when the rig is in USB. If a strong, well tuned signal prints garbage, Rev is the first thing to try.

## The waterfall

Mouse actions on the waterfall:

| Action | Effect |
|---|---|
| **Left click** | Move the tone window so its center is at the clicked frequency |
| **Drag inside the tone window** | Slide the window along the band |
| **Drag elsewhere** | Drag the window center with the pointer |
| **Scroll wheel** | Nudge the tones by 10 Hz |
| **Right click** | Retune the rig so the clicked signal lands on the nominal tones (needs a connected rig) |
| **Middle click** | Place a notch at that frequency, or remove the notch already there |

Right-click tuning is the contester's way: the signal lands on the nominal tones, so the rig's narrow filter and the decoders agree, and **Net** has nothing to correct.

The direction of the waterfall follows the rig's sideband by default, so in RTTY-L the display reads like the rig's own scope with higher audio frequencies on the left. *Preferences → Station → Waterfall direction* can fix it to low-on-the-left or low-on-the-right. The displayed range (300–3000 Hz by default) is set on the same page; the Skimmer searches the same range.

The waterfall sets its own brightness from the band noise inside the rig's passband, so a narrow receiver filter does not wash it out. While transmitting, whether gtty keys the rig or the rig reports it is keyed by something else, the waterfall keeps scrolling but holds that level, so the muted receiver is not learned as the band and the display is right as soon as you are back on receive.

## The XY scope

The scope plots the filtered mark channel against the filtered space channel. A tuned signal draws two ellipses at right angles: one lights while mark is sent, the other while space is sent. When the pattern is tilted or one ellipse is missing, the signal is off the tones or the shift is wrong. The mark and space levels also set the brightness of the two ellipses.

## AFC

**AFC** (automatic frequency control) measures the frequency of the tones actually received and moves the decoder's local oscillators toward them, a fraction of the error per character. The readout under the scope shows the current offset. The maximum excursion is the **AFC range** under *Preferences → RTTY* (±60 Hz by default).

**Reset AFC** in the menu returns the decoders to the nominal tones. The AFC also resets whenever the tones are changed, a band button is pressed or a rig retune is made from the waterfall.

With **Net** ticked, the transmitter uses the AFC-tracked tones rather than the nominal ones, so you answer a station exactly on its frequency even if it is a little off yours. Untick Net when you run a frequency and want to stay put.

## ATC

**ATC** (automatic threshold control) normalizes the mark and space envelopes by their recent peaks before the decision between them is made. It is what keeps the decoder working through selective fading, where one tone drops while the other holds. Leave it on; the time constant can be tuned per engine in *Preferences → Decoders* (Custom mode).

## Squelch

The **Squelch** slider mutes decoder output while the signal quality is below the threshold. Quality is on one scale for every engine: a clean signal reads about 1, noise reads near 0. A setting around 0.3–0.5 stops the panes filling with garbage between signals; 0 prints everything. **SQL** appears next to the AFC readout while the squelch is closed.

## Notches

Up to four notch filters can be placed on the waterfall with a middle click; they are drawn as marks on the display and removed with another middle click or with **Clear notches** in the menu. Use them on a carrier or a neighboring signal that sits inside the receiver passband. Placing a fifth notch drops the oldest.

## PSK31 and PSK63

Choose **PSK31** or **PSK63** under **Mode** in the control row. gtty then receives and sends BPSK31 (31.25 baud, Varicode) or BPSK63 (62.5 baud) instead of RTTY. The dial stays where it is when the mode changes.

PSK63 is PSK31 at twice the speed: the signal is twice as wide, it can be twice as far off frequency (about 16 Hz) and still be pulled in, and it needs about 3 dB more signal for the same copy. It is the mode of the PSK contests. Everything below applies to both; the numbers given are PSK31's.

What changes in the window:

- **Waterfall.** One narrow cursor, 31 Hz wide, marks the signal in place of the mark and space pair. A click near a signal lands on its centre: PSK31 has to be tuned to within about 8 Hz, which is two or three pixels, so the click looks at the spectrum of the last second and takes the middle of the signal it finds. Dragging places the cursor freely, and the scroll wheel moves it in 2 Hz steps. The frequency beside the cursor is the carrier's radio frequency.
- **Scope.** The XY scope becomes a phase scope: one line per symbol for the phase step from the symbol before. A signal that is tuned in draws an upright line, up for no reversal and down for a reversal. A line that leans means the signal is off frequency; a fan in all directions is noise.
- **Receive panes.** One decoder, one pane, titled with the mode. The RTTY engines, their vote, the radio's built-in decoder and the Skimmer rest. Varicode carries upper and lower case; callsigns are recognized and clicked in either.
- **AFC** follows the signal up to 20 Hz from where the cursor was put. It holds still while there is no signal to follow.
- **Squelch** works on the same quality bar: for PSK31 the quality says how closely the phase steps sit on 0° or 180°.
- **Band buttons** go to the PSK frequencies, which have their own column in *Preferences → Bands* and their own memory of where the dial last was. PSK31, PSK63 and Olivia share them.

PSK31 is worked on the upper sideband. Put the rig in USB or a data mode (PKTUSB, DATA-U); its RTTY mode has the wrong filter and offset and takes no audio, and gtty says so if the rig is in it when you switch to PSK31 or start to transmit. Without rig control gtty takes the upper sideband for granted in PSK31, so the waterfall runs low to high and the radio frequency shown is the dial plus the audio frequency. The cursor position is saved with the configuration.

### Transmitting PSK31 and PSK63

PSK31 always goes out as audio on the output device, at the *AFSK level*, whatever keying method is set for RTTY: FSK and CAT text keying cannot send it. The text goes out as typed, in upper and lower case. A transmission starts with a preamble of phase reversals (32 by default: one second in PSK31, half a second in PSK63) for the other station to lock on, sends reversals while you pause, and ends with 32 symbols of steady carrier. **Tune** keys a steady carrier. With **Net** on, the transmission is where AFC has the received signal, not where the cursor was put.

Keep the transmitter linear: a PSK31 signal that drives the ALC is wide and hard to copy. Set the drive with **Tune** so that the ALC does not move, and expect about half the carrier power on the meter while the transmission idles.

*Preferences → Transmit → PSK and Olivia* has the rig mode to select while transmitting (left alone by default; it is put back afterwards) and the length of the preamble. Since PSK31 is received in the same rig mode as it is sent in, the usual choice is to put the rig in USB or a data mode yourself and leave that setting alone.

### Logging and other programs

A QSO made in PSK31 is logged as PSK31 and exported to ADIF as `MODE` PSK with `SUBMODE` PSK31, one in PSK63 with `SUBMODE` PSK63; the dupe check is per mode. PSK Reporter and GridTracker are told the mode. Over XML-RPC the modems are `BPSK31` and `BPSK63`, as fldigi names them: a logger can read the name and switch with `modem.set_by_name`, and `modem.get_carrier` and `modem.set_carrier` work on the PSK carrier.

## Olivia

Olivia sends text as a row of tones with heavy error correction. It is slow, and it copies signals well below the noise, where RTTY and PSK print nothing. Choose one of the **OLIVIA** entries under **Mode**; the two numbers are the number of tones and the bandwidth in Hz, and both stations must use the same pair.

| Mode | Characters per block | A block takes | Text speed |
|---|---|---|---|
| OLIVIA 4/125 | 2 | 2.0 s | 1 character a second |
| OLIVIA 4/250 | 2 | 1.0 s | 2 |
| OLIVIA 8/250 | 3 | 2.0 s | 1.5 |
| OLIVIA 8/500 | 3 | 1.0 s | 3 |
| OLIVIA 16/500 | 4 | 2.0 s | 2 |
| OLIVIA 16/1000 | 4 | 1.0 s | 4 |
| OLIVIA 32/1000 | 5 | 2.0 s | 2.5 |

More tones in the same bandwidth copy weaker signals and are slower; more bandwidth is faster and needs more signal. On simulated signals OLIVIA 8/250 is error-free at −12 dB SNR (in 3 kHz of noise); PSK31 needs about −5 dB for that.

What is different from PSK:

- **Waterfall.** The cursor is as wide as the mode's bandwidth, and a click puts its middle where you clicked. The signal does not have to be centred in it: with **AFC** on, the decoder looks for the signal up to a quarter of the bandwidth either side, and the AFC readout and the cursor show where it found it. With AFC off it looks only where the cursor is, and the signal has to be within a quarter of the tone spacing.
- **Text comes a block at a time, late.** A block is printed two blocks after it was received (four seconds in the 2-second modes), because that is how long it can take to be sure of a weak signal, and its first blocks should not be lost. Allow for it before you answer: the other station finished some seconds before its last words appear.
- **Nothing is printed without a signal.** A block is printed only if the error correction finds a signal in it, so the pane stays quiet on noise even with the squelch at 0. (The 4-tone modes have the least to go by: there a stray pair of characters turns up on noise every ten minutes or so.) Raising **Squelch** asks for a stronger signal before text is printed. The quality bar says how far the signal's blocks stand out of the noise.
- **No scope**: there is no phase or tone pair to show.
- **Upper sideband only.** On the lower sideband the tones arrive upside down and nothing decodes (PSK does not care which sideband; Olivia does).

### Transmitting Olivia

Olivia goes out as audio, like PSK, and uses the same settings (*AFSK level*, the rig mode on TX under *Preferences → Transmit → PSK and Olivia*, an audio output device). As fldigi does, a transmission begins and ends with a second of two alternating tones at the edges of the band, which show the other station where to put the cursor.

Text goes out in whole blocks. What you type waits for the next block to start, a block that is not full is filled up, and empty blocks are sent while you pause. After **RX** the block in progress is finished first. **Tune** keys a steady tone in the middle of the band, and with **Net** on the transmission is where the decoder found the received signal.

The signal is at full level all the time, text or no text: a long transmission is a long key-down. Keep the power within what the rig is rated for at 100 % duty cycle, and the drive below the point where the ALC moves.

An Olivia QSO is logged with its mode, e.g. OLIVIA 8/250, and exported to ADIF as `MODE` OLIVIA with `SUBMODE` OLIVIA 8/250. Over XML-RPC the modems carry fldigi's names: `OLIVIA-8/250`, and `OLIVIA-16/1K` and `OLIVIA-32/1K` for the 1000 Hz modes.

gtty's Olivia has been checked against fldigi's own code in both directions on simulated signals, in all seven modes. It has not been on the air yet.

## Rig receiver filter

With a rig connected the **Filter** dropdown under the scope selects the receiver filter width (250 Hz to 3000 Hz) through Hamlib, and **IF shift** moves the passband when the rig supports it. A width can also be applied automatically when the rig connects. See [Rig control](rig-control.md).
