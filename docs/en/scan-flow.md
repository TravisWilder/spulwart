[Overview](../../README.md) · [Guide](guide.md) · [Features](features.md) · [Technical overview](architecture.md) · [Deutsch](../de/scan-flow.md)

# Flow after scanning

What happens on the display after you hold an NFC tag to the reader: every card, every possible input and where it leads. The [guide](guide.md#8-day-to-day) is enough to get started, this page is for looking things up. _(not yet tested on the device)_

**Day to day you need hardly any of it:** scan a known spool and put it in the AMS or on the scale. Both work without tapping.

## At a glance

![Flow chart: all steps from scanning to storing, loading and weighing, with every input and the number of the next step.](img/scan-flow.svg)

Click the picture to see it in full size. Every step has a number, the same in the picture and in the text.

## Steps and inputs

- **Recognizing:** [1 Hold a tag to the reader](#1-hold-a-tag-to-the-reader) · [2 Which card comes?](#2-which-card-comes)
- **Unknown tag:** [4 Unknown tag](#4-unknown-tag) · [5 New spool](#5-new-spool) · [24 From an AMS slot](#24-from-an-ams-slot) · [6 List of spools](#6-list-of-spools) · [7 Another tag on the other side?](#7-another-tag-on-the-other-side) · [23 Second tag or other spool?](#23-second-tag-or-other-spool)
- **Known spool:** [3 Card of the spool](#3-card-of-the-spool) · [8 Which slot?](#8-which-slot) · [9 Put the spool in the AMS](#9-put-the-spool-in-the-ams) · [10 Card of the slot](#10-card-of-the-slot)
- **Storing:** [13 Card of the storage location](#13-card-of-the-storage-location) · [11 Where to?](#11-where-to) · [12 Stored](#12-stored) · [22 Spool in your hand](#22-spool-in-your-hand)
- **Weighing:** [14 Put the spool on the scale](#14-put-the-spool-on-the-scale) · [15 The weight does not fit](#15-the-weight-does-not-fit) · [16 Which spool?](#16-which-spool) · [17 New or opened?](#17-new-or-opened) · [18 Weighed](#18-weighed)
- **More about the spool:** [19 Card by number](#19-card-by-number) · [20 Is the spool empty?](#20-is-the-spool-empty) · [21 View tag](#21-view-tag) · [25 Erase tag?](#25-erase-tag)

The left column of the tables says what you can do. **Bold** is a button; everything else you tap in a list or do at the reader, the scale or the AMS. **Next** names the step that follows. “closes” means the card closes, “stays” means it stays open.

### 1 Hold a tag to the reader

The screen turns on. Three things happen at once, whichever card comes next:

| Case | Next | What happens |
|---|---|---|
| Display | [2](#2-which-card-comes) | decides which card comes |
| AMS | [9](#9-put-the-spool-in-the-ams) | a known spool counts as “in your hand” for 2 minutes and is assigned when you put it in |
| Scale | [14](#14-put-the-spool-on-the-scale) | a known spool is the target for 2 minutes, longer while the tag stays on the reader |

- The tag scanned last always counts: an unknown tag or the one of a storage location ends both for the spool before it. If that spool is already in a slot, it is still assigned.
- Weighing starts the 2 minutes again.
- Spulwart remembers an unknown tag for 2 minutes. If you add a spool with it in that time, the spool counts as just scanned.

### 2 Which card comes?

Spulwart checks in this order, the first match counts:

| Case | Next | What happens |
|---|---|---|
| This very spool is being worked on | stays | a choice or question about it is open ([5](#5-new-spool), [6](#6-list-of-spools), [8](#8-which-slot), [11](#11-where-to), [15](#15-the-weight-does-not-fit), [17](#17-new-or-opened), [20](#20-is-the-spool-empty), [21](#21-view-tag), [23](#23-second-tag-or-other-spool), [24](#24-from-an-ams-slot), [25](#25-erase-tag)): no new card |
| Question [7](#7-another-tag-on-the-other-side) or [23](#23-second-tag-or-other-spool) is open, unknown tag | [23](#23-second-tag-or-other-spool) | does it belong to this spool or to the next one? |
| A choice is open, another tag | stays | at [5](#5-new-spool), [6](#6-list-of-spools), [8](#8-which-slot), [11](#11-where-to), [24](#24-from-an-ams-slot): only named at the top for 6 s. These count as an answer: spool for the slot in [6](#6-list-of-spools), location in [11](#11-where-to) |
| Tag of a storage location | [13](#13-card-of-the-storage-location) |  |
| Storing is running, known spool | [12](#12-stored) | within 60 s after [13](#13-card-of-the-storage-location) or [12](#12-stored): stored at once |
| Free slot tapped before, known spool | [10](#10-card-of-the-slot) | the spool goes into this slot without a question |
| Known spool | [3](#3-card-of-the-spool) | replaces the card of another spool and questions that came by themselves |
| Unknown tag | [4](#4-unknown-tag) |  |

- While the scale is being calibrated, its card always stays.
- A used-up spool is neither stored nor put in a slot: [3](#3-card-of-the-spool) always comes.

### 3 Card of the spool

Tag of a known spool scanned, or back from [7](#7-another-tag-on-the-other-side), [8](#8-which-slot), [11](#11-where-to), [15](#15-the-weight-does-not-fit), [17](#17-new-or-opened), [18](#18-weighed), [20](#20-is-the-spool-empty), [21](#21-view-tag), [23](#23-second-tag-or-other-spool).

| Known spool, just scanned | Blank tag: “Write tag” is blue |
|---|---|
| ![Known spool, just scanned](img/s-03.png) | ![Blank tag: “Write tag” is blue](img/s-03e.png) |
| **Slot A1 tapped before: “Put in A1”** | **After weighing: “Change”** |
| ![Slot A1 tapped before: “Put in A1”](img/s-03b.png) | ![After weighing: “Change”](img/s-03c.png) |
| **Used up: “Use again”** |  |
| ![Used up: “Use again”](img/s-03d.png) |  |

| Input | Next | What happens |
|---|---|---|
| **Put in A1** | [10](#10-card-of-the-slot) | only if you tapped an occupied slot before; then blue and in place of “Spool is empty” |
| **Store** | [11](#11-where-to) | blue if the spool is neither stored nor in a slot |
| **Choose slot** | [8](#8-which-slot) | only needed for an AMS HT whose spool is not fed in and for external spools |
| **Spool is empty** | [20](#20-is-the-spool-empty) |  |
| **View tag** | [21](#21-view-tag) | also has: write and erase |
| **Write tag** | stays | only for a blank tag, in place of “View tag” and blue. The result is shown on the card |
| **Change** | [18](#18-weighed) | next to “Weight saved”, until 2 minutes after weighing |
| **Use again** | [3](#3-card-of-the-spool) | only for a used-up spool; besides it there is only “View tag” |
| Put the spool in the AMS | [9](#9-put-the-spool-in-the-ams) | without tapping |
| Put the spool on the scale | [14](#14-put-the-spool-on-the-scale) | without tapping; the result is shown on this card |
| Take it off after weighing | [11](#11-where-to) | only if its place is not settled |

**Tap on the text:** closes the card. **No input:** closes 30 s after the tag is gone or you last touched something; it stays while the tag is on the reader.

- Always two rows of buttons, at most one of them blue: what probably comes next.
- If the spool is in a slot, the card says so (“In B2”).
- If it says “Spool 5 is still on the scale” below the material: the weight of that one is already saved. Take it off first.
- “Use again”: the spool counts as not in storage. A remaining weight of 0 g becomes unknown until you weigh it; it keeps its place if that is still free.

### 4 Unknown tag

The tag belongs to no spool and no storage location, or back from [5](#5-new-spool), [6](#6-list-of-spools), [21](#21-view-tag), [23](#23-second-tag-or-other-spool).

| Unknown tag that names a material | Written for spool 1: “Link to spool 1” |
|---|---|
| ![Unknown tag that names a material](img/s-04.png) | ![Written for spool 1: “Link to spool 1”](img/s-04b.png) |

| Input | Next | What happens |
|---|---|---|
| **Link to spool 1** | [7](#7-another-tag-on-the-other-side) | only if Spulwart wrote the tag for this spool and the spool still exists |
| **New spool** | [5](#5-new-spool) |  |
| **Existing spool** | [6](#6-list-of-spools) | give the tag to a spool you have already added |
| **View tag** | [21](#21-view-tag) |  |

**Tap on the text:** closes the card. **No input:** as for [3](#3-card-of-the-spool).

- Bambu tags without a key get a note of their own on the card.

### 5 New spool

“New spool” in [4](#4-unknown-tag), or “Undo” in [7](#7-another-tag-on-the-other-side).

| Choose the material, use a template or take the details from the AMS | Another tag came in between and is only named at the top |
|---|---|
| ![Choose the material, use a template or take the details from the AMS](img/s-05.png) | ![Another tag came in between and is only named at the top](img/s-05b.png) |

| Input | Next | What happens |
|---|---|---|
| **Use** | [7](#7-another-tag-on-the-other-side) | details from the tag; only if it names a material |
| PLA PETG ABS ASA TPU PA PC | [7](#7-another-tag-on-the-other-side) | adds the spool at once: just the material, 1000 g, no color |
| **Like an existing spool** | [6](#6-list-of-spools) | choose a template from the list |
| **From an AMS slot** | [24](#24-from-an-ams-slot) | only if a slot reports something |
| **Back** | [4](#4-unknown-tag) |  |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

- Everything fits on the card without scrolling.

### 6 List of spools

From [4](#4-unknown-tag) (link the tag), from [5](#5-new-spool) (template) or from [10](#10-card-of-the-slot) (spool for the slot).

![List of the spools: which one gets this tag?](img/s-06.png)

| Input | Next | What happens |
|---|---|---|
| Row, for a tag | [7](#7-another-tag-on-the-other-side) | the tag is linked; from a stock, one spool is split off |
| Row, as a template | [7](#7-another-tag-on-the-other-side) | new spool with the same details |
| Row, for a slot | [10](#10-card-of-the-slot) | the spool is assigned |
| **More / Previous** | stays | 5 spools per page |
| **Back** | [4](#4-unknown-tag) / [5](#5-new-spool) / [10](#10-card-of-the-slot) | to where you came from |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

- New spools come first, and those whose weight matches the one on the scale (±15 g).
- For a slot, scanning a spool works here as well as tapping it.

### 7 Another tag on the other side?

Right after adding or linking.

![Spool 9 has been added, question about the tag on the other side](img/s-07.png)

| Input | Next | What happens |
|---|---|---|
| **Undo** | [5](#5-new-spool) | only after adding: the spool is gone again, the tag unknown again |
| Scan an unknown tag | [23](#23-second-tag-or-other-spool) | Spulwart asks whether it belongs to this spool |
| The same tag again | stays | the 60 s start again |
| **Done** | [3](#3-card-of-the-spool) |  |

**Tap on the text:** closes the card. **No input:** after 60 s on to [3](#3-card-of-the-spool) if the tag is still on the reader; otherwise it closes.

- Does not come for Bambu tags, nor if the spool already has a second tag. You can switch it off in the settings; then it goes straight on to [3](#3-card-of-the-spool), which also has “Undo”.

### 8 Which slot?

“Choose slot” in [3](#3-card-of-the-spool), [11](#11-where-to), [19](#19-card-by-number), or by itself if two slots are filled at almost the same time.

![All slots with material and color to choose from](img/s-08.png)

| Input | Next | What happens |
|---|---|---|
| Tap a slot | [10](#10-card-of-the-slot) | takes effect at once; the spool leaves its old slot, another one in this slot is unassigned (“Undo” in [10](#10-card-of-the-slot)) |
| **Back** | [3](#3-card-of-the-spool) / [11](#11-where-to) / [19](#19-card-by-number) | to where you came from; if the question came by itself, the button is called “Close” |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

- All slots of all printers and the external spools (unless hidden).

### 9 Put the spool in the AMS

Without tapping, until 2 minutes after scanning, weighing or taking it out.

![Card of the spool, it is in A3 and will be assigned in a moment](img/s-09.png)

| Case | Next | What happens |
|---|---|---|
| One slot is filled | [10](#10-card-of-the-slot) | assigned once the slot has been quiet for 5 s and the AMS has finished reading |
| Two slots within 3 s | [8](#8-which-slot) | Spulwart asks |
| Printer not connected | nothing |  |
| AMS HT, not fed in | nothing | is not noticed: by hand via [3](#3-card-of-the-spool) → [8](#8-which-slot) |

- Until it is assigned, card [3](#3-card-of-the-spool) says: “In A3, will be assigned in a moment ...”.
- If the card is already closed, the main view says “Spool #4 ready: put it in the AMS”. A tap on it opens [22](#22-spool-in-your-hand).
- The slot must have been empty for at least 2 s before. Slots that are being printed from do not count.

### 10 Card of the slot

After every assignment, or when you tap a slot in the main view.

| Put in and assigned by itself | Replaced by hand: “Undo” brings the one before back |
|---|---|
| ![Put in and assigned by itself](img/s-10.png) | ![Replaced by hand: “Undo” brings the one before back](img/s-10c.png) |

| Input | Next | What happens |
|---|---|---|
| **Set at the printer** | stays | only with write access; the result is shown on the card |
| **Other spool / Choose spool** | [6](#6-list-of-spools) |  |
| **Unassign** | closes |  |
| **Undo** | [10](#10-card-of-the-slot) | for 2 min in place of “Unassign” if you replaced another spool by hand; both are back where they were |
| **Close** | closes |  |
| Scan a spool | [10](#10-card-of-the-slot) | only if you opened the slot yourself and it is free; otherwise [3](#3-card-of-the-spool) with “Put in A1” |

**Tap on the text:** closes the card. **No input:** closes after 30 s if a spool has just been assigned, by itself or by hand; a slot you tapped stays open until the screen goes dark.

- Setting the slot at the printer runs by itself after assigning. Messages: “Setting at the printer …”, “The printer is already set to this”, “once the spool is in the AMS”, “Slot is printing: will be set after the print”, “No Bambu profile …”.
- If the slot reports an unknown Bambu spool, the buttons here are “Add”, “Assign” and “Later”.

### 11 Where to?

“Store” in [3](#3-card-of-the-spool), [19](#19-card-by-number), [22](#22-spool-in-your-hand), or by itself after taking the spool off the scale if it is in no slot and not in storage.

![Storage locations to choose from, the suggestion is blue](img/s-16.png)

| Input | Next | What happens |
|---|---|---|
| Tap a location | [12](#12-stored) | the suggestion comes first and is blue; if the location is full, an error card comes |
| Scan the tag of a location | [12](#12-stored) | same as tapping it; only if you tapped “Store” |
| **Choose slot** | [8](#8-which-slot) | only if the question came by itself |
| **Back** | [3](#3-card-of-the-spool) / [19](#19-card-by-number) / [22](#22-spool-in-your-hand) | to where you came from; if the question came by itself, the button is called “Close” |

**Tap on the text:** nothing. **No input:** if it came by itself: closes after 30 s; otherwise it stays until the screen goes dark.

- You can switch off the question after weighing in the settings.

### 12 Stored

After [11](#11-where-to), or after scanning a spool while storing is running ([13](#13-card-of-the-storage-location)).

![Spool 4 is stored, place 7](img/s-17b.png)

| Input | Next | What happens |
|---|---|---|
| **Done** | closes | also ends storing one spool after another |
| Scan the next spool | [12](#12-stored) | only after [13](#13-card-of-the-storage-location): it goes to the same location, the 60 s start again |
| Another card opens | ends | ends storing one spool after another, also if it is a question of the scale |

**Tap on the text:** closes the card, ends storing. **No input:** closes after 10 s, after [13](#13-card-of-the-storage-location) only after 60 s.

- The place is shown in large digits, the shelf light is on (if set up). The spool leaves its slot.
- No free place: red card with “Close”, 15 s.

### 13 Card of the storage location

Tag of a storage location scanned. From now on, storing runs for 60 s.

![Shelf A with three spools, ready for the next one](img/s-18.png)

| Input | Next | What happens |
|---|---|---|
| Scan a spool | [12](#12-stored) | is stored here at once |
| **Done** | closes | ends storing |
| **Write tag** | stays | only for a writable tag |

**Tap on the text:** nothing. **No input:** closes after 60 s.

### 14 Put the spool on the scale

Without tapping, until 2 minutes after the scan. Counts from 50 g on, once the weight has been steady for 1 s.

| Case | Next | What happens |
|---|---|---|
| The weight fits | [18](#18-weighed) | saved. If a card of this spool is open ([3](#3-card-of-the-spool), [7](#7-another-tag-on-the-other-side), [10](#10-card-of-the-slot), [12](#12-stored), [22](#22-spool-in-your-hand)), it is shown there and not on [18](#18-weighed) |
| Too heavy or too light | [15](#15-the-weight-does-not-fit) | nothing saved yet |
| Empty weight unknown | [17](#17-new-or-opened) | weight saved, what is left not known yet |
| A choice is open | waits | the result comes as soon as the choice is closed |
| Spool before still on the scale | waits | no other spool gets its saved weight; goes on once it is taken off |
| Take it off, place not settled | [11](#11-where-to) |  |

- After “Undo”, the weight on the scale is free again: the spool you scan next gets it without taking anything off.
- You can switch off saving the weight automatically in the settings.
- “Too heavy” means: more than 15 g above the weight to expect after the last weighing and the prints since then (adjustable). “Too light” means: less than half the empty weight.

### 15 The weight does not fit

From [14](#14-put-the-spool-on-the-scale). Nothing is saved yet.

| Heavier than expected | Too light |
|---|---|
| ![Heavier than expected](img/s-12.png) | ![Too light](img/s-12b.png) |

| Input | Next | What happens |
|---|---|---|
| **In a bag** | [18](#18-weighed) | deducts the weight of the bag; only if it is entered in the settings |
| **Different spool** | [16](#16-which-spool) |  |
| **Save anyway** | [18](#18-weighed) | via [17](#17-new-or-opened) if the empty weight is missing |
| **Don't save** | [3](#3-card-of-the-spool) / closes | only for “Too light” |
| Take the spool off | [3](#3-card-of-the-spool) / closes | the question is gone, nothing is saved |

**Tap on the text:** nothing. **No input:** stays until the spool is taken off.

- “3 / closes”: back to [3](#3-card-of-the-spool) if you came from there and the tag is still on the reader, otherwise the card closes.

### 16 Which spool?

“Different spool” in [15](#15-the-weight-does-not-fit). “No.” in the main view opens the same card, then ✓ leads to [19](#19-card-by-number).

![Keypad for the number of the spool](img/s-13.png)

| Input | Next | What happens |
|---|---|---|
| Enter the number, ✓ | [14](#14-put-the-spool-on-the-scale) | the weight on the scale counts for this spool |
| Scan the tag of the right spool | [3](#3-card-of-the-spool) | its weight is saved right away |
| **Close** | closes |  |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

### 17 New or opened?

From [14](#14-put-the-spool-on-the-scale) if the empty weight of the spool is not known.

![Question whether the spool is new or opened, with both empty weights](img/s-14.png)

| Input | Next | What happens |
|---|---|---|
| **New and full** | [18](#18-weighed) | empty weight = weight minus nominal filament weight |
| **Opened** | [18](#18-weighed) | usual empty weight of your spools of this brand; called “Use” if only this value is possible |
| **Later** | [18](#18-weighed) | stays open, can also be answered in the browser |

**Tap on the text:** nothing. **No input:** closes after 60 s, the question stays open.

### 18 Weighed

From [14](#14-put-the-spool-on-the-scale) if no card of this spool is open; from [15](#15-the-weight-does-not-fit), [17](#17-new-or-opened) or via “Change” in [3](#3-card-of-the-spool).

![Weight saved, with what was left before and the difference](img/s-15.png)

| Input | Next | What happens |
|---|---|---|
| **Done** | [3](#3-card-of-the-spool) / closes | back to [3](#3-card-of-the-spool) if you came from there and the tag is still on the reader |
| **Undo** | stays | the previous weight applies again |
| **In a bag** | stays | deducts the bag afterwards |
| **Empty weight for 2 others too** | stays | enters it for spools of the same kind that lack it |
| Take it off, place not settled | [11](#11-where-to) |  |

**Tap on the text:** closes the card. **No input:** closes after 15 s, with a note after 30 s.

### 19 Card by number

A number entered via “No.” in the main view, or back from [8](#8-which-slot), [11](#11-where-to), [20](#20-is-the-spool-empty).

![The same spool, opened by its number](img/s-19.png)

| Input | Next | What happens |
|---|---|---|
| **Store** | [11](#11-where-to) |  |
| **Choose slot** | [8](#8-which-slot) |  |
| **Spool is empty** | [20](#20-is-the-spool-empty) |  |
| **Use again** | [19](#19-card-by-number) | only for a used-up spool, in place of the other three |
| **Close** | closes |  |
| Scan the tag of the spool | [3](#3-card-of-the-spool) |  |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

### 20 Is the spool empty?

“Spool is empty” in [3](#3-card-of-the-spool), [19](#19-card-by-number) or [22](#22-spool-in-your-hand).

![Question before marking it as empty, with the empty weight from the scale](img/s-20.png)

| Input | Next | What happens |
|---|---|---|
| **Yes, it is empty** | closes | used up, slot free; if it is on the scale, that becomes its empty weight. Confirmation for 6 s, for 30 s with the offer for spools of the same kind |
| **Back** | [3](#3-card-of-the-spool) / [19](#19-card-by-number) / [22](#22-spool-in-your-hand) | to where you came from |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

### 21 View tag

“View tag” in [3](#3-card-of-the-spool) or [4](#4-unknown-tag).

![Content of the tag, it matches spool 4](img/s-21.png)

| Input | Next | What happens |
|---|---|---|
| **Write tag** | stays | only for a known spool and a writable tag; blue if the tag does not carry the data of this spool |
| **Erase tag** | [25](#25-erase-tag) |  |
| **Back** | [3](#3-card-of-the-spool) / [4](#4-unknown-tag) | closes if another tag was there in the meantime |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

### 22 Spool in your hand

By itself when you take a spool out of the AMS, or after a scan via the line “Spool #4 ready” in the main view.

![Spool 4 taken out of A1](img/s-22.png)

| Input | Next | What happens |
|---|---|---|
| **Store** | [11](#11-where-to) |  |
| **Spool is empty** | [20](#20-is-the-spool-empty) |  |
| **Change** | [18](#18-weighed) | next to “Weight saved”, until 2 minutes after weighing |
| **Don't load** | closes | the AMS no longer waits for it |
| **Close** | closes | the AMS goes on waiting |
| Put it in a slot | [9](#9-put-the-spool-in-the-ams) |  |
| Put it on the scale | [14](#14-put-the-spool-on-the-scale) |  |

**Tap on the text:** closes the card. **No input:** closes when the 2 minutes are over.

### 23 Second tag or other spool?

Unknown tag scanned while [7](#7-another-tag-on-the-other-side) is open.

![Question whether the tag belongs to spool 9, too](img/s-23.png)

| Input | Next | What happens |
|---|---|---|
| **Yes, other side** | [3](#3-card-of-the-spool) | becomes the second tag of the spool; if it is on the scale, it is weighed right away |
| **No, other spool** | [4](#4-unknown-tag) | goes on with the new tag; the first spool stays as it is |
| One of the two tags again | stays |  |
| One more unknown tag | [23](#23-second-tag-or-other-spool) | then it is about that one |
| Scan a known spool | [3](#3-card-of-the-spool) | the question is gone |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

### 24 From an AMS slot

“From an AMS slot” in [5](#5-new-spool).

![Slots to choose from, empty ones are pale](img/s-24.png)

| Input | Next | What happens |
|---|---|---|
| Tap a slot (A1 … HT-A) | [7](#7-another-tag-on-the-other-side) | material and color from the slot; the spool counts as loaded there at once |
| **Back** | [5](#5-new-spool) |  |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

- Slots that report nothing are pale and cannot be tapped.

### 25 Erase tag?

“Erase tag” in [21](#21-view-tag).

![Question before erasing the tag](img/s-25.png)

| Input | Next | What happens |
|---|---|---|
| **Yes, erase** | [21](#21-view-tag) | the tag is blank and no longer belongs to a spool |
| **Back** | [21](#21-view-tag) |  |

**Tap on the text:** nothing. **No input:** stays until the screen goes dark.

## Applies everywhere

- **Screen dark:** After 5 minutes without a touch, scan or new weight (adjustable), all cards close and storing ends. Only [15](#15-the-weight-does-not-fit), [17](#17-new-or-opened) and a calibration stay. The first tap then only wakes the screen.
- **X at the top right:** Is on every card and closes it completely, from any depth. An open question stays unanswered: a weight that does not fit ([15](#15-the-weight-does-not-fit)) is not saved, storing ([12](#12-stored), [13](#13-card-of-the-storage-location)) ends. “Back” only goes one step back.
- **Tap beside the card:** Closes nothing. If your finger hits a button or a slot of the main view there, that works.
- **Cards with a choice:** [5](#5-new-spool), [6](#6-list-of-spools), [8](#8-which-slot), [11](#11-where-to), [16](#16-which-spool), [19](#19-card-by-number), [20](#20-is-the-spool-empty), [21](#21-view-tag), [23](#23-second-tag-or-other-spool), [24](#24-from-an-ams-slot), [25](#25-erase-tag): a tap beside them or a new weight does not take them away. The result of the scale comes afterwards.
- **By itself:** Cards after putting in, taking out and taking off only appear if nothing else is open or the open card belongs to the same spool.
- **Settings that change the flow:** Save the weight automatically, from how many grams on Spulwart asks, weight of the bag, question about the second tag ([7](#7-another-tag-on-the-other-side)), question about the place ([11](#11-where-to)), time until the screen goes dark.
