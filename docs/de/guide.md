[Überblick](../../README.de.md) · **Anleitung** · [Funktionen](features.md) · [Technischer Aufbau](architecture.md) · [English](../en/guide.md)

# Anleitung

Von den Einzelteilen bis zur ersten gewogenen Spule. Steht das Gerät schon, beginne bei [Schritt 3](#3-ins-wlan-bringen); läuft es schon, bei [Schritt 8](#8-der-tägliche-ablauf).

**Inhalt**

- [1 Verdrahten](#1-verdrahten)
- [2 Firmware aufspielen](#2-firmware-aufspielen)
- [3 Ins WLAN bringen](#3-ins-wlan-bringen)
- [4 Drucker verbinden](#4-drucker-verbinden)
- [5 Waage kalibrieren](#5-waage-kalibrieren)
- [6 Lagerorte anlegen](#6-lagerorte-anlegen)
- [7 Spulen anlegen](#7-spulen-anlegen)
- [8 Der tägliche Ablauf](#8-der-tägliche-ablauf)
- [9 Verbrauch zählen](#9-verbrauch-zählen)
- [10 Steckdose und andere Zusätze](#10-steckdose-und-andere-zusätze)
- [11 Sichern und aktualisieren](#11-sichern-und-aktualisieren)
- [12 Wenn etwas klemmt](#12-wenn-etwas-klemmt)

## 1 Verdrahten

Der NFC-Leser kommt an den 8-poligen Erweiterungsstecker, die Waage an den 7-poligen Debug-Stecker. Verbinde nach den Namen der Signale, nicht nach den Farben der Kabel. Zieh vorher das USB-Kabel ab.

Die Verdrahtung ist dieselbe wie beim SpoolEase Duo. Dessen [Bauanleitung](https://www.spoolease.io/docs/build-setup/duo-build) (Englisch) zeigt auch, wie die Teile in ein Gehäuse kommen; für Spulwart gelten daraus nur Verdrahtung und Zusammenbau, nicht die Schritte zur Software.

![Schaltplan: PN532 am 8-poligen Stecker, HX711 am 7-poligen Stecker des WT32-SC01 Plus, Wägezelle am HX711. Dieselben Angaben stehen in den Tabellen darunter.](img/wiring.svg)

### NFC-Leser PN532 am 8-poligen Stecker

| Pin | WT32-SC01 Plus | PN532 |
|---|---|---|
| 1 | 5 V | VCC |
| 2 | GND | GND |
| 3 | GPIO 10 | SS (CS) |
| 4 | GPIO 11 | MOSI |
| 5 | GPIO 12 | MISO |
| 6 | GPIO 13 | SCK |
| 7 | GPIO 14 | IRQ |

Der PN532 muss auf SPI stehen. Dafür hat das Modul zwei kleine Schalter; welche Stellung SPI ist, steht auf der Platine. Prüfe auch, ob dein Modul 5 V verträgt. Die Signale arbeiten mit 3,3 V.

### Waage HX711 am 7-poligen Stecker

| Pin | WT32-SC01 Plus | HX711 |
|---|---|---|
| 2 | 3,3 V | VCC |
| 3 | GPIO 43 | SCK |
| 4 | GPIO 44 | DT |
| 7 | GND | GND |

> [!NOTE]
> Pin 1 des Debug-Steckers führt 5 V, Pin 2 führt 3,3 V. Am Erweiterungsstecker ist Pin 2 dagegen GND. Die Kabel der beiden Stecker lassen sich also nicht tauschen.

### Wägezelle am HX711

Rot an E+, schwarz an E−, weiß an A−, grün an A+. Zeigt die Waage beim Auflegen weniger statt mehr an, gleicht das die Kalibrierung in Schritt 5 aus.

## 2 Firmware aufspielen

Das erste Mal geht es über USB, danach über WLAN in der Web-App. Es gibt zwei Wege:

- **Im Browser:** Schließe das Gerät per USB an, öffne die [Installationsseite](https://traviswilder.github.io/spulwart/) und wähle **Erste Installation**. Damit wird das ganze Gerät gelöscht. Du brauchst dafür nur Chrome, Edge oder Firefox am Rechner. Danach trägst du dort auch gleich dein WLAN ein, siehe [Schritt 3](#3-ins-wlan-bringen). _(am Gerät noch nicht geprüft)_
- **Auf der Kommandozeile:** wie unten beschrieben. Nur so kannst du vorher die alte Firmware sichern. Du brauchst einen Rechner mit Linux oder macOS, Python 3 und dieses Repo (**Code → Download ZIP** oder `git clone`). Alle Befehle gibst du in seinem Hauptordner ein.

### Firmware holen

Lade `spulwart-<version>.zip` von der [Release-Seite](https://github.com/TravisWilder/spulwart/releases) und entpacke die Datei im Hauptordner. Danach hast du einen Ordner `spulwart-<version>` mit allem, was das Gerät braucht.

### Oder selbst bauen

Dafür brauchst du Docker.

```bash
docker/run.sh build
```

Das Ergebnis liegt in `firmware/build/`. Der erste Aufruf lädt die Entwicklungsumgebung (rund 13 GB) und dauert entsprechend.

### Werkzeug zum Aufspielen einrichten

```bash
python3 -m venv .cache/venv
.cache/venv/bin/pip install "esptool<5"
```

### Vorhandenen Inhalt sichern

War vorher eine andere Firmware auf dem Gerät, sichere den ganzen Speicher. Nur damit kommst du später zurück.

```bash
.cache/venv/bin/esptool.py --chip esp32s3 --port /dev/ttyACM0 \
  read_flash 0x0 0x1000000 sicherung.bin
```

Die Datei enthält auch WLAN-Name und Passwort. Gib sie nicht weiter.

### Aufspielen

`spulwart-*/` steht für den entpackten Ordner. Hast du die Firmware selbst gebaut, nimm stattdessen `firmware/build`.

```bash
# nur prüfen, schreibt nichts
.cache/venv/bin/python tools/flash_app.py --full spulwart-*/ --dry-run

# schreiben
.cache/venv/bin/python tools/flash_app.py --full spulwart-*/
```

Einen anderen Anschluss gibst du mit `--port` an. Das Werkzeug prüft jeden geschriebenen Teil und startet das Gerät neu.

> [!NOTE]
> Beim ersten Aufspielen mit `--full` gehen alle Einstellungen der alten Firmware verloren.

## 3 Ins WLAN bringen

Es gibt zwei Wege. Nach der Installation im Browser ist der erste der kürzere.

### Über USB, auf der Installationsseite

_(am Gerät noch nicht geprüft)_

1. Ist die Installation fertig, klicke auf **Next**. Die Seite zeigt nach einigen Sekunden die Netze in der Nähe.
2. Wähle deines aus, gib das Passwort ein und klicke auf **Connect**. Die Seite schickt beides nur über das USB-Kabel an das Gerät.
3. Klicke auf **Visit Device**. Spulwart öffnet sich im Browser, und du legst als Erstes ein Passwort für die Weboberfläche fest.

Hast du den Schritt übersprungen, klicke auf der Installationsseite noch einmal auf **Installieren** und wähle **Connect to Wi-Fi** statt einer neuen Installation. Das geht, solange noch kein WLAN eingetragen ist.

Bis das Passwort festgelegt ist, zeigt das Display einen QR-Code und einen Code aus acht Zeichen. Nur damit lässt sich die Einrichtung öffnen, falls du **Visit Device** nicht nutzt. So kann niemand sonst in deinem Netz das Gerät übernehmen.

![Display nach dem Verbinden über USB: QR-Code, Adresse und Code für die Einrichtung.](img/d-finish.png)

### Mit dem Telefon

1. Scanne den QR-Code auf dem Display mit dem Telefon. Es verbindet sich mit dem WLAN, das Spulwart zum Einrichten aufspannt. Name und Passwort stehen auch daneben.
2. Öffne im Browser `http://192.168.4.1`.
3. Lege zuerst ein Passwort für die Weboberfläche fest (8 bis 64 Zeichen).
4. Trage dein WLAN ein und wähle die Zeitzone. Den Drucker kannst du gleich mit eintragen oder später.
5. Tippe auf **Speichern**. Das Gerät startet neu und verbindet sich.

![Display bei der Einrichtung mit QR-Code, Netzname und Passwort.](img/d-setup.png)

Ab jetzt erreichst du Spulwart im eigenen Netz unter `http://spulwart.local`. Den Namen kannst du unter **Einstellungen → Netzwerk** ändern. Findet das Gerät dein WLAN 60 Sekunden lang nicht, erscheint die Einrichtung von selbst wieder.

Sprache, Helligkeit und die Zeit, nach der das Display ausgeht, stellst du am Gerät über das Zahnrad unter **Display** ein oder im Browser unter **Einstellungen → Allgemein** in den Tabs **Display** und **Sprache**. Hängt das Gerät über Kopf, dreht **Drehen** das Bild um 180 Grad.

Ist das Display dunkel, schaltet der erste Tipp es nur ein und löst nichts aus.

Eine Karte, die von selbst erscheint, etwa nach dem Scannen, schließt sich auch von selbst: die Karte einer Spule 30 Sekunden, nachdem du sie vom Leser genommen hast. Jede Berührung verlängert die Zeit. Solange du etwas auswählst, bleibt die Karte offen.

![Einstellungen am Display: vier Kacheln für Display, Waage, Netzwerk und Gerät, jede mit ihrem Zustand.](img/d-settings.png)

## 4 Drucker verbinden

1. Suche am Drucker in den Einstellungen Seriennummer, Zugangscode und Netzwerkadresse heraus. Gib ihm im Router am besten eine feste Adresse.
2. Trage alles unter **Einstellungen → Drucker → Drucker hinzufügen** ein und speichere.
3. Der Punkt neben „Spulwart“ wird grün, auf der Seite **Status** erscheinen Drucker und AMS.

Beim ersten Verbinden merkt sich Spulwart das Zertifikat des Druckers. Meldet es später „Zertifikat geändert“, prüfe erst, ob das einen Grund hat, zum Beispiel ein Zurücksetzen des Druckers. Dann hilft **Neu lernen**.

### Schreibzugriff, wenn du ihn möchtest

Zum Lesen reicht der Zugangscode. Damit Spulwart auch Fächer einstellen, trocknen und den Druck steuern darf, gibt es zwei Wege. Unter **Einstellungen → Drucker → Alle Drucker** steht beim **Drucker-Schreibzugriff**, was dein Drucker verlangt.

- **Entwicklermodus:** der von Bambu Lab vorgesehene Weg. Schalte am Drucker unter **Einstellungen → Nur LAN** erst „Nur LAN“ und dann den Entwicklermodus ein. Spulwart erkennt ihn von selbst und braucht kein Zertifikat. Dafür entfallen Bambu Cloud und Handy-App, und für den Schutz im Netz sorgst du selbst. _(am Gerät noch nicht geprüft)_
- **Zertifikat:** Der Drucker bleibt an der Cloud und nimmt nur unterschriebene Befehle an. Dafür trägst du Zertifikat, Schlüssel und nach Wunsch die Sperrliste deines eigenen Bambu Studio ein. Spulwart bringt keinen Schlüssel mit und zeigt gespeicherte nie wieder an.

> [!WARNING]
> **Zertifikat auf eigenes Risiko:** Bambu Lab hat diesen Weg nicht freigegeben. Er kann gegen die Nutzungsbedingungen von Bambu Lab verstoßen, und ein Firmware-Update des Druckers kann ihn beenden. Alles Lesen funktioniert auch ohne ihn. Gib den Schlüssel nie weiter.

Mit **Werte zurückschreiben** prüfst du den Zugriff. Der Test schreibt die vorhandenen Werte eines Fachs unverändert zurück.

![Einstellungen für den Drucker im Browser mit Name, Adresse, Seriennummer und Zugangscode.](img/w-printer.png)

## 5 Waage kalibrieren

Einmal nach dem Einbau. Du brauchst ein bekanntes Gewicht, am besten 500 g oder mehr; eine volle Getränkeflasche, vorher auf der Küchenwaage gewogen, genügt.

1. Tippe unten am Display auf die Anzeige der Waage und dann auf **Kalibrieren**.
2. Räume die Waage leer und tippe auf **Nullpunkt**.
3. Lege das Gewicht auf, gib es in Gramm ein und tippe auf den Haken.
4. Nimm das Gewicht ab und lege es wieder auf. Zeigt die Waage erst 0 g und dann dein Gewicht, tippe auf **Passt**, sonst auf **Nochmal**.

Im Browser geht dasselbe unter **Einstellungen → Waage**. Steht später bei leerer Waage nicht 0, genügt **Tara**.

![Kalibrieren am Display mit Knopf Nullpunkt und Ziffernfeld.](img/d-calibrate.png)

## 6 Lagerorte anlegen

Im Browser unter **Lager → Neuer Ort**. Ein Regal bekommt so viele Plätze, wie es Fächer hat; eine Kiste bekommt 0 Plätze und hat dann keine Nummern. Neue Orte stehen am Ende; unter **Lager → Anordnen** ordnest du sie, wie du willst.

Mit einem NFC-Tag für den Ort räumst du viele Spulen auf einmal ein: erst den Tag des Orts an den Leser des Geräts halten, dann eine Spule nach der anderen. Jede bekommt ihren eigenen oder den nächsten freien Platz. **Fertig** beendet das Einräumen, sonst endet es 60 Sekunden nach dem letzten Scan.

**Wohin mit dem Tag?** Gescannt wird er am Gerät, und jeder Ort kann nur einen haben:

- **Das Gerät steht beim Regal:** Kleb den Tag ans Regal, wenn du ihn von dort an den Leser halten kannst.
- **Das Regal steht woanders:** Bewahre den Tag neben dem Gerät auf, zum Beispiel als beschriftete Karte, eine je Ort.
- **Nur fürs Telefon:** Ein beschriebener Tag am Regal öffnet den Ort im Browser, wenn das Telefon in deinem WLAN ist. Einräumen kannst du damit nicht.

**Tag eintragen:** Öffne unter **Lager** den Ort mit dem Stift oben rechts, halte den Tag an den Leser, wähle **Gescannten Tag übernehmen** und speichere. Fürs Telefon öffnest du den Ort danach noch einmal, während der Tag am Leser liegt, und wählst **Tag beschreiben**.

Ohne Tag geht es auch: Spule scannen, am Display **Einlagern** antippen und den Ort wählen.

![Karte des Lagerorts Regal mit belegten und freien Plätzen.](img/d-location.png)

### Räume, Regale und Ebenen

Orte lassen sich ineinander legen. Ein Beispiel mit einem Regal im Keller, das auf jeder Ebene links, in der Mitte und rechts Platz hat:

1. Lege den Raum an: **Lager → Neuer Ort**, Name „Keller“, Art **Raum**.
2. Lege das Regal an: Name „Keller Regal“, **Liegt in** „Keller“, Art **Regal**. Über das Plus neben einem Ort kommt der nächste gleich dort hinein.
3. Lege in das Regal die Ebenen, zum Beispiel „Keller Regal oben“, und in jede Ebene ihre Orte: „Keller Regal oben links“ und so weiter.
4. Gibt es die Orte schon, öffne **Lager → Anordnen**. Ziehen nach oben oder unten ändert die Reihenfolge, nach rechts oder links, worin ein Ort liegt. Die Pfeile können dasselbe. Was in einem Ort liegt, kommt mit.

![Lagerseite: der Raum Keller, darin das Regal mit den Ebenen oben und unten, jede mit links, Mitte und rechts.](img/w-shelf.png)

Gut zu wissen:

- **Spulen** liegen nur in Orten, die nicht weiter unterteilt sind. In einen Ort mit Spulen lässt sich nichts hineinlegen.
- **Namen** kommen nur einmal vor. Auf der Lagerseite entfällt der Teil, den der Ort darüber schon nennt: „Keller Regal links“ in „Keller Regal“ heißt dort „links“. Überall sonst steht der ganze Name.
- **Umbenennen** ändert nur diesen einen Ort. Heißt das Regal danach anders als am Anfang der Namen darin, stehen diese wieder vollständig da.
- **Spalten:** Zwei bis vier Orte stehen von selbst in einer Reihe. Mit dem Stift am Ort darüber legst du eine andere Zahl fest.
- **Löschen:** Die Orte darin rücken eine Stufe nach oben, ihre Spulen bleiben, wo sie sind.

## 7 Spulen anlegen

### Am Gerät, mit einem neuen Tag

1. Klebe einen NFC-Tag auf die Spule und halte ihn an den Leser.
2. Tippe auf **Neue Spule**.
3. Wähle das Material und ergänze den Rest später im Browser. Steckt die Spule schon im AMS, tippe auf **Aus einem AMS-Fach** und dann auf ihr Fach: Material und Farbe kommen von dort. Vertippt? **Rückgängig** steht gleich danach oben auf der Karte.
4. Lege die Spule auf die Waage. Fehlt ihr Leergewicht, fragt Spulwart, ob sie neu oder [schon angebrochen](#angebrochene-spulen) ist. Bei einer neuen, vollen rechnet es das Leergewicht aus.
5. **Tag beschreiben** speichert Adresse und Angaben auf dem Tag. Bei einem leeren Tag steht der Knopf auf der Karte der Spule, sonst unter **Tag ansehen**. Danach öffnet auch das Telefon damit die Seite der Spule.

Nach dem Anlegen fragt das Display nach dem Tag auf der anderen Seite. Hat die Spule nur einen, tippe auf **Fertig** oder scanne gleich die nächste Spule: Bei einem unbekannten Tag fragt Spulwart, ob er zur selben Spule gehört oder zu einer anderen. _(am Gerät noch nicht geprüft)_

![Neue Spule am Display anlegen: das Material wählen, eine vorhandene Spule als Vorlage nehmen oder die Angaben aus einem AMS-Fach.](img/d-new-spool.png)

### Im Browser

**Inventar → Neue Spule**. Pflicht ist nur das Material. Gleiche, unbenutzte Spulen legst du als Vorrat in einer Zeile an und teilst später eine ab, wenn du sie brauchst. In einem Regal mit Plätzen nimmt der Vorrat so viele Plätze nebeneinander, wie er Spulen hat; du gibst nur den ersten an. Die abgeteilte Spule behält den letzten davon. **Abteilen** fragt vorher nach, denn die Spule ist danach angelegt, auch wenn du ihr Fenster abbrichst.

![Fenster einer Spule: Filament, Gewicht mit Rechenweg und Datum des letzten Trocknens.](img/w-spool.png)

### Aus SpoolEase übernehmen

Stecke die alte SD-Karte ein und öffne **Einstellungen → Sicherung → Von SpoolEase übernehmen**. Du siehst erst eine Vorschau. Schon übernommene Spulen werden übersprungen, die Dateien auf der Karte bleiben, wie sie sind.

## 8 Der tägliche Ablauf

Zum Nachschlagen: Jede Karte am Display, jede Eingabe und wohin sie führt, steht unter [Ablauf nach dem Scannen](scan-flow.md).

### Spule einlegen

1. Halte die Spule an den Leser.
2. Stecke sie innerhalb von zwei Minuten in ein leeres Fach. Mehr ist nicht zu tun: Spulwart erkennt das Fach und stellt es mit Schreibzugriff auch am Drucker ein.

Andersherum geht es auch: erst das Fach antippen, dann die Spule scannen. Für ein AMS HT, in dem die Spule nicht eingefädelt ist, und für externe Spulen gibt es auf der Karte der Spule **Fach wählen**. Hast du dabei eine andere Spule ersetzt, holt **Rückgängig** sie zwei Minuten lang zurück. Ohne Tag wählst du sie über **Spule wählen** oder im Browser auf der Seite **Status**: Ein Fach ohne Spule tippst du an, bei einem belegten nimmst du den kleinen Knopf rechts oben an der Spule.

### Spule herausnehmen

1. Zieh sie heraus. Ihre Karte erscheint von selbst.
2. Lege sie auf die Waage. Das Gewicht wird übernommen, sobald es ruhig steht. Steht dort **Auf der Waage liegt noch Spule 5**, nimm erst diese ab.
3. Tippe auf **Einlagern**. Das Display schlägt den Ort vor und zeigt danach groß die Nummer des Platzes.

![Spule 2 eingelagert: Regal, Platz 4.](img/d-stored.png)

### Angebrochene Spulen

_(am Gerät noch nicht geprüft)_

Was auf einer angebrochenen Spule noch drauf ist, weiß Spulwart erst, wenn es ihr Leergewicht kennt. Lege sie auf die Waage und scanne sie: Das Gewicht wird gespeichert, danach fragt Spulwart **neu oder angebrochen**.

- **Du hast schon eine leere Spule dieser Marke gewogen:** Spulwart schlägt deren Leergewicht vor, ein Tipp genügt.
- **Du hast noch keine leere:** Wähle **Später**. Sobald die erste Spule der Marke leer ist und du sie mit **Spule ist leer** wiegst, bietet Spulwart an, das Leergewicht bei allen anderen nachzutragen. Im Browser steht das Angebot über dem Inventar.
- **Du erkennst sie auf einem Bild:** Die [Liste leerer Spulen](empty-spools.md) zeigt Fotos mit Leergewichten; fehlt einer Spule das Leergewicht, führt im Browser ein Link dorthin. Unter **Einstellungen → Waage → Spulenarten** legst du mit **Bild wählen** eine Art daraus an, Name und Leergewicht kommen mit. Im Fenster der Spule nimmst du sie danach mit **Spulenart nach Bild wählen**.
- **Du willst es gleich wissen:** Öffne die Spule im Browser und wähle **Mit dem Lineal schätzen**. Miss den Durchmesser von Rand, Filament und Kern; Spulwart sagt dir auch, wie weit es danebenliegen kann. Am genauesten wird es mit einer fast leeren Spule.

![Fenster einer Spule ohne Leergewicht: vier Spulenarten als Bilder zum Antippen, jede mit Name und Leergewicht.](img/w-types.png)

Geschätzte Werte tragen das Zeichen „≈“. Ein gewogenes Leergewicht ersetzt sie.

### Das Gewicht passt nicht

Ist die Spule schwerer als erwartet, speichert Spulwart nicht, sondern fragt nach:

- **Mit Beutel:** Du hast sie samt Beutel oder Dose gewogen. Spulwart zieht dieses Gewicht ab. Was dein Beutel mit Trockenmittel wiegt, trägst du einmal im Browser unter **Einstellungen → Waage** ein.
- **Andere Spule:** Auf der Waage liegt nicht die Spule, die du gescannt hast. Gib ihre Nummer ein oder scanne ihren Tag.
- **Trotzdem speichern:** Das Gewicht stimmt, die alte Angabe war falsch.

Nimmst du die Spule einfach ab, wird nichts gespeichert. Ab wie viel Gramm Spulwart fragt, stellst du ebenfalls unter **Einstellungen → Waage** ein.

![Rückfrage am Display: Die Spule ist schwerer als erwartet und wurde nicht gespeichert.](img/d-heavy.png)

Hast du dich erst nach dem Speichern geirrt, tippe auf **Rückgängig**; auf der Karte einer Spule findest du es hinter **Ändern** neben dem Gewicht. Das geht bis zum nächsten Wiegen, auch im Browser.

### Etiketten drucken

_(am Gerät noch nicht geprüft)_

Öffne eine Spule im Browser und klicke auf **Etikett**, oder im Inventar auf **Etiketten** für alle Spulen der gezeigten Liste. Wähle Papier, Größe und was darauf stehen soll; die Vorschau zeigt das Ergebnis. Stelle im Druckfenster dieselbe Papiergröße ein, dazu keine Ränder und 100 Prozent. Ist ein A4-Bogen schon angebrochen, trägst du ein, wie viele Etiketten fehlen.

Der QR-Code enthält die Adresse der Spule in deinem Netz. Änderst du den Namen des Geräts, stimmen alte Etiketten nicht mehr.

### Etiketten über Home Assistant drucken

_(am Gerät noch nicht geprüft)_

Betreibst du Home Assistant und einen Etikettendrucker Niimbot B1, druckt Spulwart ohne Druckfenster, auch vom Display aus. Home Assistant braucht dafür die Integration [hass-niimbot](https://github.com/eigger/hass-niimbot) und Bluetooth in der Nähe des Druckers, zum Beispiel über einen ESP32 als Bluetooth-Proxy. Ein MQTT-Broker ist nicht nötig.

1. Öffne **Einstellungen → APIs → Home Assistant** und kopiere unter **Etiketten drucken** den Text der Automation.
2. Lege in Home Assistant eine neue Automation an, wähle **Als YAML bearbeiten** und füge den Text ein. Statt `DRUCKER` trägst du die Gerätekennung deines Druckers ein. Sie ist der letzte Teil der Adresse, wenn du in Home Assistant die Seite des Druckers öffnest.
3. Trage in Spulwart IP-Adresse und Port von Home Assistant ein, zum Beispiel `192.0.2.10:8123`, und speichere. Spulwart ergänzt die Kennung aus der Automation und findet selbst heraus, ob es http oder https ist.
4. **Test senden** druckt ein Etikett mit „Spulwart Test“.

Danach gibt es im Etikettenfenster als Papier zusätzlich **Etikettendrucker über Home Assistant**, mit Größen bis 50 mm Breite, Druckdichte und Exemplaren. Höchstens 20 Spulen gehen auf einmal. Am Display druckt das kleine Druckersymbol neben dem X, auf der Karte einer Spule und nach dem Scannen ihres Tags. Es nimmt die Größe und die Angaben vom letzten Druck im Browser.

„Gesendet“ heißt: Home Assistant hat das Etikett bekommen. Ob es gedruckt wurde, erfährt Spulwart nicht. Kommt keins, sieh in Home Assistant bei der Automation unter **Traces** nach. Wer die Kennung kennt, kann drucken; Spulwart zeigt sie deshalb nach dem Speichern nicht mehr an. Bei https wird die Verbindung verschlüsselt, das Zertifikat aber nicht geprüft, weil es im Heimnetz selten zur IP-Adresse passt.

### Spule ist leer

Scanne die leere Spule, tippe auf **Spule ist leer** und lege sie auf die Waage. Nach **Ja, sie ist leer** gilt sie als aufgebraucht, ihr Fach wird frei, und ihr Gewicht wird als Leergewicht gemerkt. Das hilft bei allen Spulen derselben Marke: Fehlt es bei anderen noch, trägt Spulwart es dort auf Wunsch nach.

War das ein Versehen, scanne die Spule noch einmal oder öffne sie über ihre Nummer und tippe auf **Wieder in Benutzung**. _(am Gerät noch nicht geprüft)_

### Spule ohne Tag öffnen

Tippe am Display auf **Nr.** und gib ihre Nummer ein.

![Ziffernfeld für die Nummer der Spule.](img/d-number.png)

### Filament trocknen

1. Tippe auf die Zeile über den Fächern des AMS, dort wo der Tropfen steht. Im Browser gibt es dafür auf der Seite **Status** den Knopf **Trocknen**.
2. Vorgeschlagen sind Werte für das empfindlichste Material im AMS. Liegt PLA darin, sind höchstens 50 °C möglich, sonst würde es weich.
3. **Trocknen starten**. Sobald das AMS heizt, siehst du die Restzeit.

Das können nur AMS 2 Pro und AMS HT, je nach Modell mit eigenem Netzteil. Es braucht den Schreibzugriff aus Schritt 4.

**AMS HT, damit sich die Spule dreht:** Lege sie hinein, ohne das Filament einzufädeln. Der Drucker meldet das Fach dann als leer. Weise ihm die Spule trotzdem zu: Fach HT-A antippen, dann scannen oder wählen. Sie steht dort als **nicht eingefädelt**, und Spulwart kennt ihr Material und trägt nach dem Trocknen das Datum ein. Die Zuordnung bleibt, bis du das Filament einfädelst. Hast du es zum Trocknen erst herausgezogen, weise die Spule danach noch einmal zu. Nimmst du sie wieder heraus, ohne sie einzufädeln, lagere sie ein oder hebe die Zuordnung auf. _(am Gerät noch nicht geprüft)_

![AMS-A trocknen: 45 °C, 12 Stunden, höchstens 50 °C wegen PLA.](img/d-drying.png)

> [!WARNING]
> **Sicherheit:** Drucker und AMS heizen. Lass Drucken und Trocknen nicht unbeaufsichtigt laufen, auch wenn du beides aus der Ferne starten, beenden oder über die Steckdose abschalten kannst. Spulwart ersetzt keine Schutzeinrichtung und kommt ohne Gewähr.

### Automatisch trocknen

Spulwart kann die Luftfeuchte in den AMS beobachten und trocknen, was zu feucht ist. Ohne Zeitplan heizt es nur, wenn du es freigibst.

1. Schalte unter **Einstellungen → Drucker** im Tab deines Druckers bei **Automatisch trocknen** die Überwachung ein. Das Ziel richtet sich nach dem Material: 30 % für PLA, ABS und ASA, 20 % für alles andere. Du kannst es je AMS ändern oder ein AMS ausnehmen.
2. Liegt ein AMS mindestens 10 Prozentpunkte über dem Ziel, schlägt Spulwart am Display und auf der Seite **Status** das Trocknen vor: beim Einschalten der Überwachung sofort, später erst nach einer Stunde, damit ein kurz geöffneter Deckel nichts auslöst. War der Drucker mindestens eine Stunde aus, genügen drei Minuten. **Status** nennt die Uhrzeit, zu der der Vorschlag kommt.
3. Tippe auf den Hinweis und dann auf **Freigeben**. Spulwart startet ein AMS nach dem anderen und lässt mehrere gleichzeitig trocknen, wenn der Drucker genug Strom dafür meldet. Das AMS HT hat immer sein eigenes Netzteil; ein AMS 2 Pro versorgt der Drucker, jedes weitere braucht laut Bambu Lab einen eigenen Adapter. Hängen Netzteile an einem Shelly, [schaltet Spulwart ihn mit](#netzteile-der-ams-schalten).
4. Getrocknet wird in Etappen, damit kein AMS unnötig lange heizt: Eine Etappe dauert halb so lang wie das Trocknen von Hand vorschlägt, also meist 6 statt 12 Stunden. Danach kühlt das AMS mindestens zwei Stunden ab, und Spulwart misst. Ist das Ziel noch nicht erreicht, folgt die nächste Etappe. Reicht der Strom nicht für alle, ist inzwischen schon das nächste AMS an der Reihe. Stoppst du ein Trocknen gleich nach dem Start, bevor das AMS warm wird, entfällt das Abkühlen, und du kannst es sofort wieder freigeben.
5. Ist das Ziel nach vier Etappen nicht erreicht, hilft weiteres Heizen nicht: Tausche das Trockenmittel und prüfe den Deckel.

![Zwei AMS sind zu feucht und warten auf die Freigabe.](img/d-autodry.png)

**Während eines Drucks** trocknet Spulwart nur AMS, aus denen dieser Druck kein Filament zieht. Braucht ein Druck ein AMS, das Spulwart gerade trocknet, beendet Spulwart dort das Trocknen und setzt es nach dem Druck fort. Ob ein AMS während eines Drucks heizen kann, hängt vom Drucker und seiner Firmware ab (H2C laut Bambu Lab ab 01.02.00.00); kann er es nicht, wartet Spulwart bis zum Ende. _(am Gerät noch nicht geprüft)_

Die Freigabe gilt drei Tage. Sie endet sofort, wenn du **Anhalten** antippst, wenn jemand das Trocknen vorzeitig beendet oder wenn der Strom ausfällt. Den Verlauf der letzten sieben Tage zeigt im Browser der Knopf **Trocknen** am AMS.

Auf der Seite **Status** im Browser zeigt die Farbe der Feuchte, wie es um ein AMS steht:

| Farbe | Bedeutung |
|---|---|
| grau | Ziel erreicht, oder das AMS wird nicht überwacht |
| orange | über dem Ziel, aber noch unter der Schwelle |
| rot | ab der Schwelle: so weit über dem Ziel, wie du es im [Zeitplan](#nach-zeitplan-trocknen) bei **Von allein** gewählt hast, sonst 10 Prozentpunkte |

Zeigst du mit der Maus auf den Wert, stehen Ziel und Schwelle dabei. Rote AMS nennt auch die Zeile **Automatik** darunter. Rot allein löst nichts aus: Der Vorschlag kommt weiterhin ab 10 Prozentpunkten über dem Ziel, und der Zeitplan trocknet nur in seinem Zeitfenster.

![Drei AMS im Browser: 19 Prozent in Grau, 23 in Orange, 27 in Rot. Darunter die Zeilen Automatik und Zeitplan.](img/w-humidity.png)

> [!NOTE]
> Direkt nach dem Heizen zeigt das AMS sehr niedrige Werte. Das liegt an der warmen Luft und heißt nicht, dass das Filament trocken ist.

### Nach Zeitplan trocknen

Damit läuft das Trocknen in einem festen Zeitfenster, zum Beispiel von 23 bis 6 Uhr. Du findest es unter **Einstellungen → Drucker** im Tab deines Druckers bei **Zeitplan**, sobald das automatische Trocknen eingeschaltet ist.

1. Wähle Beginn und Ende. Mindestens drei Stunden müssen es sein; eine Etappe dauert meist sechs.
2. Entscheide, was trocknet:
   - **Von allein, was deutlich zu feucht ist:** Du wählst die Wochentage und ab welchem Abstand zum Ziel es losgeht, ab Werk 15 Prozentpunkte.
   - **Nur was ich vorher freigegeben habe:** Der Vorschlag kommt wie sonst auch. Nach deiner Freigabe wartet er auf das Zeitfenster.
3. Hängen Drucker und AMS HT an einem [Shelly-Zwischenstecker](#drucker-ein--und-ausschalten), schaltet Spulwart sie dafür ein und nach dem Abkühlen wieder aus. Was schon vorher an war oder zum Drucken benutzt wird, bleibt an. Solange der Drucker aus ist, zählt der zuletzt kalt gemessene Wert.

![Zeitplan in den Einstellungen: von 23 bis 6 Uhr, von allein, montags bis freitags, ab 10 Prozentpunkten über dem Ziel.](img/w-schedule.png)

Gut zu wissen:

- **Ende:** Mit dem Zeitfenster ist Schluss, auch wenn Spulwart ausfällt, denn der Drucker bekommt gleich die passende Dauer. Ist ein AMS dann noch zu feucht, geht es im nächsten Zeitfenster weiter.
- **Selbst freigegeben:** Gibst du bei **Von allein** außerhalb des Zeitfensters ein Trocknen frei, startet die erste Etappe sofort und läuft ganz durch. Weitere Etappen warten auf das Zeitfenster.
- **Vorzeitig beendet:** Beendest du im Zeitfenster ein Trocknen oder tippst auf **Anhalten**, startet bis zu seinem Ende nichts mehr von allein. Was du vorher beendest, zählt nicht: Ist das AMS abgekühlt, nach zwei bis sechs Stunden, kann es von allein starten.

> [!WARNING]
> **Sicherheit:** Trocknet Spulwart von allein, heizt ein AMS, ohne dass jemand zustimmt oder zusieht. Schalte das nur ein, wenn du das vertreten kannst, zum Beispiel mit Rauchmelder und nichts Brennbarem daneben.

### Wann eine Spule wieder trocknen sollte

Hat ein AMS mindestens halb so lange geheizt, wie es beim Trocknen von Hand vorgeschlagen wird, trägt Spulwart bei allen Spulen darin **Zuletzt getrocknet** ein. Es zählt auch, wenn du das Trocknen am Drucker oder in Bambu Studio gestartet hast. Trocknest du außerhalb, öffne die Spule im Browser und tippe auf **Heute getrocknet**.

Die Seite **Statistik** nennt die Spulen, die wieder an der Reihe sind: gelb heißt bald, rot heißt fällig. Ab Werk gelten diese Tage, ändern kannst du sie dort unter **Fristen in Tagen**:

| Material | gelb | rot |
|---|---|---|
| PA, PPA, PVA | 7 | 14 |
| PETG, PC, TPU | 30 | 60 |
| ABS, ASA, PP | 60 | 120 |
| PLA und andere | 90 | 180 |

Das sind grobe Richtwerte. Wie schnell Filament wirklich feucht wird, hängt von deinem Raum ab. An einem Lagerort mit dem Haken **Trocken gelagert** und in einem AMS mit höchstens 25 % Feuchte zählt ein Tag nur als Viertel. _(am Gerät noch nicht geprüft)_ Spulen ohne Eintrag bekommen keine Ampel. Wie viele das sind, steht unter **bitte trocknen**; ein Tipp darauf zeigt sie im Inventar.

### Druck anhalten oder abbrechen

Tippe auf die Zeile mit dem Druckernamen. Die Karte des Auftrags hat **Pause** und **Stopp**; Stopp fragt noch einmal nach. Im Browser stehen dieselben Knöpfe auf der Seite **Status**. Das braucht den Schreibzugriff aus Schritt 4. Nach einem Stopp ist der Drucker wieder **bereit**; der abgebrochene Druck steht im Browser unter **Status** bei **Letzte Drucke**.

## 9 Verbrauch zählen

Spulwart liest aus der Druckdatei, wie viel Gramm jedes Filament braucht, und zieht sie am Ende von den Spulen ab. Dafür muss die Datei auf der SD-Karte oder dem USB-Stick des Druckers liegen:

- Schalte am Drucker ein, dass gesendete Dateien auf dem externen Speicher abgelegt werden. Dann klappt es auch mit Cloud-Drucken; die Datei kommt manchmal erst einige Minuten nach dem Start an.
- Oder wähle in Bambu Studio **Senden** mit dem Ziel „Extern“ und starte den Druck danach.

Findet Spulwart keine Datei, markiert es die beteiligten Spulen mit „bitte wiegen“. Einmal auflegen, und der Rest stimmt wieder. Brichst du einen Druck ab, zählt die erreichte Schicht.

### Der Verlauf einer Spule

_(am Gerät noch nicht geprüft)_

Öffne eine Spule im Browser und wähle **Verlauf**. Das Neueste steht oben:

- **Verbrauch:** jeder Druck mit Gramm und AMS-Fach, auch wenn er abgebrochen wurde, dazu jede Wägung und wie weit sie von der Rechnung abweicht.
- **Trocknen:** Dauer, Temperatur und die Feuchte im AMS vorher und nachher. Ein Trocknen, das zu früh endete oder bei dem das AMS nicht warm genug wurde, steht auch da; es zählt nicht als getrocknet.
- **Ort:** angelegt, umgelagert, ins AMS und wieder heraus. Zu jedem Aufenthalt im AMS gehört, wie feucht es dort war. Dauert er länger als eine Woche, kommt jede Woche ein Eintrag dazu.

![Verlauf einer Spule: Drucke, Wägungen, Trocknen und Ortswechsel mit Datum und Rest.](img/w-history.png)

Je Spule bleiben etwa die letzten 100 Einträge. Aufgezeichnet wird ab Version 0.46.3, frühere Ereignisse fehlen. Der Verlauf liegt nur im Gerät: Er ist nicht Teil der Sicherung und verschwindet, wenn du die Spule löschst.

## 10 Steckdose und andere Zusätze

### Drucker ein- und ausschalten

Hängt der Drucker an einem Shelly-Zwischenstecker, trägst du dessen Adresse unter **Einstellungen → Drucker** im Tab des Druckers bei **Steckdose (Shelly)** ein. Ausschalten geht nur, wenn nichts druckt, die Düse unter 50 °C ist und kein AMS trocknet. **Nach Druck aus** auf der Karte des Auftrags gilt nur für diesen einen Druck. Trocknet dann noch ein AMS, wartet das Ausschalten darauf, beim automatischen Trocknen auch auf die Messung nach der letzten Etappe (zwei bis sechs Stunden).

### Netzteile der AMS schalten

Jedes AMS HT hat ein eigenes Netzteil, ein AMS 2 Pro kann eines haben. Hängt es an einem Shelly, schaltet Spulwart ihn zum automatischen Trocknen ein und danach wieder aus. Von Hand schaltest du ihn auf der Seite **Status**. Eingerichtet wird das direkt unter der Steckdose des Druckers:

1. **AMS HT:** Trage bei **Steckdose AMS HT-A (Shelly)** die Adresse des Shelly ein.
2. **AMS 2 Pro:** Setze bei seinem Netzteil den Haken **Hat ein eigenes Netzteil** und trage die Adresse ein. Ist das Netzteil immer an, brauchst du nichts einzutragen: Der Drucker meldet selbst, ob der Strom reicht.
3. **Mehrere Netzteile an einem Shelly:** Trage die Adresse nur bei einem AMS ein. Bei den anderen wählst du unter **Welcher Shelly?** zum Beispiel **Derselbe wie AMS HT-A**.

Ein gemeinsamer Shelly bleibt an, bis alle AMS daran fertig und abgekühlt sind. Ausschalten von Hand geht nicht, solange eines davon trocknet. Hängen Netzteile am Shelly des Druckers, trägst du für sie nichts ein.

### Mehrere Drucker, externe Spulen

Unter **Einstellungen → Drucker** gibt es Tabs. **Alle Drucker** enthält, was für jeden gilt: Schreibzugriff, Filamentprofile und Bambu-Tags. Danach hat jeder Drucker seinen eigenen Tab mit Verbindung, Anzeige, Steckdosen und automatischem Trocknen. Mit **Drucker hinzufügen** kommt ein weiterer dazu.

Benutzt du die externen Spulenhalter nicht, blendet **Externe Spulen ausblenden** sie für diesen Drucker aus, im Browser und am Display.

### Home Assistant

Unter **Einstellungen → APIs → Home Assistant** die Adresse deines MQTT-Brokers eintragen. Das Gerät „Spulwart“ erscheint dann von selbst.

### Zugriff für eigene Programme, HTTPS

Zugriffsschlüssel legst du unter **Einstellungen → APIs → API** an. Jeder wird nur einmal angezeigt. HTTPS schaltest du unter **Einstellungen → Allgemein → Web** ein. Dann warnt der Browser beim ersten Besuch, weil das Gerät sein Zertifikat selbst erzeugt.

## 11 Sichern und aktualisieren

Steckt eine microSD-Karte (FAT32) im Gerät, liegen Einstellungen und Inventar von selbst darauf. Die Einstellungen sind verschlüsselt und passen nur zu diesem Gerät. Für ein anderes Gerät oder zur Sicherheit exportierst du beides unter **Einstellungen → Sicherung**; die Datei mit den Einstellungen schützt du dabei mit einem eigenen Passwort.

Neue Firmware lädst du unter **Einstellungen → Update** hoch: die Datei `spulwart-<version>.bin` von der [Release-Seite](https://github.com/TravisWilder/spulwart/releases) oder, wenn du selbst gebaut hast, `firmware/build/spulwart.bin`. Nach etwa einer halben Minute läuft die neue Version. Startet sie nicht richtig, kehrt das Gerät zur alten zurück. Ein laufender Druck wird davon nicht gestört. Beide Versionen stehen im Browser unter **Einstellungen → Info** bei **Technische Details**.

Spulwart kann das Update auch selbst holen. Einmal am Tag fragt es bei den Releases des Projekts auf GitHub nach, ob es eine neuere Version gibt, und meldet sie im Browser und auf dem Display. **Installieren** unter **Einstellungen → Update** lädt sie dann, prüft ihre Signatur und startet neu; von selbst wird nichts installiert, und nicht während eines Drucks. Dazu nimmt das Gerät Kontakt zu GitHub auf, das dabei wie bei jedem Download seine Internetadresse sieht. Die tägliche Suche kannst du dort abschalten oder eine eigene Quelle mit eigenem Schlüssel eintragen.

Ist die Web-App nicht mehr erreichbar, schließe das Gerät per USB an und wähle auf der [Installationsseite](https://traviswilder.github.io/spulwart/) **Update**. Einstellungen und Inventar bleiben. _(am Gerät noch nicht geprüft)_

## 12 Wenn etwas klemmt

| Was du siehst | Was hilft |
|---|---|
| Drucker „nicht erreichbar“ | Ist er an? Stimmt die Adresse noch? Steht er in einem anderen Netz, muss dein Router die Verbindung dorthin erlauben. |
| „Zugangscode falsch“ | Den Code am Drucker neu ablesen und eintragen. Er ändert sich zum Beispiel, wenn du am Drucker einen neuen erzeugst. |
| NFC-Leser „nicht gefunden“ | Kabel und Stromversorgung prüfen, dann die Schalter am Modul (SPI). Spulwart versucht es alle paar Sekunden neu. |
| Tag „nicht beschreibbar“ | Er ist schreibgeschützt oder ein anderer Typ. Zum Beschreiben eignen sich NTAG213, 215 und 216. |
| Unten am Display steht ein Hinweis zu Leser oder Waage | Darauf tippen. Die Karte erklärt, was du prüfen kannst. |
| „Filament reicht nicht“ | Der Druck braucht mehr, als auf der Spule ist. Liegt gleiches Filament im AMS, wechselt der Drucker von selbst, wenn dort „Auto-Refill“ eingeschaltet ist. Sonst hält er an, wenn die Spule leer ist. |
| Waage zeigt Unsinn | Prüfen, ob die Wägezelle frei liegt und nichts streift. Dann neu kalibrieren. |
| Drucker lehnt eine Einstellung ab | Unter **Drucker-Schreibzugriff** den Test wiederholen. Ohne Sperrliste kennt der Drucker das Zertifikat nach einem Neustart erst wieder, wenn Bambu Studio verbunden war. |
| `spulwart.local` öffnet sich nicht | Auf der Seite deines Routers die Adresse des Geräts nachsehen und direkt eingeben. Manche Netze leiten solche Namen nicht zwischen Teilnetzen weiter. |
| „Abgesicherter Modus“ | Das Gerät ist dreimal kurz nach dem Start abgestürzt und läuft jetzt nur mit dem Nötigsten, siehe [Abgesicherter Modus](#abgesicherter-modus). |
| Weboberfläche ist langsam | Unter **Einstellungen → Info** den WLAN-Empfang ansehen. Bei „schwach“ sucht das Gerät selbst nach einem stärkeren Access Point; der Knopf daneben stößt das sofort an. |
| Passwort vergessen | Am Display Zahnrad, **Gerät**, dann **Einrichtung löschen**. Damit sind WLAN, Drucker und Passwort weg, auch ihre Sicherung auf der SD-Karte. Das Inventar bleibt. |

Was zuletzt geschah, steht im Browser unter **Status → Ereignisse**. Bei Beginn und Ende eines Trocknens stehen Temperatur und Feuchte im AMS dabei. Am Ende ist es dort noch warm, deshalb liegt die Feuchte niedriger als nach dem Abkühlen.

### Abgesicherter Modus

Stürzt das Gerät dreimal hintereinander ab, jeweils in den ersten 5 Minuten nach dem Start, startet es im abgesicherten Modus. Display und Browser sagen das. Dann laufen nur WLAN, Web-App, Inventar, Log und Update. Druckerverbindung, Steckdosen, automatisches Trocknen, Waage, NFC-Leser, Home Assistant, Regallicht und SD-Karte sind aus. Ein AMS, das gerade trocknet, trocknet weiter, denn das steuert der Drucker. Eine Steckdose bleibt, wie sie ist, auch wenn sie nach dem Druck ausgehen sollte.

1. Lies unter **Einstellungen → Log**, was abgestürzt ist: Die Zeile beginnt mit `crash:`.
2. Hast du zuletzt etwas eingestellt, nimm es zurück. Alle Einstellungen lassen sich ändern.
3. Spiele ein Update ein, wenn es eines gibt.
4. Tippe auf **Normal starten**, am Display oder im Browser. Auch ein Update oder Strom aus und wieder an beendet den abgesicherten Modus.

Stürzt das Gerät auch im abgesicherten Modus dreimal ab, startet es die andere Version, die noch auf dem Gerät liegt.
