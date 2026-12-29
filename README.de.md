[English](README.md) · **Deutsch**

# Spulwart

Spulwart führt Buch über dein Filament: ein kleines Display mit NFC-Leser und Waage, das neben dem 3D-Drucker steht. Es weiß, welche Spule in welchem AMS-Fach steckt, wie viel noch drauf ist und wo sie hingehört, wenn du sie herausnimmst.

![Display von Spulwart: Der Drucker druckt, 64 Prozent, Schicht 212 von 331, fertig um 18:45. Darunter zwei AMS mit Material und Restgewicht jeder Spule.](docs/de/img/d-printing.png)

- **[Anleitung](docs/de/guide.md):** verdrahten, aufspielen, einrichten und im Alltag benutzen
- **[Ablauf nach dem Scannen](docs/de/scan-flow.md):** jede Karte am Display, jede Eingabe und wohin sie führt
- **[Alle Funktionen](docs/de/features.md):** die vollständige Übersicht, mit Angabe, was am Gerät schon geprüft ist
- **[Leere Spulen](docs/de/empty-spools.md):** Leergewichte mit Bildern zum Wiedererkennen
- **[Technischer Aufbau](docs/de/architecture.md):** was im Image steckt, welche Bibliotheken benutzt werden, wie der Quelltext gegliedert ist

## So funktioniert es

| 1. Spule an den Leser halten | 2. Ins AMS stecken |
|---|---|
| ![Karte einer gescannten Spule: PLA Silk, Rest 640 Gramm, Regal, Platz 5.](docs/de/img/d-scanned.png) | ![Karte des Fachs A4: Spule 7 zugeordnet, Fach am Drucker eingestellt.](docs/de/img/d-loaded.png) |
| Das Display zeigt Material, Farbe, Rest und Platz im Regal. | Spulwart erkennt das Fach und stellt Material, Farbe und Temperatur am Drucker ein. |
| **3. Drucken** | **4. Herausnehmen und wiegen** |
| ![Karte des laufenden Drucks mit Restzeit, Pause, Stopp und Nach Druck aus.](docs/de/img/d-job.png) | ![Karte einer entnommenen Spule: Gewicht 1041 Gramm übernommen, Rest neu berechnet.](docs/de/img/d-weighed.png) |
| Der Verbrauch kommt aus der Druckdatei und wird jeder Spule einzeln abgezogen. | Auf die Waage legen genügt. Danach nennt das Display ihren Platz. |

## Dasselbe im Browser

Am Rechner und am Telefon siehst du den Drucker, bearbeitest Spulen und suchst im Inventar. Es gibt keine App zu installieren und kein Konto: Die Seite kommt vom Gerät selbst.

![Statusseite im Browser: laufender Druck mit Fortschritt, Steckdose und zwei AMS mit Restgewichten.](docs/de/img/w-status.png)

| Status | Inventar | Spule |
|---|---|---|
| ![Statusseite auf dem Telefon.](docs/de/img/w-phone-status.png) | ![Inventar auf dem Telefon.](docs/de/img/w-phone-inventory.png) | ![Eine Spule auf dem Telefon bearbeiten: Material, Farbe, Gewicht.](docs/de/img/w-phone-spool.png) |

## Was Spulwart übernimmt

- **[Inventar](docs/de/features.md#inventar):** Jede Spule mit Material, Marke, Farbe, Gewicht, Platz, Notiz und Verlauf. Suche mit Filtern, eigene Ansichten, Tabelle für Excel.
- **[NFC-Tags](docs/de/features.md#nfc-tags):** Ein Tag je Spule genügt zum Wiederfinden. Das Telefon öffnet mit demselben Tag die Seite der Spule.
- **[Waage](docs/de/features.md#waage):** Spule auflegen, Rest ablesen. Das Leergewicht bestimmt Spulwart bei einer vollen Spule selbst.
- **[Lagerorte](docs/de/features.md#lagerorte):** Regale mit Ebenen und nummerierten Plätzen, Kisten ohne Nummern. Beim Einlagern kommt ein Vorschlag.
- **[Drucker und AMS](docs/de/features.md#drucker-und-ams):** Fortschritt, Restzeit, Temperatur und Feuchte der AMS, Meldungen des Druckers mit QR-Code zur Beschreibung.
- **[Trocknen](docs/de/guide.md#automatisch-trocknen):** Spulwart beobachtet die Feuchte in jedem AMS und trocknet, was zu feucht ist, nach deiner Freigabe oder nach Zeitplan.
- **[Steckdose](docs/de/features.md#steckdose):** Drucker über einen Shelly einschalten und nach dem Druck von selbst ausschalten, sobald die Düse kalt ist.
- **[Anbindung](docs/de/features.md#anbindung):** Home Assistant über MQTT, Zugriffsschlüssel für eigene Programme, Beschreibung der Schnittstelle als OpenAPI.
- **[Sicherung und Update](docs/de/features.md#sicherung-und-update):** Einstellungen und Inventar landen von selbst auf der SD-Karte. Neue Firmware meldet das Gerät, installiert wird sie erst auf deinen Klick.

## Was du dafür brauchst

Ein fertiges Display-Modul, zwei kleine Platinen und eine Wägezelle. Leser und Waage sind nicht Pflicht: Inventar, Drucker und Verbrauch gehen auch ohne sie. [So wird es verdrahtet](docs/de/guide.md#1-verdrahten)

| Teil | Wofür |
|---|---|
| WT32-SC01 Plus | Display mit Touch (3,5 Zoll, 480 × 320) und ESP32-S3, 16 MB Flash, 2 MB PSRAM |
| PN532 | NFC-Leser für die Tags von Spulen und Lagerorten |
| HX711 mit Wägezelle | Waage |
| NFC-Tags NTAG213, 215 oder 216 | einer je Spule, bis zu drei sind möglich |
| microSD-Karte (nach Wunsch) | automatische Sicherung |
| Drucker von Bambu Lab mit AMS | erprobt mit dem H2C |

## Bleibt im eigenen Netz

Spulwart spricht direkt mit dem Drucker, nicht mit einer Cloud. Ins Internet geht das Gerät nur für die Uhrzeit und für neue Firmware: Einmal am Tag fragt es bei GitHub nach, das lässt sich abschalten. Benutzt du die Bilder leerer Spulen, lädt dein Browser sie ebenfalls von GitHub.

## Stand der Dinge

Spulwart läuft im Alltag an einem Bambu Lab H2C. Einiges ist fertig gebaut und am PC geprüft, aber noch nicht am Gerät, etwa mehrere Drucker, das Regallicht und Home Assistant. In der [Übersicht aller Funktionen](docs/de/features.md) steht das jeweils dabei.

## Bauen

Nur nötig, wenn du etwas ändern willst: Die fertige Firmware liegt auf der [Release-Seite](https://github.com/TravisWilder/spulwart/releases). Zum Selberbauen brauchst du Docker (arm64 oder amd64).

```bash
docker/run.sh build
```

Das Ergebnis ist `firmware/build/spulwart.bin`. Der erste Aufruf lädt das Image `espressif/idf:v6.1.1` (rund 13 GB) und die Bibliotheken.

## Aufspielen

- **Das erste Mal über USB:** im Browser auf der [Installationsseite](https://traviswilder.github.io/spulwart/) _(am Gerät noch nicht geprüft)_ oder auf der Kommandozeile, siehe [Schritt 2 der Anleitung](docs/de/guide.md#2-firmware-aufspielen).
- **Danach** im Browser unter Einstellungen → Update: Das Gerät holt die neue Version selbst, oder du lädst eine Datei hoch, die `.bin` von der [Release-Seite](https://github.com/TravisWilder/spulwart/releases) oder deine eigene `firmware/build/spulwart.bin`. Auf der Kommandozeile: `tools/upload_ota.sh <Datei>`.

## Testen

```bash
tests/all.sh
```

Baut und prüft alles parallel: Logik und Display am PC, die Weboberfläche, die Steckdose gegen simulierte Shellys und Abläufe im Browser gegen eine simulierte Schnittstelle des Geräts.

## Ordner

| Pfad | Inhalt |
|---|---|
| `docs/` | Anleitung, Funktionen, leere Spulen und technischer Aufbau auf Deutsch und Englisch, mit Bildern |
| `firmware/main/` | Anwendung: Netz, Drucker, AMS, NFC, Waage, Verbrauch, Web-Schnittstelle, Display |
| `firmware/components/core/` | Logik ohne Zugriff auf die Hardware, läuft auch in den Tests |
| `firmware/components/board/` | Hardware-Schicht, alle Pin-Nummern |
| `webapp/` | Weboberfläche (Svelte), in die Firmware eingebaut |
| `installer/` | Seite für die Installation über USB aus dem Browser |
| `tests/` | Tests |
| `tools/` | Aufspielen, Schriften, Texte, Prüfungen |
| `.cache/` | Zwischenspeicher beim Bauen (nicht einchecken) |

Kommentare und Meldungen im Quelltext sind Englisch. Mehr zu Modulen, Tasks, Speicher und Bibliotheken steht im [technischen Aufbau](docs/de/architecture.md).

## Dank und Quellen

**[SpoolEase](https://www.spoolease.io/)** ([Quelltext auf GitHub](https://github.com/yanshay/SpoolEase)) ist das Vorbild für Spulwart. Die Idee, ein Display mit NFC-Leser und Waage neben das AMS zu stellen, stammt von dort, ebenso der Aufbau: Display-Modul, Leser und Waage sind verdrahtet wie beim SpoolEase Duo. Die [Bauanleitung des Duo](https://www.spoolease.io/docs/build-setup/duo-build) (Englisch) zeigt, wie die Teile zusammenkommen. Vielen Dank an alle, die daran arbeiten! Die Software von Spulwart ist neu geschrieben und enthält keinen Code aus SpoolEase. Wer von SpoolEase kommt, kann [sein Inventar mitnehmen](docs/de/guide.md#aus-spoolease-übernehmen).

Dass Spulwart den Drucker versteht, liegt an Projekten, die dessen Protokoll öffentlich beschreiben. Übernommen sind nur Fakten, kein Code:

- **[Open Bamboo Networking](https://github.com/ClusterM/open-bamboo-networking):** Aufbau der unterschriebenen Befehle an den Drucker
- **[OpenBambuAPI](https://github.com/Doridian/OpenBambuAPI):** Meldungen und Befehle des Druckers
- **[ha-bambulab](https://github.com/greghesp/ha-bambulab)** und **[bambino](https://github.com/vena/bambino):** Einzelheiten zu den H2-Druckern, zum AMS und zum Trocknen
- **[RFID-Tag-Guide](https://github.com/Bambu-Research-Group/RFID-Tag-Guide):** Aufbau der Tags an Bambu-Spulen
- **[OpenPrintTag](https://github.com/OpenPrintTag/openprinttag-specification):** das offene Tag-Format von Prusa Research
- **[Improv Wi-Fi](https://www.improv-wifi.com/serial/):** das offene Protokoll, mit dem die Installationsseite das WLAN über USB einträgt
- **[hass-niimbot](https://github.com/eigger/hass-niimbot):** wie Home Assistant Etiketten auf dem Niimbot B1 druckt

Ideen für das Wiegen und die Trocknung je Spule stammen von **[SpoolmanScale](https://github.com/Niko11111/SpoolmanScale)**: nachfragen, wenn ein Gewicht nicht passt, Rückgängig, das Gewicht des Beutels, die Ampel fürs Trocknen, der zweite Tag, das Ansehen eines Tags und die Etiketten. Übernommen sind nur die Ideen, weder Code noch Texte.

## Mit Hilfe von KI entstanden

Quelltext, Tests und Dokumentation von Spulwart sind mit Hilfe künstlicher Intelligenz (KI) entstanden. In der [Übersicht aller Funktionen](docs/de/features.md) steht, was am echten Gerät noch nicht geprüft ist.

## Lizenz

Der Quelltext ist einsehbar, aber nicht für jeden Zweck frei: Spulwart steht unter der [PolyForm Noncommercial License 1.0.0](LICENSE). Du darfst es für nicht kommerzielle Zwecke benutzen, ändern und weitergeben, aber nicht verkaufen. Die eingebauten Bibliotheken und Schriften behalten ihre eigenen Lizenzen, siehe [THIRD-PARTY.txt](THIRD-PARTY.txt); das Gerät zeigt sie unter `/licenses`. Kommt eine Bibliothek dazu, erneuert `docker/run.sh licenses` die Liste.

## Auf eigenes Risiko

- **Keine Gewähr.** Drucker und AMS heizen. Lass Drucken und Trocknen nicht unbeaufsichtigt laufen, auch wenn Spulwart beides aus der Ferne steuern und die Steckdose schalten kann.
- **Ein privates Projekt,** kein Produkt von Bambu Lab, Shelly oder SpoolEase. Deren Namen gehören ihren Inhabern und stehen hier nur, um zu sagen, womit Spulwart zusammenarbeitet.
- **Schreibzugriff mit Zertifikat und das Lesen von Bambu-Tags** sind von Bambu Lab nicht freigegeben; beides kann gegen dessen Nutzungsbedingungen verstoßen. Spulwart bringt dafür keine Schlüssel mit. Der von Bambu Lab vorgesehene Weg ist der Entwicklermodus des Druckers, der kein Zertifikat braucht. Bitte schreib keine Schlüssel in Fehlerberichte oder Beiträge.

Alle Bilder zeigen erfundene Daten.
