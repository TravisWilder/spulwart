[Overview](../../README.md) · [Guide](guide.md) · [Features](features.md) · **Technical overview** · [Deutsch](../de/architecture.md)

# Technical overview

What is inside the firmware image, which libraries it uses and how the source code is organized. As of version 0.46.9; sizes are rounded and shift a little with every version.

Source code, tests and documentation were created with the help of artificial intelligence (AI).

**Contents**

- [At a glance](#at-a-glance)
- [The firmware image](#the-firmware-image)
- [Libraries](#libraries)
- [Source code](#source-code)
- [At runtime](#at-runtime)
- [Data on the device](#data-on-the-device)
- [Network connections](#network-connections)
- [Security](#security)
- [Web app](#web-app)
- [Build and tests](#build-and-tests)

## At a glance

| Topic | Choice |
|---|---|
| Hardware | WT32-SC01 Plus: ESP32-S3 with two cores at 240 MHz, 16 MB flash, 2 MB PSRAM |
| Base | ESP-IDF 6.1.1 with FreeRTOS, no Arduino |
| Languages | C++ (gnu++26, without exceptions and RTTI), C for the hardware layer, JavaScript for the web app |
| Compiler | GCC 15.2, optimized for speed (`-O2`) |
| Touch interface | LVGL 9 |
| Web interface | Svelte 5, one single file inside the firmware, plus the font Inter for systems without Apple's |
| Image size | about 2.7 MB, 40 percent of the partition is still free |

## The firmware image

### Files and flash layout

`docker/run.sh build` creates four files. The first installation over USB writes all of them, an update only writes `spulwart.bin`.

| File in `firmware/build/` | Address | Content |
|---|---|---|
| `bootloader/bootloader.bin` | `0x0` | Second-stage bootloader of ESP-IDF, with rollback |
| `partition_table/partition-table.bin` | `0x8000` | Partition table from `firmware/partitions.csv` |
| `ota_data_initial.bin` | `0x19000` | Marks which of the two firmware partitions starts |
| `spulwart.bin` | `0x20000` | The application, including the web app |

The 16 MB of flash are divided like this:

| Partition | Address | Size | Content |
|---|---|---|---|
| `nvs` | `0x9000` | 64 KB | Settings (key-value store) |
| `otadata` | `0x19000` | 8 KB | Active firmware partition |
| `phy_init` | `0x1b000` | 4 KB | Reserved for Wi-Fi calibration data |
| `ota_0` | `0x20000` | 4.5 MB | Firmware, first slot |
| `ota_1` | `0x4a0000` | 4.5 MB | Firmware, second slot |
| `storage` | `0x920000` | 6.9 MB | Inventory, history per spool and of the humidity (LittleFS) |

### What takes up the space

| Part of `spulwart.bin` | Size | Share |
|---|---|---|
| Spulwart's own code | 712 KB | 28 % |
| LVGL with fonts and display connection | 419 KB | 16 % |
| Wi-Fi (precompiled by Espressif) and WPA | 342 KB | 13 % |
| Encryption and certificates (Mbed TLS) | 208 KB | 8 % |
| FreeRTOS, drivers and system start | 194 KB | 7 % |
| Embedded files: web app with its font, license texts, API description, icon | 259 KB | 9 % |
| Text constants of all parts, merged by the linker | 146 KB | 5 % |
| File systems, settings store, flash and SD card | 128 KB | 5 % |
| TCP/IP and mDNS | 125 KB | 5 % |
| MQTT and HTTP | 60 KB | 2 % |
| C and C++ runtime | 42 KB | 2 % |

`docker/run.sh size` shows the current numbers.

### Update and way back

- **Two slots:** an update always goes into the slot that is not running. The running firmware is never overwritten.
- **On trial:** the new firmware counts as good once it has joined the Wi-Fi or its setup network is running. If that does not happen within 120 seconds, the device restarts and the bootloader returns to the old version.
- **Reproducible:** the image contains no build time. The same source and the same container give the same file.

## Libraries

The complete list with all license texts is in [THIRD-PARTY.txt](../../THIRD-PARTY.txt). It is created from what the linker really put into the image, and the device shows it at `/licenses`.

### In the firmware

| Library | Version | Used for | License |
|---|---|---|---|
| [ESP-IDF](https://github.com/espressif/esp-idf) | 6.1.1 | Operating system, drivers, Wi-Fi, web server, updates | Apache-2.0 |
| [LVGL](https://lvgl.io) | 9.6.1 | Touch interface, QR codes | MIT |
| [esp_lvgl_port](https://components.espressif.com/components/espressif/esp_lvgl_port) | 2.9.3 | Connects LVGL to display and touch | Apache-2.0 |
| [esp_lcd_st7796](https://components.espressif.com/components/espressif/esp_lcd_st7796) | 1.5.0 | Display driver | Apache-2.0 |
| [esp_lcd_touch_ft5x06](https://components.espressif.com/components/espressif/esp_lcd_touch_ft5x06) | 1.1.1 | Touch driver | Apache-2.0 |
| [mqtt](https://components.espressif.com/components/espressif/mqtt) | 1.2.0 | Printer and Home Assistant | Apache-2.0 |
| [mdns](https://components.espressif.com/components/espressif/mdns) | 1.16.1 | Name `spulwart.local` | Apache-2.0 |
| [ArduinoJson](https://arduinojson.org) | 7.4.3 | Read and write JSON | MIT |
| [littlefs](https://components.espressif.com/components/joltwallet/littlefs) | 1.23.4 | File system for the inventory | MIT, BSD-3-Clause |

ESP-IDF brings further projects along. Spulwart mainly uses these:

- **FreeRTOS:** tasks, queues and timers
- **lwIP:** TCP/IP, IPv4 only
- **Mbed TLS with PSA Crypto:** TLS 1.2, signatures, hashes, AES
- **esp_http_server, esp_https_server and esp_http_client:** web interface, smart plug, shelf light, update source
- **NVS and FatFs:** settings and SD card

Fixed versions are in `firmware/dependencies.lock` and `webapp/package-lock.json`.

### In the web app

| Package | Version | Used for | In the image |
|---|---|---|---|
| [Svelte](https://svelte.dev) | 5.63.0 | User interface | yes |
| [Vite](https://vite.dev) | 8.4.5 | Build | no |
| [vite-plugin-svelte](https://github.com/sveltejs/vite-plugin-svelte) | 7.3.3 | Svelte in Vite | no |
| [vite-plugin-singlefile](https://github.com/richardtallent/vite-plugin-singlefile) | 2.3.4 | Everything in one HTML file | no |
| [svelte-check](https://github.com/sveltejs/language-tools) | 4.8.1 | Checks the source | no |
| [TypeScript](https://www.typescriptlang.org) | 5.9.3 | Needed by svelte-check | no |

Charts, tables, routing and translation work without further packages.

The font is [Inter](https://github.com/rsms/inter) 4.1, reduced to 28 KB by `tools/gen_webfont.sh`. Apple devices keep their system font and do not load it.

### Written for Spulwart

There is no library behind these parts:

- **NFC:** driver for the PN532, reading and writing NDEF, OpenSpool, OpenPrintTag
- **Scale:** driver for the HX711, filter and calibration
- **Print files:** FTPS client, ZIP directory, consumption per layer from the G-code. Unpacking is done by a function in the chip's ROM
- **Printer:** interpretation of the reports, commands and signatures on top of the MQTT library
- **Smart plug and shelf light:** the interfaces of Shelly and WLED
- **Wi-Fi over USB:** the open protocol [Improv](https://www.improv-wifi.com/serial/)
- **Labels:** QR codes according to ISO/IEC 18004 in the browser. For printing through Home Assistant, `core/label` calculates the whole label

## Source code

### Folders

```text
firmware/
  main/                application: services, touch interface, web API
    fonts/             additional characters and large digits for LVGL
    web/               files that are embedded in the image
  components/
    core/              logic without hardware access, runs on the PC too
    board/             display, touch, SD card, all pin numbers
    hx711/             driver for the scale
  partitions.csv       flash layout
  sdkconfig.defaults   ESP-IDF settings, with reasons
  version.txt          version number
webapp/
  src/views/           pages, panels and dialogs
  src/lib/             logic, texts, access to the API
  tests/               tests of the logic
installer/             page for installing over USB from the browser (tools/install_page.py)
tests/                 logic (core/), touch interface, scale, smart plug, settings and update on the PC
tools/                 installing, generators, checks, release
docker/run.sh          every build step in a container
docs/                  this documentation
```

### Layers

- **`core`** decides. It is plain C++ and knows neither tasks nor network nor display. Its only library is ArduinoJson. That is why most rules can be tested on the PC.
- **`main`** connects. Each service has its own file, its own task if it needs one, and uses the rules from `core`.
- **`board` and `hx711`** talk to the hardware. Pin numbers are only in `board.h`.

Often there are files with the same name in both places: `core/plug.hpp` knows the requests and when switching off is allowed, `main/plug.cpp` sends them.

### Services in `firmware/main/`

| Files | Task |
|---|---|
| `main` | Start sequence, confirms a new firmware |
| `state` | Shared state: one writer per section, everyone else gets copies |
| `settings`, `backup` | Settings in NVS, encrypted backup, export and import |
| `net`, `https` | Wi-Fi, setup network, name, time, own certificate |
| `improv` | Wi-Fi over USB from the install page. Runs only while no network is stored |
| `printer` | Connection to up to three printers, commands |
| `ams`, `staging`, `slotset`, `bambu`, `cali` | Assign spools to slots, detect loading and removing, set slots, Bambu spools, K values |
| `usage`, `printjob`, `ftps` | Consumption: follow the print and refills from another spool, find the print file and read it |
| `autodry` | Automatic drying: record the humidity, dry the damp AMS units once approved or on a schedule, switching smart plugs for it. Runs in the `printer` task |
| `care` | Drying per spool: detects when an AMS has heated long enough and counts the time in dry air |
| `inventory` | Spools and locations in memory and on flash |
| `history` | History per spool: collects the entries of all modules in PSRAM, the `store` task writes them |
| `nfc`, `scale` | Reader and scale. `core/weigh` decides whether a weight fits the spool, `core/health` detects faults of reader and scale |
| `spooltypes` | Your own spool types and known empty weights |
| `plug`, `light`, `ha`, `labels` | Smart plug, shelf light, Home Assistant, labels to Home Assistant |
| `ui`, `i18n` | Touch interface and its texts |
| `web`, `web_*`, `apikeys` | Web server, one file per area of the API, access keys |
| `ota`, `updater` | Write firmware, update from the releases or an own source |
| `events`, `weblog`, `diag`, `crash` | Event list, console log kept in PSRAM (64 KB) for the web app, memory and CPU measurement, crash report that survives the restart |
| `safemode` | Counts quick crashes across restarts, then starts only what is essential, or the other version |

### Example: loading a spool

1. `nfc` reads the tag and puts it into the shared state, `inventory` finds the spool.
2. `staging` remembers it as the spool in your hand.
3. `printer` receives a report in which a slot is newly occupied.
4. `staging` recognizes the slot and has `ams` save the assignment.
5. `slotset` sends material, color, temperatures and profile to the printer. The next report shows whether it accepted them.

## At runtime

### Tasks

The touch interface, reader and scale run on core 1, Wi-Fi and most network services on core 0. This keeps the display responsive during transfers.

| Task | Core | Priority | Stack | Purpose |
|---|---|---|---|---|
| LVGL | 1 | 4 | 12 KB | Touch interface |
| `nfc` | 1 | 4 | 6 KB, PSRAM | Reader |
| `scale` | 1 | 4 | 8 KB, PSRAM | Scale, 10 values per second |
| `store` | 1 | 2 | 4 KB | Write the inventory and the history to flash |
| `usage` | 1 | 1 | 8 KB, PSRAM | Print files, one task per printer |
| `printer` | 0 | 5 | 6 KB | Connection, one task per printer |
| MQTT | any | 5 | 10 KB | Receive reports, one task per printer |
| `prn_write` | any | 4 | 12 KB, PSRAM | Sign and send commands |
| Web server | 0 | 5 | 10 KB | Web app and API |
| `ha` | 0 | 3 | 6 KB | Home Assistant, only if a broker is entered, plus its own MQTT task |
| `plug` | 0 | 2 | 6 KB, PSRAM | Smart plugs, only if one is set up |
| `light` | 0 | 3 | 6 KB, PSRAM | Shelf light, only when used |
| `labels` | any | 3 | 10 KB, PSRAM | Labels to Home Assistant, from the first label on |
| `improv` | any | 3 | 5 KB | Wi-Fi over USB, only until a network is stored |
| `care` | 0 | 1 | 6 KB, PSRAM | Drying per spool, one look per minute |
| `backup` | 0 | 2 | 6 KB | SD card, only if one is inserted |
| `ota`, `updater` | 0, the search any | 4, while connecting 0 | 8 KB | Only during an update or the daily search for one |

ESP-IDF adds its own tasks for Wi-Fi, TCP/IP and timers.

### Memory

- **Internal RAM is scarce:** Wi-Fi, TLS, the display buffers and all stacks that need flash access live there. Measured on a device with one printer, about 150 KB are free in operation, and never less than 80 KB under load and at startup.
- **PSRAM takes the rest:** inventory, JSON documents, LVGL objects, print files, buffers for TLS and the fixed helper objects of the interface (`psram.hpp`).
- **Tasks with a stack in PSRAM never access the flash,** because PSRAM cannot be reached while the flash is being written.
- **Processor:** when idle, both cores are more than 90 percent free.
- **Watchdog:** if a core does not get to rest for 5 seconds, the device restarts. Long flash work and long calculations therefore take regular breaks (`breathe.hpp`).

## Data on the device

| Place | Content | Format |
|---|---|---|
| NVS, area `cfg` | Settings, credentials, certificates | Key and value |
| NVS, area `sess` | Sign-ins, access keys, HTTPS certificate; not part of any backup | Key and value |
| NVS, areas `ams`, `usage`, `scale` | Assignment of the slots, running print, calibration | Key and value |
| `/data/spools.jsonl` | Inventory, last complete state | JSON Lines |
| `/data/spools.log` | Changes since then | JSON Lines |
| `/data/hist/` | History, one file per spool, at most 4 KB; not part of any backup | Binary |
| `/data/web_*.json` | Saved views, slicer profiles and spool types of the web app | JSON |
| SD card, `spulwart/config.bak` | Backup of the settings, encrypted | JSON |
| SD card, `spulwart/inventory.jsonl` | Backup of the inventory, readable | JSON Lines |

Every change to the inventory first adds one line to the log. After 200 lines Spulwart writes a new complete state and empties the log. If the power fails in between, the last state and the log are still there. Up to 1000 spools and 100 locations are possible.

## Network connections

| Connection | Direction | Protocol | Protection |
|---|---|---|---|
| Printer, reports and commands | to the printer | MQTT, port 8883 | TLS, access code |
| Printer, print files | to the printer | FTPS, port 990 | TLS, access code |
| Web app and API | to Spulwart | HTTP, port 80 | Password or access key, HTTPS on port 443 if you turn it on |
| Smart plug (Shelly) | to the plug | HTTP | Password of the plug, no encryption |
| Shelf light (WLED) | to the light | HTTP | none |
| Home Assistant | to the broker | MQTT, port 1883 by default | User and password, no encryption |
| Labels | to Home Assistant | HTTP or HTTPS, webhook | secret ID in the address, with HTTPS encrypted without checking the certificate |
| Name `spulwart.local` | on the local network | mDNS | none |
| Time | to `pool.ntp.org` | SNTP | none |
| Update | to the project's releases on GitHub, or to the address you enter | HTTPS | TLS and signature |

Only the time and the update lead to the internet: once a day the device asks for the newest version (you can turn that off) and loads it when you say so. It sends nothing about itself. There is no telemetry.

## Security

- **Password:** stored only as a salted hash (SHA-256, 10,000 rounds). Wrong attempts lead to growing waiting times, counted per sender.
- **First setup:** without a password the web app is only open through the setup network, whose password is on the display. If Wi-Fi came over USB, it asks for the code on the display in the home network until a password is set.
- **Sign-ins and access keys:** the device only stores the hash. The cookie cannot be read by scripts and is not sent along from other pages.
- **Requests that change something** need an extra header. Another web page cannot trigger them in your browser.
- **Access keys** may only use the paths listed in `core/access.cpp`. Everything not listed is blocked.
- **Printer certificate:** remembered on the first connection. If it changes, Spulwart does not connect until you confirm it.
- **Signed commands:** RSA with SHA-256, with the certificate and key you enter yourself. Spulwart does not include any. If the printer does not know the certificate yet after it was switched on, Spulwart sends it again and repeats the command.
- **Backup:** AES-256-GCM. On the SD card the key comes from values of the chip, for the export from your password (PBKDF2, 100,000 rounds).
- **Update over the network:** the device only installs what is signed (ECDSA P-256) and newer than the running version: releases with the project's key, whose public part is built in, an own source with your key. The log under Settings may name network addresses. Whoever may open the web app may read it, an access key never.

> [!NOTE]
> The flash is not encrypted, and Secure Boot is off. Anyone who has the device in their hands can read out Wi-Fi password, access code and stored keys. Before you pass the device on, use **Erase setup** on the display: it erases the whole settings area of the flash, including earlier values. Versions before 0.35.4 only marked them as deleted. The inventory and the web app's saved views and profiles stay. To erase those and the firmware too, use USB:
>
> ```bash
> .cache/venv/bin/esptool.py --chip esp32s3 --port /dev/ttyACM0 erase_flash
> ```

## Web app

- **One file:** Vite packs script and styles into a single HTML file of about 587 KB. Compressed it takes 187 KB in the image, and the device delivers it that way.
- **Nothing from outside:** no fonts, scripts or images from other servers; the web app's font comes from the device, too.
- **Current values:** the page asks for them regularly, every 1 to 5 seconds depending on the page, and pauses while it is hidden. There are no WebSockets.
- **API:** JSON under `/api/`. The part that is open to your own programs is described as OpenAPI 3.1; you can download it from the device at `/api/openapi.json`.
- **Spool list in parts:** `/api/spools?offset=0&limit=20` returns one page, `?since=<generation>` only the changes since an earlier answer. The browser loads the inventory once and after that only single spools; the device never copies the whole list.

## Build and tests

All build steps run in containers, so nothing but Docker has to be installed.

| Step | Tool |
|---|---|
| Firmware | Container `espressif/idf:v6.1.1` with CMake, Ninja and ccache |
| Web app | Container `node:22-alpine` |
| Browser tests | Container with Playwright and Chromium |

`tests/all.sh` runs everything in parallel:

| Test | What it checks |
|---|---|
| `core` | Logic on the PC, with checks for memory errors (AddressSanitizer, UBSan) |
| `display` | The real `ui.cpp` with LVGL on the PC: plays through operations and saves pictures |
| `scale` | The real `scale.cpp` with a simulated load cell |
| `plug` | The real `plug.cpp` against simulated Shelly plugs |
| `ha` | The real `ha.cpp` against a simulated broker |
| `labels` | The real `labels.cpp` against a simulated Home Assistant |
| `slots` | The real `ams.cpp`, `care.cpp`, `slotset.cpp` and `staging.cpp` with a simulated printer: how long a spool stays assigned, also over a restart |
| `settings` | The real `settings.cpp`: after erasing the setup, no password or key is left in the flash |
| `ota` | The real `ota.cpp` with a simulated flash: the image arrives byte for byte, the progress moves steadily |
| `web` | Build, `svelte-check` and tests of the web app's logic |
| `flows` | Workflows in the browser against a simulated device |
| `firmware` | Build without compiler warnings |
| `licenses` | License list matches the image |
| `release` | Signature of updates and checks before publishing |

The tests on the PC compile only what has changed, the logic once for all of them (`tests/host.sh`). `tests/run.sh test_night` runs single tests of the logic; a new test registers itself with `TEST(name)`.
| `start_order` | Services start in the right order |

To add something of your own:

- **A new source file** must be entered in the `CMakeLists.txt` of its folder.
- **Texts** always need German and English: `tools/add_fw_texts.py` for the display, `tools/add_texts.py` for the web app.
- **A path for access keys** belongs in `core/access.cpp` and `tools/gen_openapi.py`; a test compares the two.
- **A new library** needs `docker/run.sh licenses`, otherwise the `licenses` test fails.
