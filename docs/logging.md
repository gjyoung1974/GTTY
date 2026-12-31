---
title: Logging
nav_order: 9
---

# Logging

gtty keeps an SQLite logbook, checks for dupes, exports ADIF and Cabrillo, highlights known callsigns with Super Check Partial, looks callsigns up in a callbook and can write a daily session file of everything received and sent.

## The log row

The log row sits below the macro buttons: **Call**, **RST S**, **RST R**, **Exch rcvd**, **Name**, **Serial**, then the DUPE flag, an info label, the QSO count and the **Log QSO**, **Clear** and **Logbook** buttons. See [The main window](main-window.md#log-row).

Fields are filled by:

- **clicking a word** in a receive pane (callsign, 5nn report, number or name),
- the **Skimmer** list, the **band map** and **GridTracker**, which put a callsign in the Call field,
- the **logbook** and the **callbook**, which fill Name and remember QTH and grid for the log entry,
- **loggers** driving the XML-RPC interface,
- typing. The Call field is forced to upper case.

## Logging a QSO

**Ctrl+L**, the **Log QSO** button or the `<LOG>` macro tag records the QSO with the current UTC time, the dial frequency and band, mode RTTY, both reports, the received exchange, the sent serial number as the sent exchange (in a [contest](#contests-and-the-cabrillo-log), that contest's exchange), the name and, when known from the logbook, the callbook or GridTracker, the QTH and grid. The serial number then advances, the fields clear, and a toast confirms the call. The QSO is also reported to GridTracker when that is enabled.

The logbook lives at `~/.local/share/gtty/logbook.sqlite` by default; the path is set under *Preferences → Station → Logbook database*. The count of QSOs appears next to the Log QSO button.

## The logbook window

The **Logbook** button in the log row, or *Menu → Logbook…*, opens the logbook in a window of its own, which stays open beside the main window and shows each QSO as it is logged. The newest QSOs are on top; click a column's heading to sort by it. The window shows the 2000 most recent QSOs, or the 2000 most recent that match the search.

- **Search**: type part of a callsign, band, mode, contest, grid, name, QTH, received exchange or comment.
- **Correct a QSO**: select its row, change the fields below the list, and press **Save** or Enter. The time must be written `YYYY-MM-DD HH:MM:SS`, in UTC. A QSO logged in the main window while you are typing does not disturb what you have typed.
- **Delete a QSO**: select its row and press **Delete**; gtty asks first. A deleted QSO cannot be brought back.
- **Open…** changes to another logbook file, and **New…** starts an empty one, for example one per contest. The window's title names the file in use. The choice is saved as *Preferences → Station → Logbook database*. A file chosen under **New…** that exists already is opened with the QSOs in it; it is never emptied.

The QSO count, the contest score, the DUPE flag and the band map's colors follow a correction, a deletion or a change of logbook at once.

Two things a correction does not do:

- **Other programs are not told.** GridTracker, a logbook server, Xlog and the N1MM Logger+ broadcasts got the QSO as it was first logged. Correct or delete it there as well.
- **Online logbooks are not sent the QSO again.** A QSO that LoTW, QRZ.com, Wavelog or World Radio League already has stays marked as uploaded; correct it on the service as well. A QSO that had not been uploaded yet goes out as corrected.

If you change the logbook file while an upload is running, the upload finishes, but gtty does not note its QSOs as uploaded: the next *Upload QSOs…* with that logbook open offers them again, and the services answer that they have them.

## Dupe check and worked-before

As soon as a callsign is in the Call field, **DUPE** appears in red if that call is already in the log on the current band in the mode in use; in a [contest](#contests-and-the-cabrillo-log), if it was worked in that contest on the current band. The same check colors rows in the band map and the Skimmer list: dupes are dimmed, calls never worked are in the accent color.

Once a complete callsign has been typed (600 ms after the last keystroke), the info label shows *New* or how often and when you last worked the station, for example *Wkd 3×, last 2026-03-14 20m Bob*. With **Fill Name, QTH and grid from the lookup** on (*Preferences → Callbook*), the name from the last QSO is filled in and QTH and grid are remembered for the log entry.

## Super Check Partial

A Super Check Partial file (MASTER.SCP, available from [supercheckpartial.com](https://www.supercheckpartial.com/)) lists callsigns active in contests. Put the path under *Preferences → Station → Super Check Partial file*; the default is `~/.local/share/gtty/MASTER.SCP`. When loaded:

- callsigns in the file are underlined in green in the receive text, while other callsign-shaped words are blue;
- with three or more characters in the Call field, the status line shows up to twelve calls containing that fragment.

## Callbook lookup

*Preferences → Callbook* chooses **QRZ.com XML** (needs an XML subscription) or **HamQTH** (free account) and takes the username and password. When a complete callsign has been typed, gtty looks it up and shows name, QTH and grid in the info label after the worked-before text; with auto-fill on, the first name goes to the Name field and QTH and grid are remembered for the log entry. Values already filled from the logbook are kept.

{: .warning }
The password is kept in the system keyring: the Secret Service on Linux (GNOME Keyring, KWallet), the Keychain on macOS. The configuration file records only that it is there, so copying a configuration to another machine does not carry the password; gtty asks for it again there. A password that an older version left in the file is moved to the keyring the first time gtty starts with that configuration.

When no keyring answers (a session without one, or a build without libsecret), gtty says so once and the password stays in plain text in the configuration file under `~/.config/gtty/profiles/`, as before.

Lookups need a build with libcurl; the Debian packages and the AppImage have it.

## ADIF export

**Export ADIF…** in the menu writes the whole logbook to a file (`gtty-log.adi` by default) for import into another logger or an online log. QSOs can also be sent straight to LoTW, QRZ.com, Wavelog and World Radio League (below), and GridTracker can forward each QSO as it is logged; see [Integrations](integrations.md).

## Contests and the Cabrillo log

A contest sponsor takes your log as a Cabrillo file. gtty writes one when it knows which contest you are in.

Before the contest, under *Preferences → Contest*:

1. **Contest**: pick one from the list, or type the Cabrillo name the sponsor's rules give (`CQ-WPX-RTTY`). Blank means no contest.
2. **Exchange you send**: what you send after the report. `#` stands for the serial number.

   | Contest | Exchange | Example |
   |---|---|---|
   | CQ WW RTTY | CQ zone, then your state or province (W and VE) or `DX` | `05 CA`, `14 DX` |
   | CQ WPX RTTY | Serial number | `#` |
   | ARRL RTTY Roundup | State or province (W and VE), or the serial number (DX) | `CA`, `#` |

3. **QSOs count from**: the UTC date the contest starts. gtty sets it to today when you change the contest. It separates this year's QSOs from last year's, which carry the same contest name.
4. Under **Cabrillo log**, your location and categories. Which categories exist depends on the contest: read its rules.

While a contest is set:

- each QSO you log carries the contest's name, and its sent exchange is the one from step 2 (`042` for `#` at serial 42, `05 CA` as it is);
- the `<XCHG>` [macro tag](macros.md) sends that exchange, so `<TX><CALL> <RST> <XCHG> <XCHG> <CALL><RX>` is the exchange message in any contest;
- **DUPE** means worked in this contest on this band, since the date in step 3. A station you worked last month outside the contest is not a dupe;
- the QSO count says how many of the QSOs are in the contest, or with a [country file](#the-country-file-and-the-score) the claimed score;
- type the exchange you receive into **Exch rcvd** as the sponsor wants it in the log, parts separated by a space: `14 DX`, `107`.

After the contest, **Export Cabrillo…** in the menu writes the contest's QSOs, oldest first, to a file named after your callsign. The file is Cabrillo 3.0: the header from *Preferences → Contest*, your callsign and grid from *Preferences → Station*, then one `QSO:` line for each QSO:

```
QSO: 14073 RY 2026-09-26 0006 N0CALL        599 05 CA  VA3PC         599 04 ON
```

RTTY is `RY`; PSK, Olivia and Contestia are `DG`; a QSO logged in CW is `CW`, and `CATEGORY-MODE` is then `CW`, or `MIXED` when the log has other modes too. The frequency is in kHz, the bottom of the band when no rig was connected. A multi-operator log gets the transmitter column, always `0`.

Read the file before you send it: it is plain text, and the sponsor's robot answers with what it does not like. Set **Contest** back to blank when the contest is over.

The ADIF export carries the contest's name in `CONTEST_ID`.

### The country file and the score

Scoring needs to know where a station is. That comes from the country file, `cty.dat`, which Jim Reisert, AD1C, keeps up to date at [country-files.com](https://www.country-files.com/). Download `cty.dat` there (the site does not allow programs to fetch it) and save it as `~/.local/share/gtty/cty.dat`, or set another path under *Preferences → Station → Country file*. Fetch a new one before a contest: callsigns change entity every week.

With the file loaded:

- the info label says where the station in the Call field is: *New · Fed. Rep. of Germany, EU, zone 14*;
- the tooltip of a row in the Skimmer list says the same;
- in CQ WW RTTY, CQ WPX RTTY and the ARRL RTTY Roundup, the info label adds what the station is worth now, on this band: *3 pts · NEW country, zone*;
- the QSO count becomes the claimed score, *57 QSOs, 131 pts × 40 = 5240*, and its tooltip lists the multipliers by kind and the dupes;
- the Cabrillo log carries the score as `CLAIMED-SCORE`, and the [N1MM packets](integrations.md#n1mm-logger-udp-broadcasts) carry the country, the continent, the points and the new multipliers of each QSO.

| Contest | Points for a QSO | Multipliers | Score |
|---|---|---|---|
| CQ WW RTTY | 1 in your own country, 2 on your continent, 3 on another | On each band: countries (DXCC and WAE lists), CQ zones, and the 48 states, DC and 14 Canadian call areas | Points × multipliers |
| CQ WPX RTTY | The same 1, 2 and 3 on 20, 15 and 10 m; 2, 4 and 6 on 40 and 80 m | Prefixes, once each | Points × prefixes |
| ARRL RTTY Roundup | 1 | Once each: the 48 states and DC, the Canadian provinces and territories with Labrador, and DXCC entities other than the USA and Canada. Hawaii and Alaska are entities | Points × multipliers |

In all three a station counts once on each of 80, 40, 20, 15 and 10 m; a dupe and a QSO on another band score nothing. A station at sea (`/MM`) is in no country: in CQ WW it counts for its zone alone.

The zone in CQ WW is the one you typed into **Exch rcvd**; when you typed none, the country file's. A state or province counts when it is one of the sponsors' abbreviations (`NWT`, `PEI` and `NF` are taken for `NT`, `PE` and `NL`).

The score is what your log claims. The sponsor checks every QSO against the other station's log, and the final score is lower.

Limits: gtty knows three contests by name, and any other works by its Cabrillo name with the same `QSO:` line. That line fits contests whose exchange is a report and one or two more parts; a contest with another layout needs the file edited by hand. A QSO cannot be edited or deleted in gtty yet, so a mistake is corrected in the exported file.

## Online logbooks: LoTW, QRZ.com, Wavelog, World Radio League
{: #online-logbooks-lotw-qrzcom-wavelog }

gtty can send logged QSOs on to ARRL's Logbook of The World, to your QRZ.com logbook, to a Wavelog site and to World Radio League. Each is set up on its own under *Preferences → Online logs* and is off until you switch it on there:

| Upload | What happens |
|---|---|
| **Off** | Nothing is sent |
| **Each QSO as it is logged** | The QSO goes out as soon as it is in gtty's logbook |
| **Only on request** | Nothing goes out until you choose **Upload QSOs…** in the menu |

**Upload QSOs…** in the menu says how many QSOs each logbook has not had yet and asks before it sends anything. It is also how a QSO that could not be delivered when it was logged (no network, the site down) is sent again. Uploads run in the background; a notice says what became of them. A QSO the logbook says it already has counts as uploaded.

{: .note }
gtty remembers in its logbook file which QSO went where. A log that was kept before a logbook was set up here has all its QSOs "not uploaded". If the online logbook has them already from elsewhere, choose **Mark as uploaded** in the Upload dialog: that sends nothing. Otherwise **Upload** sends the oldest 200 per logbook at a time; ask again for the next.

Station callsign and grid are taken from *Preferences → Station*; set the callsign first.

### Logbook of The World

LoTW takes only QSOs signed with your callsign certificate, and signing is what ARRL's [TQSL](https://lotw.arrl.org/lotw-help/installation/) does. gtty does not sign anything itself: it writes the QSOs to a temporary ADIF file and runs your TQSL on it (`tqsl -d -u -a compliant -x`, with `-l` and the Station Location when one is given), which signs and uploads them without showing its window. So before switching this on:

1. Install TQSL and get your callsign certificate into it.
2. Make a Station Location in TQSL for where you operate from.
3. In gtty, enter that Station Location's name. Left blank, TQSL uses the location it finds for the callsign.
4. If `tqsl` is not on the `PATH`, give the full path of the program (on macOS it is inside the application bundle, usually `/Applications/TrustedQSL/tqsl.app/Contents/MacOS/tqsl`).

A certificate protected by a passphrase makes TQSL ask for it at every upload. QSOs TQSL has signed before are left out by it (`-a compliant`) and count as uploaded.

### QRZ.com logbook

Enter the **API key** of your logbook: on QRZ.com open the logbook, then *Settings*; the key looks like `ABCD-1234-EF56-7890`. It is not the callbook password, and each logbook has its own. QRZ.com accepts QSOs through the key from subscribers; without a subscription it refuses them and gtty shows what it answered.

### Wavelog

Thanks to Michel for suggesting this one. Enter:

- the **address** of your Wavelog, as you open it in the browser (`https://log.example.org`, or `https://example.org/wavelog`);
- the **station location ID**: the number of the station location the QSOs belong to, shown in Wavelog under *Station Setup*;
- an **API token or key**. A token that starts with `wl2_` is used with Wavelog's [API v2](https://docs.wavelog.org/developer/api-v2/logbook/) (Wavelog 3.1 and later) and needs the scope `qso:write`. Any other key is used with the older API and must be a read/write key.

To have QSOs appear in Wavelog without a key there is also the WSJT-X UDP route through WaveLogGate; see [Integrations](integrations.md).

### World Radio League

Thanks to KG5EIU for suggesting this one. gtty uses World Radio League's [developer API](https://worldradioleague.com/developer/), which is free to use. Enter:

- an **API key**: sign in to World Radio League, open *Integrations → Developer API* and choose *Generate API key*. The key starts with `wrl_live_` and is shown only once, so copy it straight into gtty. One key is for your whole account.
- the **logbook**, if you have more than one there: its name as World Radio League shows it (capitals do not matter), or its ID. Left blank, the QSOs go to your default logbook: the only one you have, or the one chosen beside the key under *Integrations → Developer API*. With several logbooks and neither a name here nor a default there, World Radio League refuses the QSO and gtty says so. A QSO cannot be moved to another logbook afterwards, so check the name before the first upload.

Each QSO is sent on its own, with your callsign and grid from *Preferences → Station*. A received contest exchange has no field of its own there: it goes into the notes, after the comment. World Radio League counts a QSO as one it already has when the callsign, your callsign, the band and the mode agree and the times are within 15 minutes; gtty then counts it as uploaded.

World Radio League takes 60 QSOs a minute and 5,000 a day from one account. **Upload QSOs…** with more than 60 to send pauses when it is told to wait, for a minute at most, and goes on by itself; 200 QSOs take a few minutes. Past the daily number the rest stays for the next day's upload.

### Where the keys are kept

The QRZ.com key, the Wavelog token and the World Radio League key are kept like the callbook password: in the system keyring where there is one, otherwise in the configuration file (see the note under [Callbook lookup](#callbook-lookup)). LoTW needs no key in gtty; the certificate stays with TQSL.

QRZ.com, Wavelog and World Radio League uploads need a build with libcurl; the Debian packages and the AppImage have it.

## Timestamps and the session file

Under *Preferences → Station*:

- **Timestamps at the start of each received and sent line** prefixes each line in the receive panes with the UTC time, the lines you send included.
- **Save received and sent text to a daily session file** appends everything from the Best guess pane and everything you send to `gtty-<date>.txt` in the **Session file directory** (`~/.local/share/gtty/sessions` by default). Lines are stamped with the UTC time and marked RX or TX; the session start and end are recorded.

The session file is the raw material for tuning the decoders on your own recordings, together with `gtty-cli record`.
