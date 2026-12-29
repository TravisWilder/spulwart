[Overview](../../README.md) · [Guide](guide.md) · **Features** · [Technical overview](architecture.md) · [Deutsch](../de/features.md)

# All features

As of version 0.46.9. Anything marked _(not yet tested on the device)_ is finished and tested on a PC, but has not yet proven itself on the real device.

**Contents**

- [On the display](#on-the-display)
- [Inventory](#inventory)
- [Statistics](#statistics)
- [NFC tags](#nfc-tags)
- [Scale](#scale)
- [Storage locations](#storage-locations)
- [Printer and AMS](#printer-and-ams)
- [Consumption](#consumption)
- [Smart plug](#smart-plug)
- [Integration](#integration)
- [Access and network](#access-and-network)
- [Backup and update](#backup-and-update)

## On the display

Everything you need with a spool in your hand.

- **Printer view:** Printer, progress, layer, remaining time and the time it will be done. Below that, all AMS units with the material and remaining weight of each spool, temperature and humidity. The slot whose filament is in the extruder has a bright frame.
- **Cards:** A scan or a tap opens the card of a spool, a slot, a storage location or the print job, with just the buttons that make sense right now. **Back** goes one step back, the **X** at the top right closes the card altogether.
- **Card of a spool:** A bar shows what is left; below it are the nozzle temperature, the last drying and the last use. At most one button is blue: what probably comes next. _(not yet tested on the device)_
- **Undo:** A spool added by mistake can be taken back with one tap right afterwards, one that was replaced in its slot within two minutes. _(not yet tested on the device)_
- **A choice stays open:** If another tag comes near the reader while you are choosing, the card only mentions it for a moment. Where it is an answer, it counts as one: a spool for the slot, a shelf for the spool. _(not yet tested on the device)_
- **Left or right:** On printers with two nozzles, **L** and **R** at the slot show which nozzle holds the filament. _(not yet tested on the device)_
- **Will the spool last?** If the print needs more than is left on the spool, a line above the slots says so, together with the same filament that is still in the AMS. _(not yet tested on the device)_
- **Open a spool by its number:** **No.** opens a keypad, for spools without a tag.
- **Sleep:** The display turns off after 1, 5 or 15 minutes or never, with finer steps in the browser. It dims shortly before. A tag, a spool on the scale or a printer error wakes it up.
- **Settings:** One page each for display, scale, network and device. Under **Network** you reconnect the Wi-Fi, under **Device** you start an update. _(not yet tested on the device)_
- **Brightness and rotation:** 20, 50, 80 or 100 percent, any value in the browser. For mounting it upside down, the picture can be rotated by 180 degrees.
- **Language:** English and German, on the device and in the browser.

![Printer view on the display with two AMS units.](img/d-printing.png)

## Inventory

In the browser under **Inventory**.

- **Spools in the printer:** At the top are all AMS units as on the **Status** page, plus the number of each spool. Tap a spool to edit it, the arrows next to it to assign another one.
- **Details per spool:** Material, subtype, brand, up to four colors with name and opacity, nozzle temperature, light transmission (TD value, for example for HueForge), weights, location and place, slicer profile, note.
- **What is left, and why:** The remaining filament follows from the last weighing, the empty weight and the consumption since then. The dialog shows the calculation.
- **Colors:** Pick any color, type a color code or choose from a list: basic colors and the colors of your own spools.
- **Materials as buttons:** Every material stands above the list with its number of spools; one click shows only this one.
- **Search and filters:** Free text or exact conditions: `material:PETG left<200g`, `color:red`, `is:weigh`, `dried>90d`, `no:location`, with a minus in front for “not”.
- **Columns and views:** 22 columns to choose from. **Location** shows where the spool is right now: its AMS slot or its storage location. **Storage location** is also available as a column of its own. Filters and sorting can be saved as a view and are available in every browser.
- **Up to 1000 spools:** That is how many the memory holds; used-up ones count until you delete them.
- **Numbers:** Every spool gets a number of its own. If you like, Spulwart gives out the numbers of deleted spools again, so that they stay short on labels: Settings → General → Spools.
- **Pages:** 20 spools per page, or 50, 100 or all if you like. Search, filters, sorting, labels and the table always cover all pages. The browser fetches only what has changed.
- **Drying per spool:** Spulwart remembers when a spool was last dried. If an AMS heats long enough, it enters this by itself for all spools inside, no matter who started the drying. A traffic light shows, depending on the material, when it is time again. Dry locations and an AMS with little humidity stretch the time; only that is _not yet tested on the device_.
- **Last used:** The last counted print of every spool. `lastused>180d` finds what has been lying around for long.
- **Stock:** Several identical, unused spools share one row. **Split off** turns one of them into a single spool. In a location with places a stock takes one place per spool, next to each other, for example 9–12.
- **Table:** Download the list as shown as a CSV file for Excel and LibreOffice.
- **Always up to date:** What happens on the display or in another browser shows up by itself within a few seconds in **Inventory**, **Storage** and **Statistics**: new spools, weights, tags. _(not yet tested on the device)_
- **Labels:** Print labels with a QR code, number, material, color and more, for one spool or for the whole list as shown. On rolls from 30 × 20 to 62 × 29 mm, in a size of your own or on A4 sheets. The QR code opens the spool in the browser like its NFC tag. _(not yet tested on the device)_
- **Label printer through Home Assistant:** A Niimbot B1 prints the label right away, from the browser or with the printer symbol on the display. [How to set it up](guide.md#printing-labels-through-home-assistant). _(not yet tested on the device)_
- **Price:** Enter what the full spool costs. This gives the value of your stock and the cost of every print. You choose the currency. _(not yet tested on the device)_
- **Duplicate and use up:** Use a spool as a template; mark empty spools as used up and show them again if you want to.
- **History per spool:** Prints with grams, weighings, drying, changes of location and every stay in the AMS with the humidity there, filtered if you like. About the last 100 entries are kept. [What is in it](guide.md#the-history-of-a-spool). _(not yet tested on the device)_
- **Edit where you are:** Clicking a spool opens its window on the **Status**, **Storage** and **Statistics** pages, too. Afterwards you are back where you were.
- **Delete:** In the list and in the window of a spool, after a question. A stock is deleted with all of its spools.
- **Import from SpoolEase:** Reads the inventory from the old SD card or from files, with a preview. Spools already imported are skipped.

![Inventory in the browser: the printer's slots and a list of all spools.](img/w-inventory.png)

![History of a spool: prints, weighings, drying and changes of location with date and remaining weight.](img/w-history.png)

![Labels in the browser: choose size and details, with a preview including the QR code.](img/w-labels.png)

## Statistics

Key figures and charts across all spools.

- **Key figures:** Number of spools, total filament and its value, spools running low and spools that should be weighed or dried. You set the limit for “low” and the days for drying yourself.
- **Charts:** Remaining filament, number of spools or printed amount by material, brand, color, location and more. Up to twelve, each with its own filter. Clicking a bar opens the matching list.

![Statistics with key figures and three bar charts.](img/w-overview.png)

## NFC tags

For NTAG213, 215 and 216. The [flow after scanning](scan-flow.md) shows step by step what happens then.

- **Recognize:** Hold a tag to the reader and the spool's card opens. A spool can have up to three tags, for example one on each side.
- **Unknown tag:** Add a new spool with it (details from the tag, from an AMS slot or just the material) or give it to an existing one. Spools you have added in the last 24 hours are at the top of the list, marked “new”. If Spulwart wrote the tag for a spool that no longer knows it, it offers to link the two again. _(not yet tested on the device)_
- **Second tag:** After linking, the display asks for the tag on the other side. If an unknown tag comes then, it asks whether that one belongs to this spool; it could already be the next one. Can be turned off. _(not yet tested on the device)_
- **Like an existing spool:** A new spool takes over all details of another one, even of one that is used up. Whatever matches the tag or the weight is at the top. _(not yet tested on the device)_
- **View tag:** Shows what is on the tag and how it differs from the saved spool. _(not yet tested on the device)_
- **Write:** Stores the spool's address and its details in the open OpenSpool format. Your phone opens the spool's page with the tag. Tags are never locked.
- **Erase:** Clears the tag and unlinks it from the spool. The display asks first.
- **Tags for storage locations:** At the reader of the device they let you put away several spools in a row; your phone opens the location in the browser. [Where the tag goes](guide.md#6-add-storage-locations)
- **Bambu spools at your own reader:** Reads material, color, weight and ID. You enter the base key this needs yourself; Spulwart does not include it. _(not yet tested on the device)_
- **OpenPrintTag:** Is read if the data is on an NTAG. The PN532 cannot read the original tags (ISO 15693). _(not yet tested on the device)_

![Unknown tag on the display: add a new spool or choose an existing one.](img/d-unknown.png)

## Scale

The reader sits next to the scale: scanning and weighing is one movement.

- **Save automatically:** The weight of the spool you scanned or just took out is saved as soon as it is steady. The tag scanned last always counts, and a weight already saved for one spool is not given to another while the first is still on the scale. Can be turned off.
- **New or already opened?** When you weigh a spool for the first time and its empty weight is missing, Spulwart asks: for a new, full spool it works out the empty weight, for an opened one it takes that of your other spools of the same brand. The weight is already saved by then, and you can answer later. _(not yet tested on the device)_
- **Empty weight of an empty spool:** **Spool is empty** on the display asks first, saves the weight on the scale as the empty weight and marks the spool as used up.
- **Used up, but not empty after all:** If you scan a spool that counts as used up, its card says so, also when you open it by its number. One tap on **Use again** brings it back; before that, Spulwart puts it neither into the AMS nor into storage. _(not yet tested on the device)_
- **Empty weight for the whole brand:** Once you have weighed an empty spool of a brand, Spulwart enters its empty weight, if you want, for all other spools of this brand and size that still lack it. _(not yet tested on the device)_
- **Estimating with a ruler:** Measure three diameters, and Spulwart estimates how much filament is on an opened spool. An estimated value is marked with “≈” until a weighed one replaces it. _(not yet tested on the device)_
- **Your own spool types:** Enter name and empty weight once, then just pick them in the spool dialog. If you like, choose a picture from the list of empty spools: it then stands next to the type and in the spool dialog, so you see which spool is meant, and there you can also choose the type by tapping its picture. Your browser loads the pictures from GitHub, without internet they are simply missing.
- **List of empty spools:** If you do not know an empty weight, a link in the browser leads to [empty weights with pictures](empty-spools.md), in the spool dialog and next to the spool types. New spools are added without a firmware update.
- **Asking when the weight does not fit:** If a spool is heavier than it can be after the last weighing and the prints since, Spulwart does not save but asks: in a bag, a different spool, or save anyway. The same if the spool is evidently not placed properly. You set from how many grams it asks. _(not yet tested on the device)_
- **Undo:** After weighing, the display shows what is left, what was left before and the difference. One tap brings the old weight back; what has been printed since stays deducted. _(not yet tested on the device)_
- **Weighing in a bag:** Enter once what your bag or box with desiccant weighs, then one tap deducts it. _(not yet tested on the device)_
- **Weighing filament without adding the spool:** Put a spool on, choose the empty spool from the list, and the scale shows the filament alone. _(not yet tested on the device)_
- **Tare and calibration:** On the display and in the browser, with a check at the end. Tap the scale reading to see the weight in large digits.
- **Self diagnosis:** If the reader or the scale is missing, the scale keeps cutting out or does not settle, or the zero point is off, the display says so in one line at the bottom, and the browser under **Settings → About**. Both explain what you can check. _(not yet tested on the device)_
- **“Please weigh” list:** Collects spools whose consumption is not known exactly or that came out of the AMS after a print.

![Scale settings in the browser: weight, asking when it does not fit, calibration.](img/w-scale.png)

## Storage locations

In the browser under **Storage**.

- **Locations with and without places:** Shelves with up to 999 numbered places, boxes without numbers, 100 locations at most.
- **Rooms, shelves, levels:** Locations can be put into each other, for example a room with a shelf, its levels, and left, middle and right on each, up to six steps deep. The storage page shows them next to each other as on the real shelf, however wide the window is. [How it works](guide.md#rooms-shelves-and-levels) _(not yet tested on the device)_
- **Your own order:** Move the locations with the mouse, a finger or the arrows, or sort them alphabetically. The display and the selection lists follow it. _(not yet tested on the device)_
- **Suggestion when putting away:** First the spool's own place, otherwise a location that already holds the same material or brand.
- **Location after weighing:** If a spool has no location yet, the display asks for it after weighing. Can be turned off. _(not yet tested on the device)_
- **Not in storage:** Shows which spools came out of the AMS and are not back in their place yet.
- **Kept dry:** Mark a location, for example a sealed box with desiccant. There, a day since the drying counts only as a quarter. _(not yet tested on the device)_
- **Rack light:** An LED strip on the shelf shows in white where a spool is and in green where it belongs. You need a device running the free WLED firmware for this. _(not yet tested on the device)_

![Storage locations in the browser: a room with a shelf with places, a dry box and a crate.](img/w-storage.png)

## Printer and AMS

Tested with the Bambu Lab H2C.

- **Names as on the printer:** The AMS units are AMS-A, AMS-B and so on, their slots A1 to A4, B1 to B4. An AMS HT is AMS HT-A, its only slot HT-A.
- **Status:** State, progress, layer, remaining time and expected end, plus the temperatures of nozzles, bed and chamber as far as the printer reports them.
- **Target temperature:** Whatever is heating shows its actual and its target temperature in the web app, for example “Bed 41 / 55°”.
- **Spools at a glance:** In the browser a ring around every spool in the AMS shows how full it is; it turns yellow when the spool is running low. In the middle is how much is left, below it are material and color name. Clicking the spool opens it for editing; the small button at its top right assigns another one to the slot. _(not yet tested on the device)_
- **Loading without tapping:** Scan the spool, put it in: Spulwart notices the newly filled slot and assigns the spool to it.
- **Assigning a spool by hand:** On the display or in the browser. Matching material and similar colors are at the top; on the display the spool last used here comes first, then newly added ones.
- **Taking out:** The spool's card appears by itself, with weighing and putting away. If you put the spool straight back in, everything stays as it was.
- **Setting the slot on the printer:** Material, color, temperatures and profile are sent to the printer when you assign a spool, and also when you edit a loaded one. If the slot already has the same material, its more specific profile stays, while the name follows the spool. If the slot is printing, this happens afterwards. Needs [write access](guide.md#write-access-if-you-want-it).
- **Write access:** With the printer in Developer Mode there is nothing else to do; Spulwart detects it by itself. _(not yet tested on the device)_ Otherwise with the certificate from your own Bambu Studio.
- **Slicer profile:** For each spool a generic one such as "Generic PLA", one seen on the printer, or your own from Bambu Studio.
- **K value:** Chosen per spool, nozzle and extruder from the printer's table. _(not yet tested on the device)_
- **Bambu spools in the AMS:** The AMS reads their tag; Spulwart assigns them or offers to add them. _(not yet tested on the device)_
- **Pause, resume, stop:** On the display and in the browser; stop asks for confirmation. Needs write access.
- **Drying filament:** In the AMS 2 Pro and AMS HT: choose temperature and duration, start, stop, see the time left. The suggestion follows the most sensitive material in the AMS. Needs write access.
- **Automatic drying:** Watches the humidity of each AMS and suggests what is too damp. Once you approve, Spulwart dries in stages of usually 6 hours, measures after each one and stops as soon as the target is reached. Several AMS units at the same time if there is enough power; during a print only those it does not need. With the last seven days as a chart; off by default. On the **Status** page the humidity is gray, orange or red, depending on how far it is [above the target](guide.md#automatic-drying).
- **Drying on a schedule:** Within a fixed time window, for example at night: by itself on chosen days of the week if an AMS is clearly too damp, or after your approval. Switches the printer and the AMS on through their plugs and off again afterwards.
- **Printer messages:** Code, severity and the slot concerned. A QR code or link leads to the manufacturer's explanation. In the web app, the **X** hides them until there is a new message or an old one comes back, for each browser. To see them again: **Status → Technical details**.
- **Several printers:** Up to three. Tapping the name switches between them; an error or a pause brings the printer concerned to the front. _(not yet tested on the device)_
- **Another printer under the same number:** If you enter a different serial number, Spulwart asks and then forgets slot assignments, history and automatic drying with its schedule. Spools and smart plugs stay. _(not yet tested on the device)_
- **Hiding external spools:** For each printer, in the browser and on the display. _(not yet tested on the device)_

![Clicking a slot in the browser and assigning a spool.](img/w-slot.png)

## Consumption

The [guide](guide.md#9-track-consumption) explains where the numbers come from.

- **From the print file:** Grams per filament and slot, deducted from each spool at the end of the print. Read directly from the printer's storage.
- **During the print:** Shows how much each spool has lost so far and how much it will be according to the file.
- **When a print is cancelled:** Counted up to the layer reached, calculated from the G-code. Nothing counts before the first layer, even if the printer already reports progress.
- **Automatic refill:** If a spool runs empty and the printer goes on with another spool of the same filament, that spool gets a line of its own “refill from layer n”, and each spool is charged with its part. The spool that ran empty is set to 0 g if the printer reported it empty; otherwise its part is calculated and it goes on the “please weigh” list if the layers are not known.
- **Without a print file:** The spools involved go on the “please weigh” list.
- **History:** The latest prints with the amount deducted from each spool and, if a price is entered, the cost. Each spool also counts how much has been printed with it in total.
- **Prints without a name:** If you start a print from the printer's storage, the printer reports no name. Spulwart then shows the one of the print file.

## Smart plug

For Shelly plugs that power the printer and the power adapters of the AMS.

- **Switching on:** With one tap on the display or in the browser. Spulwart then connects to the printer by itself.
- **Switching off:** Asks for confirmation, and only works when nothing is printing, the nozzle is below 50 °C, no AMS is drying and no firmware is being installed.
- **Switching off after the print:** Can be chosen for each print. Waits until everything has cooled down. A new print cancels it; only that is _not yet tested on the device_.
- **While it is off:** Spulwart does not try to reach the printer. It connects again as soon as the plug is on.
- **Short Wi-Fi dropouts:** If the plug does not answer once, the last state stays. Only after four failed attempts, about 20 seconds, does it count as not reachable.
- **Power adapters of the AMS:** A plug for each AMS HT and each AMS 2 Pro with a power adapter of its own, switched on the **Status** page. Automatic drying switches it by itself when needed. When Spulwart switches the printer off, by hand or after the print, the plugs of its AMS go off with it; only that is _not yet tested on the device_.
- **One plug for several AMS:** If several adapters are on one Shelly, it goes on as soon as one of them needs power for drying, and off only when all of them are done and have cooled down.
- **Supported devices:** Shelly generation 1, and generation 2 and later, with or without a password. The power in watts is shown if the Shelly measures it.

## Integration

For home automation and your own programs, under **Settings → APIs**. The rack light is set up there too.

- **Home Assistant:** Print state, progress, active slot, remaining weight per slot, scale and inventory over MQTT. Home Assistant sets everything up by itself. Reports only, no commands; labels take their own way without MQTT. _(not yet tested on the device)_
- **Access keys:** Up to eight, each with a name and the right to “read” or “read and change”, deleted one by one. They never give access to settings, updates or control of a print. _(not yet tested on the device)_
- **OpenAPI:** A description of the interface to download from the device.

## Access and network

- **Password:** Protects the web interface. A browser stays signed in for up to 180 days. You can turn the password off in your own network if you like.
- **Extra protection for control:** With the password turned off, pause, stop, the smart plug and the settings for automatic drying still stay locked until you allow them.
- **Wrong password:** After every failed attempt the sender waits longer, up to a minute. Someone who signs in correctly is hardly held up by the failed attempts of others.
- **HTTPS:** Optional, with a certificate made by the device itself. The browser warns you on the first visit. _(not yet tested on the device)_
- **Secrets:** Passwords, access code and keys can only be entered and replaced, never shown again.
- **Wi-Fi:** Connects to the strongest access point. It only switches when reception has been weak for a while and a clearly stronger one is available.
- **Wi-Fi over USB:** After the first installation in the browser you enter your Wi-Fi right there, without the detour over the phone. _(not yet tested on the device)_
- **Language and time zone:** German or English, time zone by region and city with daylight saving time. Both under **Settings → General → Language**, together with the currency.
- **Theme:** Dark, light or like the system, for each browser.
- **Page width:** Normal, wide or the whole window, for each browser under **Settings → General → Web**. With enough room, all AMS units stand in one row on the **Status** page.
- **Events:** What has happened since the last start: prints, assignments, connections, errors.
- **Log:** The device's own messages since the last start under **Settings → Log**: follow them live, filter by importance, download. Readable for everyone who may open the web app, so without signing in only with “Web access without password”. Never with an access key. _(not yet tested on the device)_
- **About:** State of the console (Wi-Fi, reader, scale, memory, version), links to the project page, the guide and the releases on GitHub, and all licenses under **Settings → About**.

## Backup and update

Under **Settings → Backup** and **Update**.

- **Automatically to the SD card:** Settings encrypted, inventory as a readable file. If the device's memory is empty, it restores the settings at startup. Every backup is read back as a test after writing; only then does it replace the previous one.
- **Export and import:** Settings as a file with a password of your choice, the inventory as JSON Lines, either added or as a replacement.
- **Files on the SD card:** View and download them in the browser, read-only.
- **Update from the browser:** Upload a file; every open browser shows the progress and reloads afterwards. If the new version does not start, the device returns to the old one.
- **Safe mode:** After three quick crashes in a row only Wi-Fi, web interface, inventory and update start, so that you can fix the cause. If that does not help either, the device starts the other version.
- **Two versions on the device:** The page **Settings → About** (under “Technical details”) and the settings on the display show both places for the firmware, their versions and which one is running.
- **Update over the network:** Fetches signed firmware from the project's releases on GitHub, or from an address and with a key of your own. Once a day the device looks for a new version and announces it in the browser and on the display; you can turn that off. It installs only when you tell it to, and never during a print.
