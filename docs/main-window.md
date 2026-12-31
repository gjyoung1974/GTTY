---
title: The main window
nav_order: 4
---

# The main window

From top to bottom the window holds the header bar, the waterfall and tuning scope, the receive panes, the transmit pane, the band buttons, the macro buttons, the log row, the control row and a status line. A sidebar on the right holds the DX cluster band map and the Skimmer list; *Preferences → Station → Sidebar on the left* moves it to the left.

The dividers between the waterfall, the receive panes and the transmit pane can be dragged.

## Header bar

| Element | Meaning |
|---|---|
| Gear button | Opens Preferences (**Ctrl+,**) |
| Frequency | The rig's dial frequency, or the manual dial frequency when no rig is connected, in kHz with two decimals |
| Mode | The rig's mode and filter width, *manual* when rig control is off, *rig offline* when it is on but the rig did not answer |
| RX / TX / TUNE / ID | What the transmitter is doing. Green while receiving, red while keyed |
| Sidebar button | Shows or hides the band map and Skimmer sidebar |
| ☰ menu | Preferences, Configurations, Band map, Skimmer, Detach XY scope, Send CW ID, Reset AFC, Clear RX, Clear all text, Clear notches, Export ADIF, Export Cabrillo, Upload QSOs, Help, About |

The window title shows the name of the active configuration when it is not *Default*.

## Waterfall and spectrum

The left part shows a spectrum of the receive audio above a scrolling waterfall. The shaded band is the tone window between the mark and space cursors, which follow the AFC. Notches are drawn as vertical marks. The frequency under the pointer is shown in the corner, as audio and as the radio frequency it comes to with the dial where it is. The radio frequency of the mark is shown beside the mark cursor at the foot of the spectrum.

UTC time stamps run down the left edge of the waterfall, spaced to suit the scroll rate (every 5 s up to every hour). When the dial moves, an orange dashed line across the waterfall marks the new frequency: the history below it was received on the old one.

By default the direction follows the rig's sideband, so in RTTY-L or LSB higher audio frequencies are on the left, the same way as the rig's own scope. Change this under *Preferences → Station → Waterfall direction*. The displayed range is 300–3000 Hz by default and is set on the same page.

Mouse actions are described under [Tuning](tuning.md).

## Scope column

To the right of the waterfall:

- **XY scope**: the classic "crossed bananas" oscilloscope tuning display. Mark drives one axis, space the other, and the trace glows and fades as on a tube. A well tuned signal shows two ellipses at right angles. Double-click it for a window of its own (see [Tuning](tuning.md#the-xy-scope)).
- **AFC readout**: how far the AFC has pulled the decoder from the nominal tones, with **SQL** appended while the squelch is closed.
- **Quality bar**: the primary decoder's signal quality, 0 to 1. With the squelch on, a red line marks the gate and the shaded part to its left is the muted range: the fill is green while text passes and grey while it is muted.
- **Level bar**: audio input level. Keep it out of the top band.
- **Filter** and **IF shift**: the rig's receiver filter width and passband shift, enabled while a rig is connected. See [Rig control](rig-control.md).
- **Squelch**: mutes decoder output below this quality; fully left is off.

## Receive panes

The engine panes sit side by side, one per enabled engine with its pane switched on in *Preferences → Decoders*. The **Best guess** pane spans the full width under them; each character in it is decided by a confidence-weighted vote of the decoder engines. *Preferences → Decoders → Put it above the engine panes* moves it to the top. The two matched-filter engines have a mode dropdown (Normal, Selective, Flutter, Custom) in their pane header.

Colors in the text:

| Color | Meaning |
|---|---|
| Blue, bold | A word that looks like a callsign |
| Green, bold, underlined | A callsign found in the Super Check Partial file |
| Bold on yellow | Your own callsign (*Preferences → Station*), also with other characters stuck to it |
| Purple, bold | `CQ` |
| Orange | The signal report, `599` or `5NN` |
| Orange, bold | The exchange: up to three short words after the report on the same line |
| Red | Your own transmitted text, echoed into every receive pane |
| Gray, small | Timestamps, when enabled |

A callsign run together with other characters (`QRZDL1ABCK`, noise glued to a call) is picked out when there is a reason to expect it: it is your own, it is the one in the **Call** field, or it is in the Super Check Partial file and at least four characters long. Clicking such a word takes the callsign without the rest.

When a station stops sending, the decoders go on printing what the band noise spells. A space is put between the last character of the transmission and that noise, so the last word, often a callsign or the exchange, stays whole.

**Click a word** in any receive pane to use it:

- a callsign goes to the **Call** field,
- a `5nn` report goes to **RST R**,
- a number goes to **Exch rcvd**,
- a word of letters goes to **Name**.

**Double-click a word** to report it to a contest logger as well, when one reads gtty's [click feed](integrations.md#contest-logger-click-feed-and-literal-transmit).

**A word in the wrong shift.** Baudot sends letters and figures on the same codes and switches between them with a shift character. When noise swallows that character the rest of the word prints in the wrong case: the serial number `126` arrives as `QWY`, since the digits share their codes with the top row of letters, and a call can arrive as `DF7:?`. Rest the pointer on such a word and a hint shows the other reading. Right-click it and choose **Change "QWY" to "126"** to rewrite it in that pane, after which it can be clicked like any other word. The hint appears for words made only of the letters Q W E R T Y U I O P and for words with punctuation in them; it is a suggestion, and ordinary words such as `TU` get one too.

Received text is kept to about 200 000 characters per pane; older text is dropped.

## Transmit pane

Type here. While transmitting, text is sent as you type and already-sent text turns gray. With *Word mode type-ahead* on, text is sent only after each space or Enter so a typo can still be fixed. The pane header reminds you of the keys: **Ctrl+T** transmit, **Ctrl+R** receive, **Esc** abort.

The pane is cleared when the transmitter returns to receive unless *Clear the TX pane on return to receive* is switched off in *Preferences → Transmit*.

## Band buttons

One button per band from 160 m to 6 m, each tuned to the customary RTTY segment, in PSK to the customary PSK frequency (14.070 MHz on 20 m), and in Olivia and Contestia to the Olivia calling frequency (14.0715 MHz), and in CW to a frequency in the CW segment (14.030 MHz). The current band is highlighted. With a rig connected the button QSYs the rig; without one it sets the manual dial frequency. Edit the frequencies under *Preferences → Bands*. Hovering a button shows its frequency.

Each band remembers where the dial last was, for RTTY, for PSK, for Olivia and for CW separately and across restarts, and its button returns you there. Click the button of the band you are already on to go to the preset frequency instead.

## Modem-only view

When a contest logger such as TLF drives gtty over XML-RPC, the logger has its own band switching, macros and log entry. The modem-only view hides the band buttons, the macro buttons and the log row, leaving the waterfall, the receive panes, the transmit pane and the control row. It is on by default; turn it off under *Preferences → Station → Modem-only view*, or switch it with **Ctrl+M**, to use gtty's own band buttons, macros and log. The band map and Skimmer sidebar shows in both views until you hide it with its button in the header bar. The F-key macros still work while hidden. The choice is saved with the configuration.

![gtty in the modem-only view: waterfall, XY scope, receive panes, transmit pane, control row and the Skimmer sidebar](screenshot-modem.png)

## Macro buttons

Twelve buttons in two rows, tied to **F1–F12**. Click or press the key to run a macro; right-click a button to edit it. See [Macros](macros.md).

## Log row

| Field | Purpose |
|---|---|
| **Call** | The station you are working. Typing a complete callsign shows worked-before information and triggers a callbook lookup |
| **RST S**, **RST R** | Reports sent and received, 599 by default |
| **Exch rcvd** | The received contest exchange |
| **Name** | The operator's name, filled from the logbook or callbook when known |
| **Serial** | Your next serial number; advances after each logged QSO |
| **DUPE** | Appears in red when the call is already in the log on this band in the mode in use |
| Info label | *New*, or *Wkd 3×, last 2026-03-14 20m Bob*, then the callbook summary |
| QSO count | Total QSOs in the logbook |
| **Log QSO** | Logs the QSO (**Ctrl+L**) |
| **Clear** | Clears the fields |
| **Logbook** | Opens the [logbook window](logging.md#the-logbook-window) |

## Control row

The controls sit in one row when the window is wide enough and wrap onto further lines when it is not.

| Control | Meaning |
|---|---|
| **TX** | Toggle the transmitter (**Ctrl+T** / **Ctrl+R**) |
| **Tune** | Key a steady mark tone to set the drive level; switches off after the configured time-out |
| **Abort** | Drop PTT immediately and discard unsent text (**Esc**) |
| **Clear text** | Clear the receive and transmit panes (**Ctrl+K**) |
| **Mode** | **RTTY**, **CW** (see [CW](tuning.md#cw), with its scope and its **Speed** and **Pitch** controls under the squelch), **PSK31**, **PSK63**, **QPSK31**, **QPSK63**, or one of seven **OLIVIA** and seven **CONTESTIA** modes (tones/bandwidth). The band buttons, the macros, the log and the rig mode on TX follow it: see [Tuning](tuning.md#psk31-and-psk63) and [Olivia and Contestia](tuning.md#olivia-and-contestia) |
| **Zoom** | Show the whole waterfall range (1×) or a half, a quarter or an eighth of it around the signal tuned in. Ctrl + scroll wheel on the waterfall does the same |
| **Baud** | 45.45, 50, 75 or 100 baud |
| **Shift** | 170, 200, 425, 450 or 850 Hz; the mark tone stays where it is |
| **Tones** | Mark/space presets; *Custom* when the tones were set freely in Preferences |
| **AFC** | Automatic frequency control follows the signal within the AFC range |
| **ATC** | Automatic threshold control normalizes the mark and space levels |
| **Rev** | Reverse mark and space, for a station that sends reversed. With rig control the tones already follow the rig's sideband (see [Tuning](tuning.md)) |
| **Net** | Transmit on the AFC-tracked receive tones rather than the nominal ones |
| **Lock** | Keep the RTTY tones fixed and QSY the connected rig on left-click, scroll wheel and Skimmer clicks (see [Tuning](tuning.md#lock)) |
| **Auto RX** | Return to receive automatically once the transmit buffer has been empty for the configured delay |
| **Auto CQ** | Repeat the CQ macro with a pause between calls until a callsign is entered. Not shown in modem-only view, where the logger sends the CQs |

In PSK, Olivia and Contestia the row shows only what applies: **Baud**, **Shift**, **Tones**, **ATC**, **Rev** and **Lock** are put away. **Tune** keys a steady carrier and **Net** transmits where AFC has the received signal. The macro buttons show the set for these modes. A warning beside the frequency in the header bar stays for as long as the rig is in a mode that takes no audio (RTTY, CW), or no audio output device is open. In RTTY the same warning reads *AFSK in RTTY* when the tones go out as audio and the rig is in its RTTY (FSK) mode, where most rigs take none. In CW, which gtty only receives, **TX** and **Tune** are greyed out and **Net** is put away as well.

## Status line

Shows rig errors, the Super Check Partial matches for the partial call in the Call field, and similar short messages. Longer messages appear as toasts at the bottom of the window.

The version of gtty that is running is at the right end of the line: `v0.6.0` for a release, `v0.6.0-3-g1a2b3c4` for a build made three commits after that release, and the commit alone for a build that saw no release tag. The text can be selected and copied into a problem report.

## Sidebar

The sidebar has two pages, **Cluster** and **Skimmer**, switched at its top. The **This band** box limits the cluster band map to the current band. The arrow button collapses the sidebar; the sidebar button in the header bar reopens it. See [DX cluster band map](cluster.md) and [Decoders](decoders.md#skimmer).
