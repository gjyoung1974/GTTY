---
title: Macros
nav_order: 10
---

# Macros

The twelve macro buttons, tied to **F1–F12**, send canned messages. A macro is text with tags in angle brackets that are replaced or acted on when the macro runs. The tags are the ones fldigi uses, so fldigi macros can be pasted in.

**Right-click a button** to edit its label and text. Changes are saved to the active configuration at once.
The same fields are also available together under **Preferences → Macros**, in three groups: RTTY, PSK/Olivia/Contestia and CW.

There are three sets of twelve. RTTY has one, in capitals, each transmission ending on a line of its own. PSK, Olivia and Contestia share another, in upper and lower case and without the line breaks. CW has its own, for contesting (below). The buttons, the F keys and Auto CQ use the set of the mode in use, and a right-click edits that set.

## The CW set

In CW the buttons are a contest's, as short as the code is slow. Each keys the transmitter, sends and returns to receive by itself.

| Key | Button | Sends | For |
|---|---|---|---|
| F1 | CQ | `CQ TEST <MYCALL> <MYCALL>` | Calling CQ; the button Auto CQ repeats |
| F2 | EXCH | `<CALL> 5NN <XCHG>` | Running: the exchange to the station that called |
| F3 | TU | `TU <MYCALL>` | Running: thanks, and the QSO is logged |
| F4 | MYCALL | `<MYCALL>` | Searching: answering somebody's CQ |
| F5 | S&P EXCH | `TU 5NN <XCHG>` | Searching: your exchange after theirs, and the QSO is logged |
| F6 | NR | `<XCHG> <XCHG>` | Your exchange again, when asked |
| F7 | CALL | `<CALL>` | Their call again, as a correction or to pick one out of several |
| F8 | AGN | `AGN` | Everything again |
| F9 | NR? | `NR?` | Their exchange again |
| F10 | CALL? | `CALL?` | Their call again |
| F11 | QRL? | `QRL?` | Is the frequency in use |
| F12 | 73 | `<CALL> TU 73 DE <MYCALL> SK` | Ending a QSO outside a contest, logged |

`<XCHG>` is the exchange of the contest chosen under *Preferences → Contest*: a serial number, a zone, a state. Without a contest it is empty, and a button that uses it says so and sends the report alone; for a plain serial number without setting a contest up, put `<CNTR>` in its place. The report is the cut `5NN`; write `<RST>` for the one in the log row. The speed is the **Speed** control under the scope.

## Tags

| Tag | Effect |
|---|---|
| `<TX>` | Key the transmitter and start sending what follows |
| `<RX>` | Return to receive after everything queued has been sent |
| `<TX/RX>` | Both, in that order |
| `<MYCALL>` `<MYNAME>` `<MYQTH>` `<MYLOC>` | Your callsign, name, QTH and grid from *Preferences → Station* |
| `<CALL>` `<NAME>` `<QTH>` `<LOC>` | The other station's callsign and name from the log row, and their QTH and grid when known from the logbook or callbook |
| `<RST>` | The report you send (RST S) |
| `<MYRST>` | The report you received (RST R) |
| `<CNTR>` | Your serial number, three digits with leading zeros |
| `<INCR>` `<DECR>` | Step the serial number up or down |
| `<XOUT>` | The same as `<XCHG>` |
| `<XIN>` | The exchange you received, from the log row |
| `<FREQ>` | The dial frequency in kHz, as `14085.50`; nothing when it is not known |
| `<MODE>` `<BAND>` | The mode (`RTTY`, `PSK31`) and the band (`20m`) |
| `<XCHG>` | The sent exchange: in a [contest](logging.md#contests-and-the-cabrillo-log), the exchange set under *Preferences → Contest*; otherwise empty unless set by a logger over XML-RPC |
| `<LOG>` | Log the QSO, as Ctrl+L does |
| `<CLRRX>` | Clear the receive panes |
| `<CLRTX>` | Abort and clear the transmit pane |
| `<TIME>` | UTC time as HHMM |
| `<ZT>` `<ZD>` | UTC time as HHMMZ, UTC date as YYYY-MM-DD Z |
| `<ZDT>` `<IZDT>` | UTC date and time as YYYY-MM-DD HH:MMZ, and as YYYY-MM-DDTHH:MMZ |
| `<LT>` `<LD>` | Local time as HHMM, local date as YYYY-MM-DD |
| `<LDT>` `<ILDT>` | Local date and time with the offset from UTC, as YYYY-MM-DD HH:MM+0100 and YYYY-MM-DDTHH:MM+0100 |
| `<VER>` | gtty's version |
| `<CR>` | A new line |
| `<CWID>` | Send the CW identifier |

Tag names are not case sensitive. An unknown tag is sent literally. A new line in the macro text is sent as a carriage return and line feed.

## Default macros

| Key | Label | Text |
|---|---|---|
| F1 | CQ | `<TX>CQ CQ CQ DE <MYCALL> <MYCALL> <MYCALL> PSE K` ⏎ `<RX>` |
| F2 | ANS | `<TX><CALL> <CALL> DE <MYCALL> <MYCALL> K` ⏎ `<RX>` |
| F3 | RPT | `<TX><CALL> DE <MYCALL> UR RST <RST> <RST> NAME <MYNAME> QTH <MYQTH> <MYQTH> BTU <CALL> DE <MYCALL> K` ⏎ `<RX>` |
| F4 | 73 | `<TX><CALL> DE <MYCALL> TNX FER QSO 73 SK` ⏎ `<RX><LOG>` |
| F5 | CQ TEST | `<TX>CQ TEST <MYCALL> <MYCALL> CQ` ⏎ `<RX>` |
| F6 | EXCH | `<TX><CALL> <RST> <CNTR> <CNTR> <CALL>` ⏎ `<RX>` |
| F7 | TU QRZ | `<TX>TU <MYCALL> CQ` ⏎ `<RX><LOG>` |
| F8 | AGN | `<TX>AGN AGN <CALL> <CALL>` ⏎ `<RX>` |
| F9 | MYCALL | `<MYCALL> <MYCALL>` |
| F10 | CALL | `<CALL> ` |
| F11 | TX | `<TX>` |
| F12 | RX | `<RX>` |

F1 to F4 cover a casual QSO: call CQ, answer, send the report, sign off and log. F5 to F7 are the contest run: CQ TEST, send the exchange, log and move on. F9 to F12 insert text or key the transmitter without sending anything else, for use while typing by hand.

## Tips

- A macro that ends in `<RX>` waits until the text has been sent, then drops PTT, so you can press the next F-key while it is still sending.
- Put `<LOG>` after `<RX>` so the QSO is logged as the transmission ends and the serial advances before the next one.
- **Auto CQ** repeats the macro chosen under *Preferences → Transmit* (F1 by default) at the set interval; pick F5 for a contest.
- Macros belong to the configuration, so a contest configuration can have its own set. See [Configurations](configurations.md).
- Loggers connected over XML-RPC can run a macro by number (`main.run_macro`, 0-based).
