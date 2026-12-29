[Überblick](../../README.de.md) · [Anleitung](guide.md) · [Funktionen](features.md) · **Technischer Aufbau** · [English](../en/architecture.md)

# Technischer Aufbau

Was im Firmware-Image steckt, welche Bibliotheken es benutzt und wie der Quelltext gegliedert ist. Stand Version 0.46.9; Größen sind gerundet und ändern sich mit jeder Version etwas.

Quelltext, Tests und Dokumentation sind mit Hilfe künstlicher Intelligenz (KI) entstanden.

**Inhalt**

- [Auf einen Blick](#auf-einen-blick)
- [Das Firmware-Image](#das-firmware-image)
- [Bibliotheken](#bibliotheken)
- [Quelltext](#quelltext)
- [Im Betrieb](#im-betrieb)
- [Daten auf dem Gerät](#daten-auf-dem-gerät)
- [Verbindungen im Netz](#verbindungen-im-netz)
- [Sicherheit](#sicherheit)
- [Web-App](#web-app)
- [Bauen und Testen](#bauen-und-testen)

## Auf einen Blick

| Thema | Wahl |
|---|---|
| Hardware | WT32-SC01 Plus: ESP32-S3 mit zwei Kernen zu 240 MHz, 16 MB Flash, 2 MB PSRAM |
| Grundlage | ESP-IDF 6.1.1 mit FreeRTOS, kein Arduino |
| Sprachen | C++ (gnu++26, ohne Exceptions und RTTI), C für die Hardware-Schicht, JavaScript für die Web-App |
| Compiler | GCC 15.2, auf Geschwindigkeit optimiert (`-O2`) |
| Touch-Oberfläche | LVGL 9 |
| Weboberfläche | Svelte 5, eine einzige Datei in der Firmware, dazu die Schrift Inter für Systeme ohne die von Apple |
| Größe des Images | rund 2,7 MB, 40 Prozent der Partition sind noch frei |

## Das Firmware-Image

### Dateien und Aufteilung des Flash

`docker/run.sh build` erzeugt vier Dateien. Das erste Aufspielen über USB schreibt alle, ein Update nur noch `spulwart.bin`.

| Datei in `firmware/build/` | Adresse | Inhalt |
|---|---|---|
| `bootloader/bootloader.bin` | `0x0` | Bootloader der zweiten Stufe aus ESP-IDF, mit Rückkehr zur alten Version |
| `partition_table/partition-table.bin` | `0x8000` | Partitionstabelle aus `firmware/partitions.csv` |
| `ota_data_initial.bin` | `0x19000` | Merkt, welche der beiden Firmware-Partitionen startet |
| `spulwart.bin` | `0x20000` | Die Anwendung samt Web-App |

Die 16 MB Flash sind so aufgeteilt:

| Partition | Adresse | Größe | Inhalt |
|---|---|---|---|
| `nvs` | `0x9000` | 64 KB | Einstellungen (Schlüssel und Werte) |
| `otadata` | `0x19000` | 8 KB | Aktive Firmware-Partition |
| `phy_init` | `0x1b000` | 4 KB | Reserviert für Abgleichdaten des WLAN |
| `ota_0` | `0x20000` | 4,5 MB | Firmware, erster Platz |
| `ota_1` | `0x4a0000` | 4,5 MB | Firmware, zweiter Platz |
| `storage` | `0x920000` | 6,9 MB | Inventar, Verlauf je Spule und der Luftfeuchte (LittleFS) |

### Was den Platz belegt

| Teil von `spulwart.bin` | Größe | Anteil |
|---|---|---|
| Eigener Code von Spulwart | 712 KB | 28 % |
| LVGL mit Schriften und Anbindung des Displays | 419 KB | 16 % |
| WLAN (von Espressif vorkompiliert) und WPA | 342 KB | 13 % |
| Verschlüsselung und Zertifikate (Mbed TLS) | 208 KB | 8 % |
| FreeRTOS, Treiber und Systemstart | 194 KB | 7 % |
| Eingebettete Dateien: Web-App mit Schrift, Lizenztexte, Beschreibung der Schnittstelle, Symbol | 259 KB | 9 % |
| Textkonstanten aller Teile, vom Linker zusammengelegt | 146 KB | 5 % |
| Dateisysteme, Einstellungsspeicher, Flash und SD-Karte | 128 KB | 5 % |
| TCP/IP und mDNS | 125 KB | 5 % |
| MQTT und HTTP | 60 KB | 2 % |
| Laufzeit von C und C++ | 42 KB | 2 % |

`docker/run.sh size` zeigt die aktuellen Zahlen.

### Update und Weg zurück

- **Zwei Plätze:** Ein Update landet immer auf dem Platz, der gerade nicht läuft. Die laufende Firmware wird nie überschrieben.
- **Auf Probe:** Die neue Firmware gilt als gut, sobald sie im WLAN ist oder ihr Einrichtungsnetz läuft. Gelingt das nicht innerhalb von 120 Sekunden, startet das Gerät neu, und der Bootloader kehrt zur alten Version zurück.
- **Reproduzierbar:** Im Image steht keine Bauzeit. Derselbe Quelltext und derselbe Container ergeben dieselbe Datei.

## Bibliotheken

Die vollständige Liste mit allen Lizenztexten steht in [THIRD-PARTY.txt](../../THIRD-PARTY.txt). Sie entsteht aus dem, was der Linker wirklich ins Image gelegt hat, und das Gerät zeigt sie unter `/licenses`.

### In der Firmware

| Bibliothek | Version | Wofür | Lizenz |
|---|---|---|---|
| [ESP-IDF](https://github.com/espressif/esp-idf) | 6.1.1 | Betriebssystem, Treiber, WLAN, Webserver, Updates | Apache-2.0 |
| [LVGL](https://lvgl.io) | 9.6.1 | Touch-Oberfläche, QR-Codes | MIT |
| [esp_lvgl_port](https://components.espressif.com/components/espressif/esp_lvgl_port) | 2.9.3 | Verbindet LVGL mit Display und Touch | Apache-2.0 |
| [esp_lcd_st7796](https://components.espressif.com/components/espressif/esp_lcd_st7796) | 1.5.0 | Treiber für das Display | Apache-2.0 |
| [esp_lcd_touch_ft5x06](https://components.espressif.com/components/espressif/esp_lcd_touch_ft5x06) | 1.1.1 | Treiber für den Touch | Apache-2.0 |
| [mqtt](https://components.espressif.com/components/espressif/mqtt) | 1.2.0 | Drucker und Home Assistant | Apache-2.0 |
| [mdns](https://components.espressif.com/components/espressif/mdns) | 1.16.1 | Name `spulwart.local` | Apache-2.0 |
| [ArduinoJson](https://arduinojson.org) | 7.4.3 | JSON lesen und schreiben | MIT |
| [littlefs](https://components.espressif.com/components/joltwallet/littlefs) | 1.23.4 | Dateisystem für das Inventar | MIT, BSD-3-Clause |

ESP-IDF bringt weitere Projekte mit. Spulwart nutzt vor allem diese:

- **FreeRTOS:** Tasks, Warteschlangen und Zeitgeber
- **lwIP:** TCP/IP, nur IPv4
- **Mbed TLS mit PSA Crypto:** TLS 1.2, Unterschriften, Prüfsummen, AES
- **esp_http_server, esp_https_server und esp_http_client:** Weboberfläche, Steckdose, Regallicht, Update-Quelle
- **NVS und FatFs:** Einstellungen und SD-Karte

Die festgelegten Versionen stehen in `firmware/dependencies.lock` und `webapp/package-lock.json`.

### In der Web-App

| Paket | Version | Wofür | Im Image |
|---|---|---|---|
| [Svelte](https://svelte.dev) | 5.63.0 | Oberfläche | ja |
| [Vite](https://vite.dev) | 8.4.5 | Bauen | nein |
| [vite-plugin-svelte](https://github.com/sveltejs/vite-plugin-svelte) | 7.3.3 | Svelte in Vite | nein |
| [vite-plugin-singlefile](https://github.com/richardtallent/vite-plugin-singlefile) | 2.3.4 | Alles in einer HTML-Datei | nein |
| [svelte-check](https://github.com/sveltejs/language-tools) | 4.8.1 | Prüft den Quelltext | nein |
| [TypeScript](https://www.typescriptlang.org) | 5.9.3 | Von svelte-check benötigt | nein |

Diagramme, Tabellen, Seitenwechsel und Übersetzung kommen ohne weitere Pakete aus.

Die Schrift ist [Inter](https://github.com/rsms/inter) 4.1, mit `tools/gen_webfont.sh` auf 28 KB verkleinert. Apple-Geräte behalten ihre Systemschrift und laden sie nicht.

### Für Spulwart geschrieben

Hinter diesen Teilen steckt keine Bibliothek:

- **NFC:** Treiber für den PN532, Lesen und Schreiben von NDEF, OpenSpool, OpenPrintTag
- **Waage:** Treiber für den HX711, Filter und Kalibrierung
- **Druckdateien:** FTPS-Client, ZIP-Verzeichnis, Verbrauch je Schicht aus dem G-Code. Das Entpacken erledigt eine Funktion im ROM des Chips
- **Drucker:** Deutung der Berichte, Befehle und Unterschriften, aufgesetzt auf die MQTT-Bibliothek
- **Steckdose und Regallicht:** die Schnittstellen von Shelly und WLED
- **WLAN über USB:** das offene Protokoll [Improv](https://www.improv-wifi.com/serial/)
- **Etiketten:** QR-Codes nach ISO/IEC 18004 im Browser. Für den Druck über Home Assistant berechnet `core/label` das ganze Etikett

## Quelltext

### Ordner

```text
firmware/
  main/                Anwendung: Dienste, Touch-Oberfläche, Web-Schnittstelle
    fonts/             zusätzliche Zeichen und große Ziffern für LVGL
    web/               Dateien, die ins Image eingebettet werden
  components/
    core/              Logik ohne Zugriff auf die Hardware, läuft auch am PC
    board/             Display, Touch, SD-Karte, alle Pin-Nummern
    hx711/             Treiber für die Waage
  partitions.csv       Aufteilung des Flash
  sdkconfig.defaults   Einstellungen von ESP-IDF, mit Begründung
  version.txt          Versionsnummer
webapp/
  src/views/           Seiten, Bereiche und Dialoge
  src/lib/             Logik, Texte, Zugriff auf die Schnittstelle
  tests/               Tests der Logik
installer/             Seite für die Installation über USB aus dem Browser (tools/install_page.py)
tests/                 Logik (core/), Touch-Oberfläche, Waage, Steckdose, Einstellungen und Update am PC
tools/                 Aufspielen, Generatoren, Prüfungen, Veröffentlichung
docker/run.sh          jeder Bauschritt in einem Container
docs/                  diese Dokumentation
```

### Schichten

- **`core`** entscheidet. Es ist reines C++ und kennt weder Tasks noch Netz noch Display. Die einzige Bibliothek darin ist ArduinoJson. Deshalb lassen sich die meisten Regeln am PC testen.
- **`main`** verbindet. Jeder Dienst hat eine eigene Datei, bei Bedarf einen eigenen Task, und benutzt die Regeln aus `core`.
- **`board` und `hx711`** sprechen mit der Hardware. Pin-Nummern stehen nur in `board.h`.

Oft gibt es an beiden Stellen Dateien mit demselben Namen: `core/plug.hpp` kennt die Anfragen und weiß, wann Ausschalten erlaubt ist, `main/plug.cpp` verschickt sie.

### Dienste in `firmware/main/`

| Dateien | Aufgabe |
|---|---|
| `main` | Reihenfolge beim Start, bestätigt eine neue Firmware |
| `state` | Gemeinsamer Zustand: ein Schreiber je Abschnitt, alle anderen bekommen Kopien |
| `settings`, `backup` | Einstellungen im NVS, verschlüsselte Sicherung, Export und Import |
| `net`, `https` | WLAN, Einrichtungsnetz, Name, Uhrzeit, eigenes Zertifikat |
| `improv` | WLAN über USB, von der Installationsseite aus. Läuft nur, solange kein Netz gespeichert ist |
| `printer` | Verbindung zu bis zu drei Druckern, Befehle |
| `ams`, `staging`, `slotset`, `bambu`, `cali` | Spulen den Fächern zuordnen, Einlegen und Entnehmen erkennen, Fächer einstellen, Bambu-Spulen, K-Werte |
| `usage`, `printjob`, `ftps` | Verbrauch: Druck und Nachschub von einer anderen Spule verfolgen, Druckdatei finden und lesen |
| `autodry` | Automatisch trocknen: Luftfeuchte aufzeichnen, nach der Freigabe oder nach Zeitplan zu feuchte AMS trocknen, dafür Steckdosen schalten. Läuft im Task `printer` |
| `care` | Trocknung je Spule: erkennt, wann ein AMS lange genug geheizt hat, und zählt die Zeit in trockener Luft |
| `inventory` | Spulen und Lagerorte im Arbeitsspeicher und im Flash |
| `history` | Verlauf je Spule: sammelt die Einträge aller Module im PSRAM, der Task `store` schreibt sie |
| `nfc`, `scale` | Leser und Waage. `core/weigh` entscheidet, ob ein Gewicht zur Spule passt, `core/health` erkennt Störungen von Leser und Waage |
| `spooltypes` | Eigene Spulenarten und bekannte Leergewichte |
| `plug`, `light`, `ha`, `labels` | Steckdose, Regallicht, Home Assistant, Etiketten an Home Assistant |
| `ui`, `i18n` | Touch-Oberfläche und ihre Texte |
| `web`, `web_*`, `apikeys` | Webserver, eine Datei je Gebiet der Schnittstelle, Zugriffsschlüssel |
| `ota`, `updater` | Firmware schreiben, Update von den Releases oder aus eigener Quelle |
| `events`, `weblog`, `diag`, `crash` | Ereignisliste, Konsolen-Log im PSRAM (64 KB) für die Web-App, Messung von Speicher und Rechenzeit, Absturzbericht, der den Neustart übersteht |
| `safemode` | Zählt schnelle Abstürze über Neustarts hinweg, startet danach nur das Nötigste oder die andere Version |

### Beispiel: Eine Spule einlegen

1. `nfc` liest den Tag und legt ihn in den gemeinsamen Zustand, `inventory` findet die Spule dazu.
2. `staging` merkt sie sich als die Spule, die du gerade in der Hand hast.
3. `printer` empfängt einen Bericht, in dem ein Fach neu belegt ist.
4. `staging` erkennt das Fach und lässt `ams` die Zuordnung speichern.
5. `slotset` schickt Material, Farbe, Temperaturen und Profil an den Drucker. Der nächste Bericht zeigt, ob er sie angenommen hat.

## Im Betrieb

### Tasks

Touch-Oberfläche, Leser und Waage laufen auf Kern 1, das WLAN und die meisten Netzdienste auf Kern 0. So reagiert das Display auch während einer Übertragung.

| Task | Kern | Priorität | Stack | Zweck |
|---|---|---|---|---|
| LVGL | 1 | 4 | 12 KB | Touch-Oberfläche |
| `nfc` | 1 | 4 | 6 KB, PSRAM | Leser |
| `scale` | 1 | 4 | 8 KB, PSRAM | Waage, 10 Werte je Sekunde |
| `store` | 1 | 2 | 4 KB | Inventar und Verlauf in den Flash schreiben |
| `usage` | 1 | 1 | 8 KB, PSRAM | Druckdateien, ein Task je Drucker |
| `printer` | 0 | 5 | 6 KB | Verbindung, ein Task je Drucker |
| MQTT | beliebig | 5 | 10 KB | Berichte empfangen, ein Task je Drucker |
| `prn_write` | beliebig | 4 | 12 KB, PSRAM | Befehle unterschreiben und senden |
| Webserver | 0 | 5 | 10 KB | Web-App und Schnittstelle |
| `ha` | 0 | 3 | 6 KB | Home Assistant, nur wenn ein Broker eingetragen ist, dazu ein eigener MQTT-Task |
| `plug` | 0 | 2 | 6 KB, PSRAM | Steckdosen, nur wenn eine eingerichtet ist |
| `light` | 0 | 3 | 6 KB, PSRAM | Regallicht, nur bei Gebrauch |
| `labels` | beliebig | 3 | 10 KB, PSRAM | Etiketten an Home Assistant, ab dem ersten Etikett |
| `improv` | beliebig | 3 | 5 KB | WLAN über USB, nur bis ein Netz gespeichert ist |
| `care` | 0 | 1 | 6 KB, PSRAM | Trocknung je Spule, ein Blick je Minute |
| `backup` | 0 | 2 | 6 KB | SD-Karte, nur wenn eine steckt |
| `ota`, `updater` | 0, die Suche beliebig | 4, beim Verbinden 0 | 8 KB | Nur während eines Updates oder der täglichen Suche danach |

ESP-IDF bringt eigene Tasks für WLAN, TCP/IP und Zeitgeber mit.

### Arbeitsspeicher

- **Interner Speicher ist knapp:** Dort liegen WLAN, TLS, die Bildpuffer und alle Stacks, die auf den Flash zugreifen. Gemessen an einem Gerät mit einem Drucker sind im Betrieb rund 150 KB frei, unter Last und beim Start nie weniger als 80 KB.
- **Der PSRAM nimmt den Rest:** Inventar, JSON-Dokumente, Objekte von LVGL, Druckdateien, Puffer für TLS und die festen Zwischenspeicher der Oberfläche (`psram.hpp`).
- **Tasks mit Stack im PSRAM greifen nie auf den Flash zu,** denn der PSRAM ist nicht erreichbar, während der Flash beschrieben wird.
- **Prozessor:** Im Leerlauf sind beide Kerne zu über 90 Prozent frei.
- **Wächter:** Kommt ein Kern 5 Sekunden lang nicht zur Ruhe, startet das Gerät neu. Lange Arbeiten am Flash und lange Berechnungen machen deshalb regelmäßig Pausen (`breathe.hpp`).

## Daten auf dem Gerät

| Ort | Inhalt | Format |
|---|---|---|
| NVS, Bereich `cfg` | Einstellungen, Zugangsdaten, Zertifikate | Schlüssel und Wert |
| NVS, Bereich `sess` | Anmeldungen, Zugriffsschlüssel, HTTPS-Zertifikat; in keiner Sicherung enthalten | Schlüssel und Wert |
| NVS, Bereiche `ams`, `usage`, `scale` | Zuordnung der Fächer, laufender Druck, Kalibrierung | Schlüssel und Wert |
| `/data/spools.jsonl` | Inventar, letzter vollständiger Stand | JSON-Zeilen |
| `/data/spools.log` | Änderungen seitdem | JSON-Zeilen |
| `/data/hist/` | Verlauf, eine Datei je Spule, höchstens 4 KB; in keiner Sicherung enthalten | Binär |
| `/data/web_*.json` | Gemerkte Ansichten, Slicer-Profile und Spulenarten der Web-App | JSON |
| SD-Karte, `spulwart/config.bak` | Sicherung der Einstellungen, verschlüsselt | JSON |
| SD-Karte, `spulwart/inventory.jsonl` | Sicherung des Inventars, lesbar | JSON-Zeilen |

Jede Änderung am Inventar hängt zuerst eine Zeile an das Protokoll an. Nach 200 Zeilen schreibt Spulwart einen neuen vollständigen Stand und leert das Protokoll. Fällt dazwischen der Strom aus, sind der letzte Stand und das Protokoll noch da. Möglich sind bis zu 1000 Spulen und 100 Lagerorte.

## Verbindungen im Netz

| Verbindung | Richtung | Protokoll | Schutz |
|---|---|---|---|
| Drucker, Berichte und Befehle | zum Drucker | MQTT, Port 8883 | TLS, Zugangscode |
| Drucker, Druckdateien | zum Drucker | FTPS, Port 990 | TLS, Zugangscode |
| Web-App und Schnittstelle | zu Spulwart | HTTP, Port 80 | Passwort oder Zugriffsschlüssel, auf Wunsch HTTPS auf Port 443 |
| Steckdose (Shelly) | zur Steckdose | HTTP | Passwort der Steckdose, unverschlüsselt |
| Regallicht (WLED) | zum Licht | HTTP | keiner |
| Home Assistant | zum Broker | MQTT, üblich Port 1883 | Benutzer und Passwort, unverschlüsselt |
| Etiketten | zu Home Assistant | HTTP oder HTTPS, Webhook | geheime Kennung in der Adresse, bei HTTPS verschlüsselt ohne Prüfung des Zertifikats |
| Name `spulwart.local` | im eigenen Netz | mDNS | keiner |
| Uhrzeit | zu `pool.ntp.org` | SNTP | keiner |
| Update | zu den Releases des Projekts bei GitHub oder zur Adresse, die du einträgst | HTTPS | TLS und Unterschrift |

Ins Internet führen nur die Uhrzeit und das Update: Einmal am Tag fragt das Gerät nach der neuesten Version (abschaltbar) und lädt sie, wenn du es sagst. Über sich selbst sendet es dabei nichts. Nutzungsdaten werden nirgendwohin gemeldet.

## Sicherheit

- **Passwort:** Gespeichert ist nur eine Prüfsumme mit Zufallswert (SHA-256, 10.000 Runden). Falsche Versuche führen zu wachsenden Wartezeiten, gezählt je Absender.
- **Erste Einrichtung:** Ohne Passwort ist die Web-App nur über das Einrichtungsnetz offen, dessen Passwort am Display steht. Kam das WLAN über USB, verlangt sie im Heimnetz den Code vom Display, bis ein Passwort festgelegt ist.
- **Anmeldungen und Zugriffsschlüssel:** Das Gerät speichert nur die Prüfsumme. Das Cookie ist für Skripte nicht lesbar und wird von fremden Seiten aus nicht mitgeschickt.
- **Anfragen, die etwas ändern,** brauchen eine zusätzliche Kopfzeile. Eine fremde Webseite kann sie in deinem Browser nicht auslösen.
- **Zugriffsschlüssel** dürfen nur die Pfade benutzen, die in `core/access.cpp` stehen. Alles andere ist gesperrt.
- **Zertifikat des Druckers:** Beim ersten Verbinden gemerkt. Ändert es sich, verbindet sich Spulwart erst wieder, wenn du es bestätigst.
- **Unterschriebene Befehle:** RSA mit SHA-256, mit dem Zertifikat und Schlüssel, die du selbst einträgst. Spulwart bringt keine mit. Kennt der Drucker das Zertifikat nach dem Einschalten noch nicht, schickt Spulwart es noch einmal und wiederholt den Befehl.
- **Sicherung:** AES-256-GCM. Auf der SD-Karte entsteht der Schlüssel aus Werten des Chips, beim Export aus deinem Passwort (PBKDF2, 100.000 Runden).
- **Update über das Netz:** Das Gerät spielt nur ein, was unterschrieben (ECDSA P-256) und neuer als die laufende Version ist: Releases mit dem Schlüssel des Projekts, dessen öffentlicher Teil eingebaut ist, eine eigene Quelle mit deinem Schlüssel. Das Log unter Einstellungen kann Adressen im Netz nennen. Lesen darf es, wer die Web-App öffnen darf, nie ein Zugriffsschlüssel.

> [!NOTE]
> Der Flash ist nicht verschlüsselt, und Secure Boot ist aus. Wer das Gerät in der Hand hat, kann WLAN-Passwort, Zugangscode und gespeicherte Schlüssel auslesen. Bevor du das Gerät weitergibst, tippe am Display auf **Einrichtung löschen**: Das löscht den ganzen Einstellungsbereich im Flash, auch frühere Werte. Versionen vor 0.35.4 haben sie nur als gelöscht markiert. Das Inventar und die in der Web-App gespeicherten Ansichten und Profile bleiben. Sollen auch sie und die Firmware weg, geht das über USB:
>
> ```bash
> .cache/venv/bin/esptool.py --chip esp32s3 --port /dev/ttyACM0 erase_flash
> ```

## Web-App

- **Eine Datei:** Vite packt Skript und Stil in eine einzige HTML-Datei von rund 587 KB. Gepackt belegt sie 187 KB im Image, und so liefert das Gerät sie auch aus.
- **Nichts von außen:** keine Schriften, Skripte oder Bilder von anderen Servern; auch die Schrift der Web-App kommt vom Gerät.
- **Aktuelle Werte:** Die Seite fragt sie regelmäßig ab, je nach Seite alle 1 bis 5 Sekunden, und pausiert, solange sie verdeckt ist. WebSockets gibt es nicht.
- **Schnittstelle:** JSON unter `/api/`. Der Teil, der eigenen Programmen offensteht, ist als OpenAPI 3.1 beschrieben; herunterladen kannst du die Beschreibung vom Gerät unter `/api/openapi.json`.
- **Spulenliste in Teilen:** `/api/spools?offset=0&limit=20` liefert eine Seite, `?since=<generation>` nur die Änderungen seit einer früheren Antwort. So lädt der Browser das Inventar einmal und danach nur einzelne Spulen; das Gerät kopiert nie die ganze Liste.

## Bauen und Testen

Alle Bauschritte laufen in Containern. Außer Docker muss nichts installiert sein.

| Schritt | Werkzeug |
|---|---|
| Firmware | Container `espressif/idf:v6.1.1` mit CMake, Ninja und ccache |
| Web-App | Container `node:22-alpine` |
| Tests im Browser | Container mit Playwright und Chromium |

`tests/all.sh` startet alles parallel:

| Test | Was er prüft |
|---|---|
| `core` | Logik am PC, mit Suche nach Speicherfehlern (AddressSanitizer, UBSan) |
| `display` | Die echte `ui.cpp` mit LVGL am PC: spielt Bedienungen durch und speichert Bilder |
| `scale` | Die echte `scale.cpp` mit einer simulierten Wägezelle |
| `plug` | Die echte `plug.cpp` gegen simulierte Shellys |
| `ha` | Die echte `ha.cpp` gegen einen simulierten Broker |
| `labels` | Die echte `labels.cpp` gegen ein simuliertes Home Assistant |
| `slots` | Die echten `ams.cpp`, `care.cpp`, `slotset.cpp` und `staging.cpp` mit einem simulierten Drucker: wie lange eine Spule zugeordnet bleibt, auch über einen Neustart |
| `settings` | Die echte `settings.cpp`: Nach dem Löschen der Einrichtung steht kein Passwort und kein Schlüssel mehr im Flash |
| `ota` | Die echte `ota.cpp` mit einem simulierten Flash: Das Image kommt Byte für Byte an, der Fortschritt läuft gleichmäßig |
| `web` | Bau, `svelte-check` und Tests der Logik der Web-App |
| `flows` | Abläufe im Browser gegen ein simuliertes Gerät |
| `firmware` | Bau ohne Warnungen des Compilers |
| `licenses` | Lizenzliste passt zum Image |
| `release` | Unterschrift von Updates und Prüfungen vor dem Veröffentlichen |

Die Tests am PC übersetzen nur, was sich geändert hat, die Logik einmal für alle (`tests/host.sh`). `tests/run.sh test_night` startet einzelne Tests der Logik; ein neuer Test meldet sich mit `TEST(name)` selbst an.
| `start_order` | Dienste starten in der richtigen Reihenfolge |

Wenn du selbst etwas ergänzt:

- **Eine neue Quelldatei** muss in die `CMakeLists.txt` ihres Ordners.
- **Texte** braucht es immer auf Deutsch und Englisch: `tools/add_fw_texts.py` für das Display, `tools/add_texts.py` für die Web-App.
- **Ein Pfad für Zugriffsschlüssel** gehört in `core/access.cpp` und `tools/gen_openapi.py`; ein Test vergleicht beide.
- **Eine neue Bibliothek** braucht `docker/run.sh licenses`, sonst schlägt der Test `licenses` fehl.
