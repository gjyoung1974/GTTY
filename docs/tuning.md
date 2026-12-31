---
title: Tuning
nav_order: 5
---

# Tuning

RTTY is sent as two audio tones, mark and space, 170 Hz apart in the usual amateur convention. gtty's decoders listen at a nominal pair of tones, 2125 Hz mark and 2295 Hz space by default, and AFC lets them follow a signal that is a little off. Tuning is a matter of putting the signal in the tone window, either by moving the window on the waterfall or by retuning the rig.

## Tones, shift and polarity

The tone pair is set by the **Tones** preset in the control row, or directly under *Preferences → RTTY* with the **Mark tone** and **Space tone** fields. Shift and polarity follow from the two tones: with space above mark the signal is "normal"; with space below mark it is "reversed", shown by the **Rev** box in the control row.

Presets:

| Preset | Mark / space |
|---|---|
| 2125 / 2295 (standard) | the default, 170 Hz shift |
| 2125 / 1955 (reversed) | the same tones with space below mark |
| 1275 / 1445 (low, standard) | low tones |
| 1275 / 1105 (low, reversed) | low tones, reversed |
| 2125 / 2975 (850 Hz shift) | wide shift, used by some utility stations |

The **Shift** dropdown in the control row offers 170, 200, 425, 450 and 850 Hz and keeps the mark tone. **Baud** offers 45.45 (amateur standard), 50, 75 and 100.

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

### Lock

Ticking **Lock** in the control row keeps the configured RTTY mark and space tones fixed instead of moving them on the waterfall. With a rig connected, left-clicks, scroll-wheel nudges and Skimmer clicks QSY the rig to bring the signal onto those tones (the same as right-click tuning), dragging on the waterfall is ignored, and QSY is refused while transmitting. Without a rig connected, those gestures fall back to moving the audio tones as usual.

**Lock** keeps whatever tones and shift are currently configured (for example 1275/1445 low tones or 850 Hz shift) and is off by default (`lock_tones` under `[rtty]` in the configuration file). It is hidden in PSK, Olivia and Contestia.

The direction of the waterfall follows the rig's sideband by default, so in RTTY-L the display reads like the rig's own scope with higher audio frequencies on the left. *Preferences → Station → Waterfall direction* can fix it to low-on-the-left or low-on-the-right. The displayed range (300–3000 Hz by default) is set on the same page; the Skimmer searches the same range.

The waterfall sets its own brightness from the band noise inside the rig's passband, so a narrow receiver filter does not wash it out. While transmitting, whether gtty keys the rig or the rig reports it is keyed by something else, the waterfall keeps scrolling but holds that level, so the muted receiver is not learned as the band and the display is right as soon as you are back on receive.

## The XY scope

The scope is the oscilloscope tuning display of a terminal unit, the "crossed bananas". The audio through a tuned circuit on the mark tone moves the beam sideways, and through one on the space tone moves it up and down; the screen glows where the beam has been and the glow dies away in about the time of one character. A tuned signal draws two ellipses at right angles, one lying flat while mark is sent and one standing upright while space is sent. When the ellipses lean, grow fat or shrink, the signal is off the tones; when one of them is missing or they do not stand at right angles, the shift is wrong. Noise is a dim cloud in the middle. The circuits follow AFC, so with AFC on the display shows the signal as the decoders have it. The bars under the screen are the mark and space levels.

*Preferences → Station → RTTY tuning scope* chooses between this display (**Oscilloscope**) and **Lines**, which joins the samples of the first decoder's own narrow filters: two thin crossed lines, in a circle, that change little when the signal is off the tones.

Double-click the scope, or use **Detach XY scope** in the application menu, to move the scope into a resizable window. A double click in that window, or on the note left in the scope's place, brings it back.
Close that window or turn off the menu option to return the scope to the main window.
The detached display follows the current RTTY, PSK or Olivia mode.

## AFC

**AFC** (automatic frequency control) measures the frequency of the tones actually received and moves the decoder's local oscillators toward them, a fraction of the error per character. The readout under the scope shows the current offset. The maximum excursion is the **AFC range** under *Preferences → RTTY* (±60 Hz by default).

**Reset AFC** in the menu returns the decoders to the nominal tones. The AFC also resets whenever the tones are changed, a band button is pressed or a rig retune is made from the waterfall.

With **Net** ticked, the transmitter uses the AFC-tracked tones rather than the nominal ones, so you answer a station exactly on its frequency even if it is a little off yours. Untick Net when you run a frequency and want to stay put.

**Experimental spectral AFC acquisition**, under *Preferences → RTTY → Decoder*, looks
for a pair of tones within the AFC range before ordinary AFC takes over. It waits for
three consistent spectra and rejects competing pairs, but can still select another
station or two unrelated carriers. It searches again after Reset AFC or a retune; the
codec2 comparison engine uses its own estimator. It is off by default. Check the
waterfall and AFC offset before transmitting, especially with Net enabled.

## ATC

**ATC** (automatic threshold control) normalizes the mark and space envelopes by their recent peaks before the decision between them is made. It is what keeps the decoder working through selective fading, where one tone drops while the other holds. Leave it on; the time constant can be tuned per engine in *Preferences → Decoders* (Custom mode).

## Squelch

The **Squelch** slider mutes decoder output while the signal quality is below the threshold. Quality is on one scale for every engine: a clean signal reads about 1, noise reads near 0. A setting around 0.3–0.5 stops the panes filling with garbage between signals; 0 prints everything. **SQL** appears next to the AFC readout while the squelch is closed.

## Notches

Up to four notch filters can be placed on the waterfall with a middle click; they are drawn as marks on the display and removed with another middle click or with **Clear notches** in the menu. Use them on a carrier or a neighboring signal that sits inside the receiver passband. Placing a fifth notch drops the oldest.

The optional **Experimental adaptive interference filter** in *Preferences → RTTY →
Decoder* uses a delayed LMS predictor to suppress steady carriers. It affects all RTTY
decoders, the RTTY Skimmer and the waterfall, and is off by default. It can also
suppress the wanted tones or worsen decoding, even when interference is present:
compare the received text with it off and prefer a manual notch when possible. It
has only been tested on simulated signals, not off-air recordings.

## PSK31 and PSK63

Choose **PSK31** or **PSK63** under **Mode** in the control row. gtty then receives and sends BPSK31 (31.25 baud, Varicode) or BPSK63 (62.5 baud) instead of RTTY. The dial stays where it is when the mode changes.

PSK63 is PSK31 at twice the speed: the signal is twice as wide, it can be twice as far off frequency (about 16 Hz) and still be pulled in, and it needs about 3 dB more signal for the same copy. It is the mode of the PSK contests. Everything below applies to both; the numbers given are PSK31's.

What changes in the window:

- **Waterfall.** One narrow cursor, 31 Hz wide, marks the signal in place of the mark and space pair. A click near a signal lands on its centre: PSK31 has to be tuned to within about 8 Hz, which is two or three pixels, so the click looks at the spectrum of the last second and takes the middle of the signal it finds. Dragging places the cursor freely, and the scroll wheel moves it in 2 Hz steps. The frequency beside the cursor is the carrier's radio frequency.
- **Zoom** (control row, or Ctrl + scroll wheel on the waterfall) shows a half, a quarter or an eighth of the waterfall range around the cursor, so a PSK31 signal is tens of pixels wide instead of a few. The view moves when the cursor leaves its middle.
- **Scope.** The XY scope becomes a phase scope: one line per symbol for the phase step from the symbol before. A signal that is tuned in draws an upright line, up for no reversal and down for a reversal. A line that leans means the signal is off frequency; a fan in all directions is noise.
- **IMD**, under the scope, is the intermodulation distortion of the signal tuned in: how far its third-order products are below its two tones, measured while the station idles (in its preamble and between words). −24 dB or better is a clean signal; a worse figure means an overdriven transmitter, and is the report the other operator wants to hear. There is no reading on a weak signal, where it would measure the noise.
- **Receive panes.** One decoder, one pane, titled with the mode. The RTTY engines, their vote and the radio's built-in decoder rest. Varicode carries upper and lower case; callsigns are recognized and clicked in either.
- **Nothing is printed without a signal.** The pane opens on a station's preamble of phase reversals, or on a signal that reads well when you tune in half way through, and closes on the steady carrier that ends a transmission or when the signal has gone. Noise between transmissions is not printed, with the squelch at 0.
- **AFC** follows the signal up to 20 Hz from where the cursor was put (*Preferences → RTTY → PSK → AFC range*; narrow it on a crowded band). It holds still while there is no signal to follow.
- **Squelch** works on the same quality bar: for PSK31 the quality says how closely the phase steps sit on 0° or 180°.
- **Band buttons** go to the PSK frequencies, which have their own column in *Preferences → Bands* and their own memory of where the dial last was.
- **Macros** are a set of their own, shared by PSK, Olivia and Contestia: in upper and lower case, and without the line breaks RTTY macros begin and end with. A right-click edits the button of the mode in use.
- **Skimmer.** With the Skimmer on, every PSK signal in the waterfall range that stands out of the noise gets a decoder (up to 24), as in fldigi's signal browser. The stations appear in the Skimmer list and as callsign labels on the waterfall, and feed the spot feed and PSK Reporter, as in RTTY; a click tunes the cursor to the station.

PSK31 does not care which sideband it is on. Put the rig in USB, LSB or a data mode (PKTUSB, DATA-U); its RTTY and CW modes take no audio. While the rig is in one of those, a warning stays in the header bar beside the frequency, with the remedy in its tooltip; the same place says so when no audio output device is open. Without rig control gtty takes the upper sideband for granted, so the waterfall runs low to high and the radio frequency shown is the dial plus the audio frequency. The cursor position is saved with the configuration and can be set under *Preferences → RTTY → PSK*.

### QPSK31 and QPSK63

**QPSK31** and **QPSK63** send two bits a symbol under a convolutional code, in the same bandwidth as the BPSK modes. They are rarely heard. Two things differ:

- **The sideband matters.** The quarter turns of phase go the other way round on the other sideband. gtty follows the rig: USB and PKTUSB one way, LSB and PKTLSB the other. Without rig control it assumes the upper sideband. A QPSK signal received on the wrong sideband prints garbage.
- **It needs more signal than BPSK here.** A QPSK signal gives the carrier detect less to go by, so the pane opens later on a weak one: on simulated signals QPSK31 loses a few characters at the start of a transmission at −5 dB SNR (in 3 kHz) where BPSK31 loses none, and is unreadable at −9 dB where BPSK31 still copies. Its code helps against bursts of interference, not against steady noise.

gtty's QPSK follows fldigi's convention as read from its source. It has not been tried against fldigi or on the air.

### Transmitting PSK31 and PSK63

PSK31 always goes out as audio on the output device, whatever keying method is set for RTTY: FSK and CAT text keying cannot send it, and gtty says so once when you choose the mode with one of them set. The level is *Preferences → Transmit → PSK, Olivia and Contestia → Audio level*, apart from RTTY's AFSK level, since these modes want less drive. The text goes out as typed, in upper and lower case. A transmission starts with a preamble of phase reversals (32 by default: one second in PSK31, half a second in PSK63) for the other station to lock on, sends reversals while you pause, and ends with a postamble of steady carrier (32 symbols by default), which closes the other station's squelch. **Tune** keys a steady carrier. With **Net** on, the transmission is where AFC has the received signal, not where the cursor was put.

Keep the transmitter linear: a PSK31 signal that drives the ALC is wide and hard to copy. Set the drive with **Tune** so that the ALC does not move, and expect about half the carrier power on the meter while the transmission idles.

*Preferences → Transmit → PSK, Olivia and Contestia* has the audio level, the rig mode to select while transmitting (left alone by default; it is put back afterwards) and the lengths of the preamble and the postamble. Since PSK31 is received in the same rig mode as it is sent in, the usual choice is to put the rig in USB or a data mode yourself and leave that setting alone.

### Logging and other programs

A QSO made in PSK31 is logged as PSK31 and exported to ADIF as `MODE` PSK with `SUBMODE` PSK31, and likewise PSK63, QPSK31 and QPSK63; the dupe check is per mode. PSK Reporter and GridTracker are told the mode. Over XML-RPC the modems are `BPSK31`, `BPSK63`, `QPSK31` and `QPSK63`, as fldigi names them: a logger can read the name and switch with `modem.set_by_name`, `modem.get_id` answers fldigi's number for the mode, and `modem.get_carrier` and `modem.set_carrier` work on the PSK carrier.

## Olivia and Contestia

Olivia sends text as a row of tones with heavy error correction. It is slow, and it copies signals well below the noise, where RTTY and PSK print nothing. Choose one of the **OLIVIA** entries under **Mode**; the two numbers are the number of tones and the bandwidth in Hz, and both stations must use the same pair.

**Contestia** is Olivia with blocks half as long and a character set of capitals, figures and punctuation: twice the speed for about 1.5 dB of sensitivity. Small letters go out as capitals. It has the same seven combinations, under the **CONTESTIA** entries.

| Tones/bandwidth | Characters per block | Olivia: a block takes | Olivia: text speed | Contestia: a block takes | Contestia: text speed |
|---|---|---|---|---|---|
| 4/125 | 2 | 2.0 s | 1 character a second | 1.0 s | 2 |
| 4/250 | 2 | 1.0 s | 2 | 0.5 s | 4 |
| 8/250 | 3 | 2.0 s | 1.5 | 1.0 s | 3 |
| 8/500 | 3 | 1.0 s | 3 | 0.5 s | 6 |
| 16/500 | 4 | 2.0 s | 2 | 1.0 s | 4 |
| 16/1000 | 4 | 1.0 s | 4 | 0.5 s | 8 |
| 32/1000 | 5 | 2.0 s | 2.5 | 1.0 s | 5 |

More tones in the same bandwidth copy weaker signals and are slower; more bandwidth is faster and needs more signal. On simulated signals OLIVIA 8/250 is error-free at −12 dB SNR (in 3 kHz of noise); PSK31 needs about −5 dB for that.

What is different from PSK:

- **Waterfall.** The cursor is as wide as the mode's bandwidth. A click on a signal that stands out of the noise puts the cursor on the middle of its band; on a weaker one it goes where you clicked. The signal does not have to be centred in it: with **AFC** on, the decoder looks for the signal up to a quarter of the bandwidth either side (or as far as *Preferences → RTTY → Olivia and Contestia → Search range* says), and the AFC readout and the cursor show where it found it. With AFC off it looks only where the cursor is, and the signal has to be within a quarter of the tone spacing.
- **Tone display**, in place of the scope: a bar for each tone and for the places between and beside them. A signal that is tuned in, in the mode you have chosen, fills the marked places and no others. Bars between the marks mean it is off by half a tone spacing; a different pattern means another number of tones or another bandwidth. On noise the display is nearly empty.
- **Text comes a block at a time, late.** A block is printed two blocks after it was received (four seconds in Olivia's 2-second modes), because that is how long it takes to be sure of a weak signal, and its first blocks should not be lost. Allow for it before you answer: the other station finished some seconds before its last words appear. *Hold text back* in Preferences shortens the wait to one block or none; a signal is then taken for one after two good blocks, or one, so noise prints more often.
- **Nothing is printed without a signal.** A signal has to stand out of the noise for three blocks running before any of it is printed, so the pane stays quiet on noise even with the squelch at 0. The 4-tone modes have the least to go by (two characters a block): in eight hours of simulated noise OLIVIA 4/125 printed 9 stray blocks and 4/250 printed 12, 8/250 none; Contestia, whose blocks are shorter, 28, 47 and 3. Raising **Squelch** asks for a stronger signal before text is printed. The quality bar says how far the signal's blocks stand out of the noise.
- **When you key the transmitter** what was held back is printed at once, and so is the block being received if at least half of it had come in and it reads clearly.
- **Either sideband.** On the lower sideband the tones arrive upside down, and gtty turns them over, for receive and transmit, while the rig is in LSB or PKTLSB. Olivia is worked on the upper sideband by convention, which is what gtty assumes without rig control.
- **Band buttons** go to the Olivia calling frequencies, which have their own column in *Preferences → Bands* and their own memory. They are dial frequencies on the upper sideband with the signal 1500 Hz up the audio: 14.0715 MHz on 20 m, for a signal on 14.073.
- **No Skimmer**: it reads RTTY and PSK.

### Transmitting Olivia and Contestia

Olivia goes out as audio, like PSK, and uses the same settings (the audio level and the rig mode on TX under *Preferences → Transmit → PSK, Olivia and Contestia*, an audio output device). As fldigi does, a transmission begins and ends with a second of two alternating tones at the edges of the band, which show the other station where to put the cursor; the same page of Preferences turns them off.

Text goes out in whole blocks. What you type waits for the next block to start, a block that is not full is filled up, and empty blocks are sent while you pause. After **RX** the block in progress is finished first. **Tune** keys a steady tone in the middle of the band, and with **Net** on the transmission is where the decoder found the received signal.

The signal is at full level all the time, text or no text: a long transmission is a long key-down. Keep the power within what the rig is rated for at 100 % duty cycle, and the drive below the point where the ALC moves.

An Olivia QSO is logged with its mode, e.g. OLIVIA 8/250, and exported to ADIF as `MODE` OLIVIA with `SUBMODE` OLIVIA 8/250. A Contestia QSO is logged as e.g. CONTESTIA 8/250 and exported as `MODE` CONTESTI, as ADIF spells it, without a submode. Over XML-RPC the modems carry fldigi's names: `OLIVIA-8/250` and `Cont-8/250`, with `-16/1K` and `-32/1K` for the 1000 Hz modes.

gtty's Olivia has been checked against fldigi's own code in both directions on simulated signals, in all seven modes; Contestia in four of them (4/125, 8/250, 16/500 on the lower sideband, 32/1000), and Olivia on the lower sideband in two. Neither has been on the air yet.

## CW

gtty reads CW and sends it: choose **CW** under **Mode**. Sending is described under [Transmitting](transmitting.md#cw): through the rig's own keyer over CAT, through a K1EL WinKeyer, or as a keyed audio tone.

The decoder is the engine of [cwsweep](https://github.com/gjyoung1974/cw-sweep). It reads every keyed signal in the receiver's passband at once and finds each station's speed, weight and spacing as it sends, by hand or by keyer, from about 8 to 50 words per minute. Of those stations gtty prints one, the one nearest the cursor.

- **Waterfall.** The cursor is 100 Hz wide. Click on a signal, or drag the cursor over it: with **AFC** on, the station nearest the middle of the cursor and within it (50 Hz either side) is read, and the AFC readout shows how far off it is, with its speed: `AFC +12 Hz  24 WPM`. With **AFC** off a station has to be within 15 Hz of where you clicked, which keeps a stronger neighbor out. Moving the cursor to another station loses nothing: it was being read already, and what it sends from then on is printed.
- **Scope.** In CW the tuning scope shows the keying of the station being read: its dits and dahs as blocks standing over the noise, the newest on the right, on a strip about a word wide at the station's speed (so the code looks the same at 15 and at 35 words per minute). A clean, well-tuned station makes blocks of even height with flat gaps between them; ragged tops are fading or a station beside it, and a strip that never comes down is a carrier. The pointer under the strip is how far the station is off the cursor, across the range AFC takes: green within 10 Hz, amber further out, and absent while no station is being read. The bar at the bottom is the station's signal to noise.
- **Speed and Pitch** are under the scope, below **Squelch**, while CW is the mode. *Speed* is the sending speed in words per minute, the same setting as *Preferences → Transmit → CW*: a change takes effect at once, also in the middle of a transmission. (The speed of the station you are reading is in the AFC readout, and is found by the decoder, not set.) *Pitch* is the cursor's audio frequency, as below: the tone you read on and, sent as audio, the tone that goes out. A change is heard at once, also while sending or with **Tune** on.
- **Zero beat** (**Ctrl+B**), under *Pitch*, tunes to the strongest station within 300 Hz of the cursor. With a rig connected the dial moves until that station is heard on the *Pitch*, which stays as you set it: you then send on the station's frequency. Without a rig the cursor moves onto the station instead. A right click on a signal in the waterfall does the same for the signal clicked, with a rig.
- **Tone.** The cursor's audio frequency is CW's own (700 Hz to begin with), under *Preferences → RTTY → CW*; a click on the waterfall sets it as well. Sent as audio, CW goes out on this tone, which is on the station being read. It is not the PSK carrier, which is where you left it when you go back.
- **Text** is in capitals, with a space between words. The prosigns are spelled out: `<AR>`, `<SK>`, `<AS>` and `<KN>`; BT is `=`. A new line begins when the station has not keyed for four seconds, or has gone. Text comes a word or so late: the decoder decides on a character when what follows it has made it certain.
- **The first words of a station** not heard before are read from about two seconds before it was noticed, once its speed and spacing are known, which takes a word or two. They then appear at once.
- **Nothing is printed without a station.** A signal has to stand out of the noise and be keyed for the decoder to follow it, so noise prints nothing with the squelch at 0 (ten minutes of simulated noise: no character). A burst of tone is read as the dit or dah it is: an `E` or a `T` now and then on a frequency where a carrier comes and goes. The **Squelch** slider keeps weak stations out: at its top only signals 30 dB over the noise (in 50 Hz) print.
- **The rig** can be in CW or on a sideband. With the rig in CW, set *Tone* to the rig's CW pitch: a station heard on that pitch is on the dial frequency, and that is what the log and the spots give for it; a station heard higher or lower is that much off the dial. On a sideband the station's frequency is the dial plus its audio frequency (minus, on the lower sideband), as in PSK. A narrow CW filter is no hindrance: the decoder finds the edges of the passband and measures the noise inside it.
- **Choosing CW under Mode** moves the dial to the band's CW segment: to where it last was in CW on that band, or else to the band button's CW frequency. A dial already below the band's RTTY, PSK and Olivia frequencies stays where it is, on the signal you may have found there. Leaving CW does not move the dial, and neither does a logger that changes the mode.
- **Band buttons** go to a frequency in each band's CW segment (14.030 MHz on 20 m), with a column of their own in *Preferences → Bands* and their own memory.
- **When you key the transmitter**, from gtty or by other means (a paddle, a logger's keyer), what was read is printed at once and nothing is read from your own signal; reading starts afresh afterwards.
- **No Skimmer** and no scope display: the Skimmer reads RTTY and PSK, and the scope is empty in CW.

A CW QSO is logged with the mode CW, exported to ADIF as `MODE` CW and to Cabrillo as `CW`. Over XML-RPC the modem is `CW`, as in fldigi.

On simulated signals (`gtty-cli encode --cw`, then `gtty-cli channel`; a 300-character QSO, three runs each) the character error rate is:

| Channel | SNR in 3 kHz | 15 WPM | 25 WPM | 35 WPM |
|---|---|---|---|---|
| White noise | −5 dB and better | 0 % | 0 % | 0 % |
| White noise | −10 dB | 2 % | 7 % | 28 % |
| Mid latitudes, quiet | +10 dB | 2 % | 2 % | 5 % |
| Mid latitudes, quiet | 0 dB | 8 % | 9 % | 12 % |
| Mid latitudes, moderate | +10 dB | 9 % | 7 % | 7 % |
| Mid latitudes, moderate | 0 dB | 23 % | 23 % | 25 % |

The fading channels are the simulator's two paths of equal strength, on which a single carrier fades out completely every few seconds; what is sent during a fade is lost to any decoder. CW reception has not been tried on the air yet.

## Rig receiver filter

With a rig connected the **Filter** dropdown under the scope selects the receiver filter width (250 Hz to 3000 Hz) through Hamlib, and **IF shift** moves the passband when the rig supports it. A width can also be applied automatically when the rig connects. See [Rig control](rig-control.md).
