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

## PSK31

Choose **PSK31** under **Mode** in the control row. gtty then receives and sends BPSK31 (31.25 baud, Varicode) instead of RTTY. The dial stays where it is when the mode changes.

What changes in the window:

- **Waterfall.** One narrow cursor, 31 Hz wide, marks the signal in place of the mark and space pair. A click near a signal lands on its centre: PSK31 has to be tuned to within about 8 Hz, which is two or three pixels, so the click looks at the spectrum of the last second and takes the middle of the signal it finds. Dragging places the cursor freely, and the scroll wheel moves it in 2 Hz steps. The frequency beside the cursor is the carrier's radio frequency.
- **Scope.** The XY scope becomes a phase scope: one line per symbol for the phase step from the symbol before. A signal that is tuned in draws an upright line, up for no reversal and down for a reversal. A line that leans means the signal is off frequency; a fan in all directions is noise.
- **Receive panes.** One decoder, one pane, titled **PSK31**. The RTTY engines, their vote, the radio's built-in decoder and the Skimmer rest. Varicode carries upper and lower case; callsigns are recognized and clicked in either.
- **AFC** follows the signal up to 20 Hz from where the cursor was put. It holds still while there is no signal to follow.
- **Squelch** works on the same quality bar: for PSK31 the quality says how closely the phase steps sit on 0° or 180°.
- **Band buttons** go to the PSK31 frequencies, which have their own column in *Preferences → Bands* and their own memory of where the dial last was.

PSK31 is worked on the upper sideband. Put the rig in USB or a data mode (PKTUSB, DATA-U); its RTTY mode has the wrong filter and offset and takes no audio, and gtty says so if the rig is in it when you switch to PSK31 or start to transmit. Without rig control gtty takes the upper sideband for granted in PSK31, so the waterfall runs low to high and the radio frequency shown is the dial plus the audio frequency. The cursor position is saved with the configuration.

### Transmitting PSK31

PSK31 always goes out as audio on the output device, at the *AFSK level*, whatever keying method is set for RTTY: FSK and CAT text keying cannot send it. The text goes out as typed, in upper and lower case. A transmission starts with a preamble of phase reversals (32 by default, one second) for the other station to lock on, sends reversals while you pause, and ends with a second of steady carrier. **Tune** keys a steady carrier. With **Net** on, the transmission is where AFC has the received signal, not where the cursor was put.

Keep the transmitter linear: a PSK31 signal that drives the ALC is wide and hard to copy. Set the drive with **Tune** so that the ALC does not move, and expect about half the carrier power on the meter while the transmission idles.

*Preferences → Transmit → PSK31* has the rig mode to select while transmitting (left alone by default; it is put back afterwards) and the length of the preamble. Since PSK31 is received in the same rig mode as it is sent in, the usual choice is to put the rig in USB or a data mode yourself and leave that setting alone.

### Logging and other programs

A QSO made in PSK31 is logged as PSK31 and exported to ADIF as `MODE` PSK with `SUBMODE` PSK31; the dupe check is per mode. PSK Reporter and GridTracker are told PSK31. Over XML-RPC the modem is `BPSK31`, as fldigi names it: a logger can read it and switch with `modem.set_by_name`, and `modem.get_carrier` and `modem.set_carrier` work on the PSK31 carrier.

## Rig receiver filter

With a rig connected the **Filter** dropdown under the scope selects the receiver filter width (250 Hz to 3000 Hz) through Hamlib, and **IF shift** moves the passband when the rig supports it. A width can also be applied automatically when the rig connects. See [Rig control](rig-control.md).
