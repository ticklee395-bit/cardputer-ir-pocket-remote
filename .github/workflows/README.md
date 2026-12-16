# IR Pocket Remote for M5Stack Cardputer ADV

A Cardputer ADV IR remote browser for M5Launcher. It reads a plain-text remote database from the microSD card and sends supported parsed IR codes.

## Important: what the receiver can and cannot tell you

This version uses the external Grove pins in parallel:

- **TX:** Grove yellow, GPIO 2 (default) for the external IR transmitter.
- **RX:** Grove white, GPIO 1 for a separate 38 kHz demodulating IR receiver.

The receiver runs continuously while the application is open, including while you browse and step through scanner candidates. It can decode IR signals that arrive at the receiver, such as commands from another handheld remote. The ESP32-S3 can run IRremote's receive sampling alongside its ESP32 LEDC-based transmit carrier; the library documents simultaneous send/receive support. The receiver decodes captured frames in the main loop while its sampling interrupt continues in the background.

**An ordinary TV/projector IR receiver does not send an acknowledgement back to the remote.** A TV usually only receives IR; it does not transmit a status message saying “powered on”, “volume changed”, or “input changed”. Therefore this receiver cannot reliably know what changed on the TV after transmitting a command. The scanner sends one candidate POWER command at a time and asks you to confirm visually with Enter. If an unusual device does transmit an IR reply, the RX monitor can show that incoming code, but this is not a general TV-state detector. For automatic state feedback you need a separate signal such as HDMI-CEC, a camera/light sensor, or power monitoring.

The external transmitter and receiver are separate pieces of hardware. A dual-LED transmitter-only board does **not** contain an IR receiver. To use RX, attach a demodulating receiver module (for example a 38 kHz receiver) with its output to GPIO 1 and common ground. Power the receiver at **3.3 V** or use level shifting so its output never drives GPIO 1 above 3.3 V. The Cardputer Grove red wire is 5 V; do not connect a 5 V logic output directly to GPIO 1. Check the exact module pinout before connecting it.

## Features

- TV, projector, audio/video, and all-remote library browsing.
- Brand search and supported parsed-code sending.
- Power-code scanner for TV and projector categories. It sends a candidate, waits for visual confirmation, and saves confirmed matches to `/IRRemote/confirmed.csv`.
- Background IR receive monitor showing protocol, address, command, and bit length.
- TX output selection: external Grove GPIO 2 or built-in GPIO 44. GPIO 1 is reserved for RX and is not offered as TX while the receiver is active.
- Selected TX pin saved in NVS.

## Cardputer ADV wiring

| Grove conductor | Cardputer ADV | Use in this app |
|---|---:|---|
| Black | GND | Common ground |
| Red | 5 V | Transmitter module supply only if its specifications require/support 5 V; not used to power a 5 V-output receiver directly |
| Yellow | GPIO 2 | External IR transmitter input (default TX) |
| White | GPIO 1 | IR receiver output (RX) |

M5Stack documents the ADV internal IR TX as GPIO 44 and Grove as GPIO 2 / GPIO 1. Check the electrical requirements of the exact boards before connecting them. Do not connect an IR LED directly to a GPIO; use a module's driver circuit.

## microSD layout

Copy the `sdcard/IRRemote` folder to the root of a FAT32 card. It should contain:

```text
/IRRemote/remotes.csv
```

The starter CSV is deliberately small. To populate it with the community TV/projector database, follow the importer steps below. The importer takes the public Lucaslhm/Flipper-IRDB repository, whose README identifies its license as CC0-1.0, and converts supported parsed IR signals into the app's CSV format. It skips raw captures, unsupported protocols, and codes wider than the current app's address/command fields; therefore it is not every signal in that repository.

```sh
git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB.git
python3 tools/import_flipper_irdb.py Flipper-IRDB --out sdcard/IRRemote/remotes.csv
```

Copy the generated `remotes.csv` to `/IRRemote/remotes.csv` on the Cardputer's microSD card.

## Controls

- `,` / `.`: previous / next item.
- `Enter`: open a library item or send the selected command.
- `Del`: go back.
- Type letters in the brand list to filter; `*` clears the filter.
- In the power scanner, `.` sends the next candidate, `,` sends the previous candidate, `Enter` saves the currently displayed candidate as a match, and `Del` exits.
- In TX settings, `,` / `.` selects external GPIO 2 or internal GPIO 44; `Enter` saves.

## Build and M5Launcher install

The included PlatformIO project builds an ESP32-S3 application image. The binary must match the partition layout selected in the M5Launcher configuration on the device. M5Launcher supports installing `.bin` app images from its SD manager, but a partition-table mismatch can prevent booting or overwrite the wrong slot. Do not install an image until its target partition is confirmed.

Build command:

```sh
pio run -e cardputer-adv
```

Expected application binary:

```text
.pio/build/cardputer-adv/firmware.bin
```

The GitHub Actions workflow in `.github/workflows/build.yml` downloads the public IRDB, generates the SD-card CSV, builds the firmware, and packages both into `IR-Pocket-Remote-ADV-release.zip`. It can publish that package as a workflow artifact when this source project is hosted on GitHub and the workflow is run there.

## Verification status

This source has been updated to enable the receiver, add the receive monitor, and add manual-confirmation power scanning. It has **not** been compiled or hardware-tested in this session: this environment has no PlatformIO/ESP32 toolchain and cannot reach package servers. No verified `.bin` is included. Treat this as source awaiting a real firmware build and hardware test, not as a tested firmware release.

## UI preview

`../CardputerIRRemote-UI-from-source-240x135.png` is a source-derived 240x135
render of the POWER SCANNER screen, using the drawing coordinates and labels
in `src/main.cpp`. It is not a hardware capture; font metrics are approximated.
