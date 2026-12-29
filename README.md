**English** · [Deutsch](README.de.md)

# Spulwart

Spulwart keeps the books on your filament: a small display with an NFC reader and a scale that sits next to your 3D printer. It knows which spool is in which AMS slot, how much is left on it, and where it belongs when you take it out.

![Spulwart's display: the printer is printing, 64 percent, layer 212 of 331, done at 18:45. Below it two AMS units with the material and remaining weight of each spool.](docs/en/img/d-printing.png)

- **[Guide](docs/en/guide.md):** wiring, installing, setup and daily use
- **[Flow after scanning](docs/en/scan-flow.md):** every card on the display, every input and where it leads
- **[All features](docs/en/features.md):** the full list, and what has been tested on the device so far
- **[Empty spools](docs/en/empty-spools.md):** empty weights with pictures to recognize them
- **[Technical overview](docs/en/architecture.md):** what is in the image, which libraries are used, how the source is organized

## How it works

| 1. Hold the spool to the reader | 2. Put it in the AMS |
|---|---|
| ![Card of a scanned spool: PLA Silk, 640 grams left, shelf, place 5.](docs/en/img/d-scanned.png) | ![Card of slot A4: spool 7 assigned, slot set at the printer.](docs/en/img/d-loaded.png) |
| The display shows material, color, what is left, and its place on the shelf. | Spulwart notices the slot and sets material, color and temperature on the printer. |
| **3. Print** | **4. Take it out and weigh it** |
| ![Card of the running print with remaining time, Pause, Stop and Off after print.](docs/en/img/d-job.png) | ![Card of a spool taken out: weight of 1041 grams saved, remaining filament recalculated.](docs/en/img/d-weighed.png) |
| Consumption comes from the print file and is deducted from each spool separately. | Just put it on the scale. The display then tells you where it goes. |

## The same in your browser

On your computer or phone you can watch the printer, edit spools and search the inventory. There is no app to install and no account: the page comes from the device itself.

![Status page in the browser: running print with progress, smart plug and two AMS units with remaining weights.](docs/en/img/w-status.png)

| Status | Inventory | Spool |
|---|---|---|
| ![Status page on the phone.](docs/en/img/w-phone-status.png) | ![Inventory on the phone.](docs/en/img/w-phone-inventory.png) | ![Editing a spool on the phone: material, color, weight.](docs/en/img/w-phone-spool.png) |

## What Spulwart does for you

- **[Inventory](docs/en/features.md#inventory):** Every spool with material, brand, color, weight, place, note and history. Search with filters, saved views, a table for Excel.
- **[NFC tags](docs/en/features.md#nfc-tags):** One tag per spool is enough to find it again. Your phone opens the spool's page with the same tag.
- **[Scale](docs/en/features.md#scale):** Put the spool on, read what is left. For a full spool, Spulwart works out the empty weight itself.
- **[Storage locations](docs/en/features.md#storage-locations):** Shelves with levels and numbered places, boxes without numbers. When you put a spool away, you get a suggestion.
- **[Printer and AMS](docs/en/features.md#printer-and-ams):** Progress, remaining time, AMS temperature and humidity, printer messages with a QR code to the explanation.
- **[Drying](docs/en/guide.md#automatic-drying):** Spulwart watches the humidity in every AMS and dries what is too damp, after your approval or on a schedule.
- **[Smart plug](docs/en/features.md#smart-plug):** Switch the printer on through a Shelly plug, and off by itself after the print once the nozzle is cold.
- **[Integration](docs/en/features.md#integration):** Home Assistant over MQTT, access keys for your own programs, the interface described as OpenAPI.
- **[Backup and update](docs/en/features.md#backup-and-update):** Settings and inventory are saved to the SD card automatically. The device tells you about new firmware and installs it only when you click.

## What you need

A ready-made display module, two small boards and a load cell. Reader and scale are optional: inventory, printer and consumption work without them. [How to wire it](docs/en/guide.md#1-wiring)

| Part | What for |
|---|---|
| WT32-SC01 Plus | Touch display (3.5 inch, 480 × 320) and ESP32-S3, 16 MB flash, 2 MB PSRAM |
| PN532 | NFC reader for the tags of spools and storage locations |
| HX711 with load cell | Scale |
| NFC tags NTAG213, 215 or 216 | one per spool, up to three are possible |
| microSD card (optional) | automatic backup |
| Bambu Lab printer with AMS | tested with the H2C |

## Stays in your own network

Spulwart talks to the printer directly, not to a cloud. The device only goes online for the time of day and for new firmware: once a day it asks GitHub, which you can turn off. If you use the pictures of empty spools, your browser loads them from GitHub, too.

## Where things stand

Spulwart is in daily use with a Bambu Lab H2C. Some features are finished and tested on a PC but not yet on the device, for example several printers, the rack light and Home Assistant. The [list of all features](docs/en/features.md) says so wherever it applies.

## Build

Only needed if you want to change something: ready-made firmware is on the [releases page](https://github.com/TravisWilder/spulwart/releases). To build it yourself, you need Docker (arm64 or amd64).

```bash
docker/run.sh build
```

The result is `firmware/build/spulwart.bin`. The first run downloads the image `espressif/idf:v6.1.1` (about 13 GB) and the libraries.

## Install

- **First time, over USB:** in the browser on the [install page](https://traviswilder.github.io/spulwart/) _(not yet tested on the device)_ or on the command line, see [step 2 of the guide](docs/en/guide.md#2-install-the-firmware).
- **After that,** in the browser under Settings → Update: the device fetches the new version itself, or you upload a file, the `.bin` from the [releases page](https://github.com/TravisWilder/spulwart/releases) or your own `firmware/build/spulwart.bin`. From the command line: `tools/upload_ota.sh <file>`.

## Test

```bash
tests/all.sh
```

This builds and checks everything in parallel: core logic and display on the PC, the web app, the smart plug code against simulated Shelly plugs, and browser workflows against a simulated device API.

## Folders

| Path | Content |
|---|---|
| `docs/` | Guide, list of features, empty spools and technical overview in English and German, with pictures |
| `firmware/main/` | Application: network, printer, AMS, NFC, scale, consumption, web API, display |
| `firmware/components/core/` | Logic without hardware access, also runs in the tests |
| `firmware/components/board/` | Hardware layer, all pin numbers |
| `webapp/` | Web interface (Svelte), embedded in the firmware |
| `installer/` | Page for installing over USB from the browser |
| `tests/` | Tests |
| `tools/` | Installing, fonts, texts, checks |
| `.cache/` | Build cache (do not commit) |

More about modules, tasks, memory and libraries is in the [technical overview](docs/en/architecture.md).

## Credits

**[SpoolEase](https://www.spoolease.io/)** ([source on GitHub](https://github.com/yanshay/SpoolEase)) is the model for Spulwart. The idea of a display with NFC reader and scale for the AMS comes from there, and so does the hardware: display module, reader and scale are wired like the SpoolEase Duo. Its [build guide for the Duo](https://www.spoolease.io/docs/build-setup/duo-build) shows how to assemble the parts. Many thanks to everyone who works on it! Spulwart's software is written from scratch and contains no code from SpoolEase. If you come from SpoolEase, you can [bring your inventory along](docs/en/guide.md#import-from-spoolease).

Spulwart understands the printer thanks to projects that describe its protocol publicly. Only facts were taken from them, no code:

- **[Open Bamboo Networking](https://github.com/ClusterM/open-bamboo-networking):** how signed commands to the printer are structured
- **[OpenBambuAPI](https://github.com/Doridian/OpenBambuAPI):** the printer's messages and commands
- **[ha-bambulab](https://github.com/greghesp/ha-bambulab)** and **[bambino](https://github.com/vena/bambino):** details of the H2 printers, the AMS and drying
- **[RFID-Tag-Guide](https://github.com/Bambu-Research-Group/RFID-Tag-Guide):** layout of the tags on Bambu spools
- **[OpenPrintTag](https://github.com/OpenPrintTag/openprinttag-specification):** the open tag format by Prusa Research
- **[Improv Wi-Fi](https://www.improv-wifi.com/serial/):** the open protocol with which the install page enters Wi-Fi over USB
- **[hass-niimbot](https://github.com/eigger/hass-niimbot):** how Home Assistant prints labels on the Niimbot B1

Ideas for weighing and for drying per spool come from **[SpoolmanScale](https://github.com/Niko11111/SpoolmanScale)**: asking when a weight does not fit, undo, the bag weight, the traffic light for drying, the second tag, viewing a tag and labels. Only the ideas, no code or texts.

## Made with the help of AI

Source code, tests and documentation of Spulwart were created with the help of artificial intelligence (AI). The [list of all features](docs/en/features.md) says what has not yet been tested on the real device.

## License

The source is available, but not free for every purpose: Spulwart is licensed under the [PolyForm Noncommercial License 1.0.0](LICENSE). You may use, change and share it for noncommercial purposes, but not sell it. The built-in libraries and fonts keep their own licenses, see [THIRD-PARTY.txt](THIRD-PARTY.txt); the device shows them at `/licenses`. After adding a library, run `docker/run.sh licenses` to update the list.

## At your own risk

- **No warranty.** Printers and AMS units heat up. Do not leave printing or drying unattended, even though Spulwart can control both remotely and switch the smart plug.
- **A private project,** not a product of Bambu Lab, Shelly or SpoolEase. These names belong to their owners and are only used here to say what Spulwart works with.
- **Write access with a certificate and reading Bambu tags** are not approved by Bambu Lab; both may violate its terms of use. Spulwart does not include any keys for them. The way Bambu Lab provides is the printer's Developer Mode, which needs no certificate. Please do not include keys in bug reports or contributions.

All pictures show made-up data.
