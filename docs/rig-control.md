---
title: Rig control
nav_order: 8
---

# Rig control

gtty controls the transceiver through [Hamlib](https://hamlib.github.io/), so any rig Hamlib supports can be used. Rig control is optional: without it, gtty still decodes and transmits, and a manual dial frequency stands in for the rig's.

## Connecting a rig

Under *Preferences → Rig*:

1. Tick **Enable rig control**.
2. Choose the **Rig model**. The list is searchable; the number in brackets is Hamlib's model number.
3. Enter the **Device**: the serial port, for example `/dev/ttyUSB0` on Linux or `/dev/cu.usbserial-XXXXXXXX` on macOS (`ls /dev/cu.*` lists them; use the `cu.` name, not `tty.`), or `host:port` for a NET rigctl connection (model 2, *Hamlib NET rigctl*).
4. Set the **Serial speed** to match the rig's CAT rate menu: pick a common speed from the list beside the field, or type any other. Leave it blank to use the backend's default.
5. Choose the **PTT method**: *CAT command*, *Serial DTR*, *Serial RTS* or *None (VOX)*. For DTR or RTS PTT, a different serial port can be named under **PTT serial device**; blank uses the rig device.

A PTT line on a port of its own is keyed by gtty directly rather than through Hamlib. It therefore works with any rig model, including NET rigctl (where `rigctld` would otherwise decide how PTT is keyed), and with **Enable rig control** switched off. It is also keyed whether or not **Key PTT through the rig** (*Preferences → Transmit*) is on: that option is for PTT through the rig connection, and for VOX when off. If the port cannot be opened gtty says so when it starts, and again as *PTT failed* when you transmit. Opening a serial port raises DTR and RTS for a moment before gtty releases them, so the rig may key briefly when gtty starts or the settings change.
6. **Poll interval** sets how often frequency and mode are read (250 ms by default).

When the rig answers, the header bar shows its frequency, mode and filter width. When rig control is enabled but the rig does not answer the mode label reads *rig offline* and a toast reports the Hamlib error.

{: .warning }
Only one program may use the CAT port at a time. Close other rig control software, or point everything at a shared `rigctld` and select model 2 in gtty.

## What rig control does

- Shows frequency, mode and filter width in the header bar.
- Keys PTT and switches the rig to the **Rig mode on TX** set under *Preferences → Transmit*.
- Lets the band buttons, the band map, the Skimmer and the right-click on the waterfall QSY the rig.
- Makes the waterfall follow the rig's sideband.
- Fills the frequency and band in logged QSOs and in reports to GridTracker and the XML-RPC server.
- Drives the receiver filter and IF shift.

## Receiver filter and IF shift

The **Filter** dropdown under the tuning scope selects the receiver filter width from 250 Hz to 3000 Hz. *Rig* leaves whatever the rig has. The dropdown follows the width the rig reports, so a change made on the front panel is reflected. Not every rig has every width, and Hamlib does not say when a rig turns one down, so gtty reads the width back a second or two after setting it: if the rig is on another width, the dropdown shows that one and a toast names both. Another program that shares the rig and sets its mode can cause the same. **IF shift** moves the passband in 50 Hz steps when the rig supports it; the row is hidden otherwise. Like the dropdown, it shows the IF shift the rig reports (read about once a second), so a turn of the rig's own knob is reflected and a step starts from where the rig is.

**Filter width to select on connect** under *Preferences → Rig* applies a width automatically whenever the rig connects, for example 500 Hz for RTTY. 0 leaves the rig alone.

## Band buttons

The band buttons QSY the rig to the frequency set for each band under *Preferences → Bands*. The defaults are the centers of the customary RTTY segments:

| Band | kHz | Band | kHz |
|---|---:|---|---:|
| 160 m | 1838 | 17 m | 18100 |
| 80 m | 3580 | 15 m | 21080 |
| 40 m | 7040 | 12 m | 24920 |
| 30 m | 10142 | 10 m | 28080 |
| 20 m | 14080 | 6 m | 50300 |

Each band remembers the frequency it was last on, and its button returns there; clicking the button of the current band goes to the preset. The current band is highlighted. The band of the dial frequency is also what the logbook's dupe check and GridTracker use.

## Without a rig

With rig control off, **Dial frequency without rig** under *Preferences → Rig* is the frequency gtty believes you are on. The band buttons set it, the header bar shows it, and the logbook, GridTracker and the XML-RPC server report it. Keep it in step with the rig's dial so logged QSOs land on the right band.

## Example: Yaesu FT-710 and FTDX10

The radio's USB port presents two serial ports (a CP2105). Interface 00 (`/dev/ttyUSB0`, "Enhanced COM") carries CAT; interface 01 (`/dev/ttyUSB1`, "Standard COM") provides the DTR and RTS lines the radio can use for FSK keying and PTT.

**Rig**: *Preferences → Rig*, model **Yaesu FT-710 (1049)** (or FTDX10), device `/dev/ttyUSB0`, serial speed matching the radio's CAT RATE menu (38400), PTT method **CAT command**. Set the radio's CAT RTS menu to OFF.

**True FSK**: *Preferences → Transmit*, method **FSK via DTR**, FSK serial device `/dev/ttyUSB1`, Rig mode on TX **RTTY** (RTTY-L). On the radio set RTTY SHIFT PORT = DTR, POLARITY TX = NOR, MARK FREQUENCY 2125, SHIFT 170. Flip gtty's **Invert FSK polarity** if the far end prints garbage. Receive in RTTY-L with gtty's **Rev** off, or in RTTY-U (Hamlib "RTTYR") with Rev on.

**PSK, Olivia and Contestia**: put the radio in DATA-U (Hamlib "PKTUSB") for receive and transmit and feed the USB codec; the keying method does not matter, these modes are always audio. On the lower sideband (LSB, DATA-L) gtty turns Olivia's tones and QPSK's phase steps over to match. Set the drive with **Tune** so the ALC does not move at all.

**CW**: *Preferences → Transmit → CW → Keying*, **The rig's keyer (CAT)**, with the radio in CW. The FT-710's keyer gets the text through CW memory 1 (leave *CW MEMORY 1* as TEXT) and transmits through break-in, which gtty switches itself; see [CW](transmitting.md#cw). This is for the FT-710 only: the FTDX10 has not been tried.

**AFSK instead**: the FT-710 ignores audio input in RTTY mode, so use Rig mode on TX **PKTUSB** (DATA-U) with Rev on, or **LSB** with Rev off, and feed the USB codec. Keep the ALC just barely moving.

To test the CAT connection without the GUI run `gtty-cli rig --model 1049 --device /dev/ttyUSB0 --serial-baud 38400` with gtty closed.

## Example: FlexRadio with AetherSDR (Linux)

[AetherSDR](https://github.com/aethersdr/AetherSDR) carries both the audio (DAX, as PipeWire devices) and rig control (a rigctld-compatible CAT port) for a FLEX-6000 or 8000, so nothing connects to the radio but AetherSDR.

**In AetherSDR**

1. Put the slice in **DIGL** and set its **DAX Ch** to 1 (*VFO widget → DAX tab*).
2. In the **DAX Audio** applet switch **DAX** to *Enabled* and check that **TX stream** reads *Selected*, without *Audio blocked*. If it reads *Not selected*, click it while the radio is idle.
3. In the **CAT Control** applet switch CAT on and tick the **Rigctld** row (port 4532, VFO A = the slice).

**In gtty**

- *Preferences → Audio*: input **AetherSDR DAX 1**, output **AetherSDR TX**.
- *Preferences → Rig*: model **Hamlib NET rigctl (2)**, device `127.0.0.1:4532`, PTT method **CAT command**.
- *Preferences → Transmit*: method **AFSK (audio)**, **Key PTT through the rig** on, Rig mode on TX **PKTLSB** (DIGL) with **Rev** off, or **PKTUSB** (DIGU) with Rev on.

{: .warning }
Transmit in DIGL or DIGU, not in the radio's RTTY mode. The radio takes no DAX audio in RTTY: PTT keys and no power comes out. gtty shows *AFSK in RTTY* in the header bar when it is set up that way.

Things to know:

- **Use AetherSDR's CAT port, not the radio's own port 4992.** Hamlib's *SmartSDR Slice* models connect to the radio as a second client beside AetherSDR. They key PTT, but they cannot select the radio's RTTY mode, and the transmit audio stream belongs to AetherSDR.
- **The audio is as wide as the slice's filter.** DAX audio is taken after the filter, so open the filter to 3 kHz in DIGL or DIGU for a full waterfall and for the Skimmer. A spectrum wider than that needs the radio's IQ stream, which gtty does not read yet ([#60](https://github.com/gjyoung1974/GTTY/issues/60)).
- Set the drive with **Tune** and the **AFSK level**, watching the level on the applet's **TX** row; AetherSDR's own gain on that row applies too.
- AetherSDR's TCI server is not used: gtty does not speak TCI.

## Listing Hamlib models

```
gtty-cli rigs icom
```

prints every Hamlib model whose manufacturer or name contains the filter, with its model number and backend status.
