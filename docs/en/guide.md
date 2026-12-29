[Overview](../../README.md) · **Guide** · [Features](features.md) · [Technical overview](architecture.md) · [Deutsch](../de/guide.md)

# Guide

From the parts to the first spool on the scale. If the device is already built, start at [step 3](#3-connect-to-wi-fi); if it is already running, at [step 8](#8-day-to-day).

**Contents**

- [1 Wiring](#1-wiring)
- [2 Install the firmware](#2-install-the-firmware)
- [3 Connect to Wi-Fi](#3-connect-to-wi-fi)
- [4 Connect the printer](#4-connect-the-printer)
- [5 Calibrate the scale](#5-calibrate-the-scale)
- [6 Add storage locations](#6-add-storage-locations)
- [7 Add spools](#7-add-spools)
- [8 Day to day](#8-day-to-day)
- [9 Track consumption](#9-track-consumption)
- [10 Smart plug and other extras](#10-smart-plug-and-other-extras)
- [11 Backup and updates](#11-backup-and-updates)
- [12 Troubleshooting](#12-troubleshooting)

## 1 Wiring

The NFC reader goes to the 8-pin extension connector, the scale to the 7-pin debug connector. Connect by signal name, not by wire color. Unplug the USB cable first.

The wiring is the same as for the SpoolEase Duo. Its [build guide](https://www.spoolease.io/docs/build-setup/duo-build) also shows how to mount the parts in a case; only the wiring and assembly apply here, not the software steps.

![Wiring diagram: PN532 on the 8-pin connector, HX711 on the 7-pin connector of the WT32-SC01 Plus, load cell on the HX711. The tables below give the same information.](img/wiring.svg)

### PN532 NFC reader on the 8-pin connector

| Pin | WT32-SC01 Plus | PN532 |
|---|---|---|
| 1 | 5 V | VCC |
| 2 | GND | GND |
| 3 | GPIO 10 | SS (CS) |
| 4 | GPIO 11 | MOSI |
| 5 | GPIO 12 | MISO |
| 6 | GPIO 13 | SCK |
| 7 | GPIO 14 | IRQ |

The PN532 must be set to SPI. The module has two small switches for this; the position for SPI is printed on the board. Also check that your module accepts 5 V. The signals run at 3.3 V.

### HX711 scale on the 7-pin connector

| Pin | WT32-SC01 Plus | HX711 |
|---|---|---|
| 2 | 3.3 V | VCC |
| 3 | GPIO 43 | SCK |
| 4 | GPIO 44 | DT |
| 7 | GND | GND |

> [!NOTE]
> Pin 1 of the debug connector carries 5 V, pin 2 carries 3.3 V. On the extension connector, pin 2 is GND instead. So the cables of the two connectors cannot be swapped.

### Load cell on the HX711

Red to E+, black to E−, white to A−, green to A+. If the scale shows less instead of more when you put something on it, the calibration in step 5 corrects that.

## 2 Install the firmware

The first time goes over USB, after that over Wi-Fi in the web interface. There are two ways:

- **In the browser:** connect the device by USB, open the [install page](https://traviswilder.github.io/spulwart/) and choose **First installation**. This erases the whole device. You need nothing else but Chrome, Edge or Firefox on a computer. Afterwards you also enter your Wi-Fi there, see [step 3](#3-connect-to-wi-fi). _(not yet tested on the device)_
- **On the command line:** as described below. This way you can also back up the old firmware first. You need a computer with Linux or macOS, Python 3 and this repository (**Code → Download ZIP** or `git clone`). Run all commands in its main folder.

### Get the firmware

Download `spulwart-<version>.zip` from the [releases page](https://github.com/TravisWilder/spulwart/releases) and unpack it in the main folder. This gives you a folder `spulwart-<version>` with everything the device needs.

### Or build it yourself

This needs Docker.

```bash
docker/run.sh build
```

The result is in `firmware/build/`. The first run downloads the development environment (about 13 GB) and takes accordingly long.

### Set up the flashing tool

```bash
python3 -m venv .cache/venv
.cache/venv/bin/pip install "esptool<5"
```

### Back up what is on the device

If the device ran different firmware before, back up the whole memory. It is the only way back later.

```bash
.cache/venv/bin/esptool.py --chip esp32s3 --port /dev/ttyACM0 \
  read_flash 0x0 0x1000000 backup.bin
```

The file also contains your Wi-Fi name and password. Do not pass it on.

### Flash

`spulwart-*/` stands for the unpacked folder. If you built the firmware yourself, use `firmware/build` instead.

```bash
# only check, writes nothing
.cache/venv/bin/python tools/flash_app.py --full spulwart-*/ --dry-run

# write
.cache/venv/bin/python tools/flash_app.py --full spulwart-*/
```

Use `--port` for a different port. The tool verifies every part it writes and restarts the device.

> [!NOTE]
> The first time you flash with `--full`, all settings of the old firmware are lost.

## 3 Connect to Wi-Fi

There are two ways. After installing in the browser, the first one is shorter.

### Over USB, on the install page

_(not yet tested on the device)_

1. When the installation is complete, click **Next**. After a few seconds the page shows the networks nearby.
2. Choose yours, enter the password and click **Connect**. The page sends both to the device over the USB cable only.
3. Click **Visit Device**. Spulwart opens in the browser, and the first thing you do is choose a password for the web interface.

If you skipped this step, click **Install** on the install page again and choose **Connect to Wi-Fi** instead of a new installation. This works as long as no Wi-Fi has been entered.

Until the password is set, the display shows a QR code and a code of eight characters. Only with it can the setup be opened, in case you do not use **Visit Device**. This way nobody else on your network can take over the device.

![Display after connecting over USB: QR code, address and code for the setup.](img/d-finish.png)

### With your phone

1. Scan the QR code on the display with your phone. It joins the Wi-Fi network that Spulwart opens for the setup. Name and password are shown next to it.
2. Open `http://192.168.4.1` in the browser.
3. First choose a password for the web interface (8 to 64 characters).
4. Enter your Wi-Fi and choose the time zone. You can enter the printer right away or later.
5. Tap **Save**. The device restarts and connects.

![Display during setup with QR code, network name and password.](img/d-setup.png)

From now on you reach Spulwart in your own network at `http://spulwart.local`. You can change the name under **Settings → Network**. If the device cannot find your Wi-Fi for 60 seconds, the setup appears again by itself.

Language, brightness and the time until the display turns off are set on the device with the gear icon under **Display**, or in the browser under **Settings → General** in the tabs **Display** and **Language**. If the device is mounted upside down, **Rotate** turns the picture by 180 degrees.

When the display is dark, the first tap only wakes it up and does nothing else.

A card that appears by itself, for example after scanning, also closes by itself: the card of a spool 30 seconds after you took it off the reader. Every touch extends the time. As long as you are choosing something, the card stays open.

![Settings on the display: four tiles for display, scale, network and device, each with its state.](img/d-settings.png)

## 4 Connect the printer

1. Find the serial number, access code and network address in the printer's settings. It is best to give the printer a fixed address in your router.
2. Enter everything under **Settings → Printer → Add printer** and save.
3. The dot next to “Spulwart” turns green, and the **Status** page shows the printer and its AMS.

On the first connection Spulwart remembers the printer's certificate. If it later reports “certificate changed”, first check whether there is a reason, such as a factory reset of the printer. Then use **Re-learn**.

### Write access, if you want it

The access code is enough for reading. For Spulwart to set slots, dry filament and control the print, there are two ways. Under **Settings → Printer → All printers**, the section **Printer write access** tells you what your printer requires.

- **Developer Mode:** the way Bambu Lab provides. On the printer, under **Settings → LAN Only**, turn on LAN Only first and then Developer Mode. Spulwart detects it by itself and needs no certificate. In return you lose Bambu Cloud and the phone app, and protecting your network is up to you. _(not yet tested on the device)_
- **Certificate:** the printer stays connected to the cloud and only accepts signed commands. For this you enter the certificate, the key and, if you like, the revocation list of your own Bambu Studio. Spulwart does not include a key and never shows a stored one again.

> [!WARNING]
> **The certificate is at your own risk:** Bambu Lab has not approved this way. It may violate Bambu Lab's terms of use, and a firmware update of the printer may end it. All reading works without it. Never pass the key on.

Use **Write values back** to check the access. The test writes the existing values of a slot back unchanged.

![Printer settings in the browser with name, address, serial number and access code.](img/w-printer.png)

## 5 Calibrate the scale

Once after assembly. You need a known weight, ideally 500 g or more; a full drink bottle weighed on a kitchen scale will do.

1. Tap the scale reading at the bottom of the display and then **Calibrate**.
2. Empty the scale and tap **Set zero**.
3. Put the weight on, enter it in grams and tap the tick.
4. Take the weight off and put it on again. If the scale shows 0 g and then your weight, tap **Looks right**, otherwise **Again**.

In the browser you can do the same under **Settings → Scale**. If the empty scale does not show 0 later on, **Tare** is enough.

![Calibrating on the display with the Set zero button and a keypad.](img/d-calibrate.png)

## 6 Add storage locations

In the browser under **Storage → New location**. A shelf gets as many places as it has compartments; a box gets 0 places and then has no numbers. New locations are added at the end; under **Storage → Arrange** you arrange them as you like.

With an NFC tag for the location you can put away many spools at once: first hold the location's tag to the reader of the device, then one spool after another. Each gets its own place or the next free one. **Done** ends this, otherwise it ends 60 seconds after the last scan.

**Where does the tag go?** It is scanned at the device, and each location can have only one:

- **The device is next to the shelf:** Stick the tag on the shelf if you can hold it to the reader from there.
- **The shelf is somewhere else:** Keep the tag beside the device, for example as a labeled card, one per location.
- **Only for your phone:** A written tag on the shelf opens the location in the browser when the phone is in your Wi-Fi. You cannot put spools away with it.

**Entering the tag:** Under **Storage**, open the location with the pencil at the top right, hold the tag to the reader, choose **Use scanned tag** and save. For the phone, open the location once more while the tag is on the reader and choose **Write tag**.

It works without a tag, too: scan the spool, tap **Store** on the display and choose the location.

![Card of the storage location Shelf with used and free places.](img/d-location.png)

### Rooms, shelves and levels

Locations can be put into each other. An example with a shelf in the cellar that has room on the left, in the middle and on the right of each level:

1. Create the room: **Storage → New location**, name “Cellar”, kind **Room**.
2. Create the shelf: name “Cellar shelf”, **Is in** “Cellar”, kind **Shelf**. The plus next to a location puts the next one right into it.
3. Create the levels in the shelf, for example “Cellar shelf top”, and the locations in each level: “Cellar shelf top left” and so on.
4. If the locations exist already, open **Storage → Arrange**. Dragging up or down changes the order, right or left changes what a location is in. The arrows do the same. What is in a location comes along.

![Storage page: the room Cellar, in it the shelf with the levels top and bottom, each with left, middle and right.](img/w-shelf.png)

Good to know:

- **Spools** lie only in locations that are not divided up further. Nothing can be put into a location with spools.
- **Names** are unique. The storage page leaves out what the location above says already: “Cellar shelf left” in “Cellar shelf” is shown as “left”. Everywhere else you see the full name.
- **Renaming** changes only this one location. If the shelf is then no longer called what the names in it begin with, those are shown in full again.
- **Columns:** Two to four locations stand in one row by themselves. With the pencil at the location above you set another number.
- **Deleting:** The locations in it move up one step, their spools stay where they are.

## 7 Add spools

### At the device, with a new tag

1. Stick an NFC tag on the spool and hold it to the reader.
2. Tap **New spool**.
3. Choose the material and fill in the rest later in the browser. If the spool is already in the AMS, tap **From an AMS slot** and then its slot: material and color come from there. Wrong tap? **Undo** is at the top of the card right afterwards.
4. Put the spool on the scale. If its empty weight is missing, Spulwart asks whether the spool is new or [already opened](#opened-spools). For a new, full one it works out the empty weight.
5. **Write tag** stores the address and details on the tag. For an empty tag the button is on the card of the spool, otherwise behind **View tag**. After that, your phone also opens the spool's page with it.

After adding it, the display asks for the tag on the other side. If the spool has only one, tap **Done** or just scan the next spool: for an unknown tag Spulwart asks whether it belongs to the same spool or to another one. _(not yet tested on the device)_

![Adding a new spool on the display: choose the material, use an existing spool as a template or take the details from an AMS slot.](img/d-new-spool.png)

### In the browser

**Inventory → New spool**. Only the material is required. Add identical, unused spools as stock in one row and split one off later when you need it. On a shelf with places the stock takes as many places next to each other as it has spools; you enter only the first one. The spool split off keeps the last of them. **Split off** asks first, because the spool exists from then on, even if you cancel its window.

![Window of a spool: filament, weight with calculation and the date of the last drying.](img/w-spool.png)

### Import from SpoolEase

Insert the old SD card and open **Settings → Backup → Import from SpoolEase**. You see a preview first. Spools already imported are skipped, and the files on the card stay as they are.

## 8 Day to day

To look things up: every card on the display, every input and where it leads is under [Flow after scanning](scan-flow.md).

### Loading a spool

1. Hold the spool to the reader.
2. Put it in an empty slot within two minutes. That is all: Spulwart notices the slot and, with write access, also sets it on the printer.

It also works the other way round: tap the slot first, then scan the spool. For an AMS HT whose spool is not fed in, and for external spools, the card of the spool has **Choose slot**. If you replaced another spool that way, **Undo** brings it back for two minutes. Without a tag, choose it with **Choose spool**, or in the browser on the **Status** page: click a slot without a spool, or use the small button at the top right of the spool if the slot has one.

### Taking a spool out

1. Pull it out. Its card appears by itself.
2. Put it on the scale. The weight is saved as soon as it is steady. If it says **Spool 5 is still on the scale**, take that one off first.
3. Tap **Store**. The display suggests a location and then shows the number of the place in large digits.

![Spool 2 stored: shelf, place 4.](img/d-stored.png)

### Opened spools

_(not yet tested on the device)_

Spulwart only knows how much is left on an opened spool once it knows the empty weight. Put the spool on the scale and scan it: the weight is saved, then Spulwart asks **new or already opened**.

- **You have already weighed an empty spool of this brand:** Spulwart suggests its empty weight, one tap is enough.
- **You do not have an empty one yet:** Choose **Later**. As soon as the first spool of the brand is empty and you weigh it with **Spool is empty**, Spulwart offers to enter the empty weight for all the others. In the browser the offer is shown above the inventory.
- **You recognize it in a picture:** The [list of empty spools](empty-spools.md) shows photos with empty weights; if a spool lacks its empty weight, a link in the browser leads there. Under **Settings → Scale → Spool types**, use **Choose a picture** to make a type from it; name and empty weight are filled in. In the spool's window you then pick it with **Choose the spool type by picture**.
- **You want to know right away:** Open the spool in the browser and choose **Estimate with a ruler**. Measure the diameter of rim, filament and core; Spulwart also tells you how far off it may be. It is most accurate with an almost empty spool.

![Window of a spool without an empty weight: four spool types as pictures to tap on, each with name and empty weight.](img/w-types.png)

Estimated values carry the sign “≈”. A weighed empty weight replaces them.

### The weight does not fit

If the spool is heavier than expected, Spulwart does not save but asks:

- **In a bag:** You weighed it together with its bag or box. Spulwart deducts that weight. Enter what your bag with desiccant weighs once in the browser under **Settings → Scale**.
- **Different spool:** The spool on the scale is not the one you scanned. Enter its number or scan its tag.
- **Save anyway:** The weight is right, the old figure was wrong.

If you simply take the spool off, nothing is saved. You also set under **Settings → Scale** from how many grams Spulwart asks.

![Question on the display: the spool is heavier than expected and was not saved.](img/d-heavy.png)

If you notice a mistake only after saving, tap **Undo**; on the card of a spool it is behind **Change** next to the weight. This works until the next weighing, in the browser too.

### Printing labels

_(not yet tested on the device)_

Open a spool in the browser and click **Label**, or **Labels** in the inventory for all spools in the list as shown. Choose paper, size and what should be on it; the preview shows the result. In the print window, set the same paper size, no margins and 100 percent. If an A4 sheet has already been started, enter how many labels are missing.

The QR code contains the spool's address in your network. If you change the name of the device, old labels no longer work.

### Printing labels through Home Assistant

_(not yet tested on the device)_

If you run Home Assistant and a Niimbot B1 label printer, Spulwart prints without a print window, from the display too. Home Assistant needs the integration [hass-niimbot](https://github.com/eigger/hass-niimbot) for that and Bluetooth near the printer, for example through an ESP32 as a Bluetooth proxy. An MQTT broker is not needed.

1. Open **Settings → APIs → Home Assistant** and copy the text of the automation under **Print labels**.
2. Create a new automation in Home Assistant, choose **Edit in YAML** and paste the text. In place of `PRINTER`, enter the device ID of your printer. It is the last part of the address when you open the page of the printer in Home Assistant.
3. Enter the IP address and port of Home Assistant in Spulwart, for example `192.0.2.10:8123`, and save. Spulwart adds the ID of the automation and finds out by itself whether it is http or https.
4. **Send a test** prints a label saying “Spulwart Test”.

The label window then also offers **Label printer through Home Assistant** as paper, with sizes up to 50 mm wide, print density and copies. At most 20 spools go at once. On the display, the small printer symbol next to the X prints, on the card of a spool and after scanning its tag. It uses the size and the details of the last print in the browser.

“Sent” means: Home Assistant has received the label. Spulwart does not learn whether it was printed. If none comes out, look at the **traces** of the automation in Home Assistant. Whoever knows the ID can print; that is why Spulwart no longer shows it once it is saved. With https the connection is encrypted, but the certificate is not checked, because on a home network it rarely matches the IP address.

### The spool is empty

Scan the empty spool, tap **Spool is empty** and put it on the scale. After **Yes, it is empty** it counts as used up, its slot becomes free, and its weight is remembered as the empty weight. That helps with all spools of the same brand: if others still lack it, Spulwart enters it there if you want.

If that was a mistake, scan the spool again or open it by its number and tap **Use again**. _(not yet tested on the device)_

### Opening a spool without a tag

Tap **No.** on the display and enter its number.

![Keypad for the number of the spool.](img/d-number.png)

### Drying filament

1. Tap the line above the AMS slots, where the drop is. In the browser, use the **Dry** button on the **Status** page.
2. The suggested values suit the most sensitive material in the AMS. If there is PLA in it, 50 °C is the maximum, otherwise it would soften.
3. **Start drying**. Once the AMS is heating, you see the time left.

Only the AMS 2 Pro and AMS HT can do this, some models only with their own power adapter. It needs the write access from step 4.

**AMS HT, so that the spool turns:** put it in without feeding the filament. The printer then reports the slot as empty. Assign the spool to it all the same: tap slot HT-A, then scan or choose it. It is shown there as **not fed in**, and Spulwart knows its material and enters the date after drying. The assignment stays until you feed the filament. If you had to pull the filament out for drying first, assign the spool once more afterwards. If you take it out again without feeding it, store it or clear the assignment. _(not yet tested on the device)_

![Drying in AMS-A: 45 °C, 12 hours, at most 50 °C because of PLA.](img/d-drying.png)

> [!WARNING]
> **Safety:** printer and AMS heat up. Do not leave printing or drying unattended, even though you can start and stop both remotely or cut the power with the smart plug. Spulwart does not replace any safety device and comes without warranty.

### Automatic drying

Spulwart can watch the humidity in the AMS units and dry the damp ones. Without a schedule it only heats after you approve.

1. Under **Settings → Printer**, open your printer's tab and switch on the monitoring at **Automatic drying**. The target depends on the material: 30 % for PLA, ABS and ASA, 20 % for everything else. You can change it for each AMS or leave an AMS out.
2. If an AMS is at least 10 percentage points above its target, Spulwart suggests drying it on the display and on the **Status** page: right away when you switch the monitoring on, later only after an hour, so that a briefly opened lid triggers nothing. If the printer was off for at least an hour, three minutes are enough. **Status** names the time at which the suggestion will come.
3. Tap the notice, then **Approve**. Spulwart starts one AMS after another and lets several dry at the same time if the printer reports enough power. The AMS HT always has its own power supply; the printer powers one AMS 2 Pro, and according to Bambu Lab every further one needs its own adapter. If adapters are on a Shelly, [Spulwart switches it as well](#switching-the-power-adapters-of-the-ams).
4. Drying goes in stages, so that no AMS heats longer than needed: a stage takes half as long as manual drying suggests, usually 6 hours instead of 12. Then the AMS cools down for at least two hours, and Spulwart measures. If the target is not reached yet, the next stage follows. If there is not enough power for all of them, it is the next AMS's turn in the meantime. If you stop a drying right after the start, before the AMS gets warm, there is no cooling down, and you can approve it again at once.
5. If the target is not reached after four stages, more heating does not help: replace the desiccant and check the lid.

![Two AMS units are too damp and wait for approval.](img/d-autodry.png)

**During a print** Spulwart only dries AMS units from which that print takes no filament. If a print needs an AMS that Spulwart is drying, Spulwart ends the drying there and continues it after the print. Whether an AMS can heat during a print depends on the printer and its firmware (H2C from 01.02.00.00 according to Bambu Lab); if it cannot, Spulwart waits until the end. _(not yet tested on the device)_

The approval lasts three days. It ends at once if you tap **Stop**, if someone ends the drying early, or if the power fails. In the browser, the **Dry** button at the AMS shows the last seven days.

On the **Status** page in the browser, the color of the humidity tells how an AMS is doing:

| Color | Meaning |
|---|---|
| gray | target reached, or the AMS is not watched |
| orange | above the target, but still below the limit |
| red | from the limit on: as far above the target as you chose for **By itself** in the [schedule](#drying-on-a-schedule), otherwise 10 percentage points |

Point at the value with the mouse to see the target and the limit. The line **Automatic drying** below names the red ones, too. Red alone starts nothing: the suggestion still comes from 10 percentage points above the target on, and the schedule only dries within its time window.

![Three AMS units in the browser: 19 percent in gray, 23 in orange, 27 in red. Below them the lines Automatic drying and Schedule.](img/w-humidity.png)

> [!NOTE]
> Right after heating, the AMS shows very low values. That comes from the warm air and does not mean the filament is dry.

### Drying on a schedule

This dries within a fixed time window, for example from 11 pm to 6 am. You find it under **Settings → Printer** in your printer's tab at **Schedule** once automatic drying is switched on.

1. Choose the beginning and the end. It has to be at least three hours; a stage usually takes six.
2. Decide what dries:
   - **By itself, whatever is clearly too damp:** You choose the days of the week and how far above the target it starts, 15 percentage points by default.
   - **Only what I approved before:** The suggestion appears as usual. Once you approve it, it waits for the time window.
3. If the printer and the AMS HT are powered through a [Shelly plug](#switching-the-printer-on-and-off), Spulwart switches them on for this, and off again after they have cooled down. Whatever was on before or is used for printing stays on. While the printer is off, the last value measured cold counts.

![Schedule in the settings: from 11 pm to 6 am, by itself, Monday to Friday, from 10 percentage points above the target.](img/w-schedule.png)

Good to know:

- **End:** Drying stops when the window is over, even if Spulwart fails, because the printer is given the right duration from the start. If an AMS is still too damp then, it continues in the next window.
- **Approved by you:** With **By itself**, if you approve a drying outside of the window, the first stage starts at once and runs to its end. Further stages wait for the window.
- **Ended early:** If you end a drying or tap **Stop** within the window, nothing more starts by itself until it is over. What you end before does not count: once the AMS has cooled down, after two to six hours, it can start by itself.

> [!WARNING]
> **Safety:** When Spulwart dries by itself, an AMS heats without anyone approving or watching. Only switch this on if you can justify it, for example with a smoke detector and nothing flammable nearby.

### When a spool should be dried again

Once an AMS has heated for at least half as long as manual drying suggests, Spulwart enters **Last dried** for all spools inside. It also counts if you started the drying at the printer or in Bambu Studio. If you dry elsewhere, open the spool in the browser and tap **Dried today**.

The **Statistics** page names the spools whose turn it is again: yellow means soon, red means due. These are the days by default; you can change them there under **Limits in days**:

| Material | yellow | red |
|---|---|---|
| PA, PPA, PVA | 7 | 14 |
| PETG, PC, TPU | 30 | 60 |
| ABS, ASA, PP | 60 | 120 |
| PLA and others | 90 | 180 |

This is a rough guide. How fast filament really gets damp depends on your room. At a location ticked as **Kept dry** and in an AMS with at most 25 % humidity, a day counts only as a quarter. _(not yet tested on the device)_ Spools without an entry get no traffic light. **please dry** says how many there are; a tap on it shows them in the inventory.

### Pausing or cancelling a print

Tap the line with the printer's name. The card of the print job has **Pause** and **Stop**; Stop asks for confirmation. In the browser the same buttons are on the **Status** page. This needs the write access from step 4. After a stop the printer is **idle** again; the cancelled print is listed in the browser under **Status**, **Recent prints**.

## 9 Track consumption

Spulwart reads from the print file how many grams of each filament are needed and deducts them from the spools at the end. For this, the file must be on the printer's SD card or USB stick:

- Turn on the printer setting that stores sent files on the external storage. It then works with cloud prints too; the file sometimes only arrives a few minutes after the start.
- Or choose **Send** in Bambu Studio with “External” as the target, and start the print afterwards.

If Spulwart finds no file, it marks the spools involved with “please weigh”. Put them on the scale once and the numbers are right again. If you cancel a print, the layer reached counts.

### The history of a spool

_(not yet tested on the device)_

Open a spool in the browser and choose **History**. The newest entry is at the top:

- **Consumption:** every print with grams and AMS slot, also if it was cancelled, and every weighing with how far it is off the calculation.
- **Drying:** duration, temperature and the humidity in the AMS before and after. A drying that ended too early or in which the AMS did not get warm enough is listed, too; it does not count as dried.
- **Location:** created, moved, into the AMS and out again. Each stay in the AMS comes with how humid it was there. If it lasts longer than a week, one entry is added every week.

![History of a spool: prints, weighings, drying and changes of location with date and remaining weight.](img/w-history.png)

About the last 100 entries are kept per spool. Recording starts with version 0.46.3, earlier events are missing. The history is only on the device: it is not part of the backup and disappears when you delete the spool.

## 10 Smart plug and other extras

### Switching the printer on and off

If the printer is powered through a Shelly plug, enter the plug's address under **Settings → Printer** in the printer's tab at **Socket (Shelly)**. Switching off only works when nothing is printing, the nozzle is below 50 °C and no AMS is drying. **Off after print** on the card of the print job only applies to that one print. If an AMS is still drying, switching off waits for it; with automatic drying also for the measurement after the last stage (two to six hours).

### Switching the power adapters of the AMS

Every AMS HT has a power adapter of its own, an AMS 2 Pro can have one. If it is on a Shelly, Spulwart switches it on for automatic drying and off again afterwards. You switch it by hand on the **Status** page. It is set up right below the socket of the printer:

1. **AMS HT:** Enter the address of the Shelly at **Socket AMS HT-A (Shelly)**.
2. **AMS 2 Pro:** At its power adapter, check **Has a power adapter of its own** and enter the address. If the adapter is always on, there is nothing to enter: the printer reports by itself whether there is enough power.
3. **Several adapters on one Shelly:** Enter the address at one AMS only. At the others, choose for example **The same as AMS HT-A** under **Which Shelly?**.

A shared Shelly stays on until all AMS on it are done and have cooled down. It cannot be switched off by hand while one of them is drying. If adapters are on the printer's Shelly, there is nothing to enter for them.

### Several printers, external spools

**Settings → Printer** has tabs. **All printers** holds what applies to every printer: write access, filament profiles and Bambu tags. After that, each printer has its own tab with connection, display options, sockets and automatic drying. **Add printer** adds another one.

If you do not use the external spool holders, **Hide external spools** hides them for this printer, in the browser and on the display.

### Home Assistant

Enter the address of your MQTT broker under **Settings → APIs → Home Assistant**. The “Spulwart” device then appears by itself.

### Access for your own programs, HTTPS

You create access keys under **Settings → APIs → API**. Each one is only shown once. HTTPS is switched on under **Settings → General → Web**. Then the browser warns you on the first visit, because the device makes its own certificate.

## 11 Backup and updates

With a microSD card (FAT32) in the device, settings and inventory are saved to it automatically. The settings are encrypted and only fit this device. For another device, or to be safe, export both under **Settings → Backup**; you protect the settings file with a password of your own.

Upload new firmware under **Settings → Update**: the file `spulwart-<version>.bin` from the [releases page](https://github.com/TravisWilder/spulwart/releases), or `firmware/build/spulwart.bin` if you built it yourself. The new version is running after about half a minute. If it does not start properly, the device returns to the old one. A running print is not affected. Both versions are listed in the browser under **Settings → About**, **Technical details**.

Spulwart can also fetch the update itself. Once a day it asks the project's releases on GitHub whether there is a newer version, and says so in the browser and on the display. **Install** under **Settings → Update** then loads it, checks its signature and restarts; nothing is installed by itself, and not during a print. For this the device contacts GitHub, which sees its internet address as with any download. You can turn the daily check off there, or enter a source and key of your own.

If the web interface can no longer be reached, choose **Update** on the [install page](https://traviswilder.github.io/spulwart/) with the device connected by USB. Settings and inventory stay. _(not yet tested on the device)_

## 12 Troubleshooting

| What you see | What helps |
|---|---|
| Printer “not reachable” | Is it on? Is the address still right? If it is in a different network, your router must allow the connection to it. |
| “wrong access code” | Read the code on the printer again and enter it. It changes, for example, when you create a new one on the printer. |
| NFC reader “not found” | Check the cable and power, then the switches on the module (SPI). Spulwart tries again every few seconds. |
| Tag “not writable” | It is write-protected or a different type. NTAG213, 215 and 216 can be written. |
| A note about the reader or the scale at the bottom of the display | Tap it. The card explains what you can check. |
| “Not enough filament” | The print needs more than is left on the spool. If the same filament is in the AMS, the printer switches by itself if “Auto Refill” is on there. Otherwise it pauses when the spool is empty. |
| Scale shows nonsense | Check that the load cell is free and nothing touches it. Then calibrate again. |
| Printer rejects a setting | Repeat the test under **Printer write access**. Without a revocation list, the printer only knows the certificate again after a restart once Bambu Studio has connected. |
| `spulwart.local` does not open | Look up the device's address on your router's page and enter it directly. Some networks do not pass such names on between subnets. |
| “Safe mode” | The device crashed three times shortly after starting and now runs only what is essential, see [Safe mode](#safe-mode). |
| Web interface is slow | Look at the Wi-Fi reception under **Settings → About**. If it is “weak”, the device looks for a stronger access point itself; the button next to it starts that right away. |
| Forgot the password | On the display, tap the gear, **Device**, then **Erase setup**. This deletes Wi-Fi, printer and password, including their backup on the SD card. The inventory stays. |

What happened recently is listed in the browser under **Status → Events**. When a drying starts or ends, the temperature and humidity in the AMS are given, too. At the end it is still warm in there, so the humidity reads lower than after cooling down.

### Safe mode

If the device crashes three times in a row, each time within the first 5 minutes after starting, it starts in safe mode. The display and the browser say so. Only Wi-Fi, web interface, inventory, log and update are running then. Printer connection, smart plugs, automatic drying, scale, NFC reader, Home Assistant, shelf light and SD card are off. An AMS that is drying goes on drying, because the printer controls that. A smart plug stays as it is, even if it was to go off after the print.

1. Read under **Settings → Log** what crashed: the line starts with `crash:`.
2. If you changed a setting recently, take it back. All settings can be changed.
3. Install an update if there is one.
4. Tap **Start normally**, on the display or in the browser. An update, or switching the power off and on, ends safe mode as well.

If the device crashes three times in safe mode too, it starts the other version that is still on the device.
