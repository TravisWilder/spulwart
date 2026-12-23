[Überblick](../../README.de.md) · [Anleitung](guide.md) · **Funktionen** · [Technischer Aufbau](architecture.md) · [English](../en/features.md)

# Alle Funktionen

Stand Version 0.37.1. Was mit _(am Gerät noch nicht geprüft)_ gekennzeichnet ist, ist fertig gebaut und am PC getestet, hat sich aber noch nicht am echten Gerät bewährt.

**Inhalt**

- [Am Display](#am-display)
- [Inventar](#inventar)
- [Übersicht](#übersicht)
- [NFC-Tags](#nfc-tags)
- [Waage](#waage)
- [Lagerorte](#lagerorte)
- [Drucker und AMS](#drucker-und-ams)
- [Verbrauch](#verbrauch)
- [Steckdose](#steckdose)
- [Anbindung](#anbindung)
- [Zugang und Netz](#zugang-und-netz)
- [Sicherung und Update](#sicherung-und-update)

## Am Display

Alles, was du mit der Spule in der Hand brauchst.

- **Druckeransicht:** Drucker, Fortschritt, Schicht, Restzeit und Uhrzeit des Endes. Darunter alle AMS mit Nummer und Restgewicht jeder Spule, Temperatur und Feuchte. Das Fach, dessen Filament im Extruder steckt, hat einen hellen Rahmen.
- **Karten:** Ein Scan oder ein Tipp öffnet die Karte einer Spule, eines Fachs, eines Lagerorts oder des Auftrags mit den Knöpfen, die gerade passen.
- **Spule über ihre Nummer:** **Nr.** öffnet ein Ziffernfeld, für Spulen ohne Tag.
- **Ruhezustand:** Das Display geht nach 1, 5 oder 15 Minuten aus oder nie, im Browser feiner einstellbar. Ein Tag, eine aufgelegte Spule oder ein Fehler am Drucker schaltet es ein.
- **Helligkeit und Drehung:** 20, 50, 80 oder 100 Prozent, im Browser stufenlos. Für den Einbau über Kopf lässt sich das Bild um 180 Grad drehen.
- **Sprache:** Deutsch und Englisch, am Gerät und im Browser.

![Druckeransicht am Display mit zwei AMS.](img/d-printing.png)

## Inventar

Im Browser unter **Inventar**.

- **Angaben je Spule:** Material, Untertyp, Marke, bis zu vier Farben mit Name und Deckkraft, Düsentemperatur, Lichtdurchlässigkeit (TD-Wert, etwa für HueForge), Gewichte, Ort und Platz, Slicer-Profil, Notiz.
- **Rest und Rechenweg:** Der Rest ergibt sich aus der letzten Wägung, dem Leergewicht und dem Verbrauch seither. Der Dialog zeigt die Rechnung.
- **Farben:** Frei wählen, als Farbcode eintippen oder aus einer Liste nehmen: Grundfarben und die Farben deiner eigenen Spulen.
- **Suche und Filter:** Freitext oder genaue Bedingungen: `material:PETG rest<200g`, `farbe:rot`, `ist:wiegen`, `ohne:ort`, mit Minus davor für „nicht“.
- **Spalten und Ansichten:** 19 Spalten zur Wahl. Filter und Sortierung lassen sich als Ansicht merken und gelten in jedem Browser.
- **Vorrat:** Mehrere gleiche, unbenutzte Spulen stehen in einer Zeile. **Abteilen** macht daraus eine einzelne Spule.
- **Tabelle:** Die gezeigte Liste als CSV herunterladen, passend für Excel und LibreOffice.
- **Duplizieren und Aufbrauchen:** Eine Spule als Vorlage nehmen; leere Spulen als aufgebraucht markieren und auf Wunsch wieder einblenden.
- **Übernahme aus SpoolEase:** Liest das Inventar von der alten SD-Karte oder aus Dateien, mit Vorschau. Schon übernommene Spulen werden übersprungen.

![Inventar im Browser: Fächer des Druckers und Liste aller Spulen.](img/w-inventory.png)

## Übersicht

Kennzahlen und Diagramme über alle Spulen.

- **Kennzahlen:** Zahl der Spulen, Filament insgesamt, Spulen mit wenig Rest und Spulen, die gewogen werden sollten. Die Grenze für „wenig“ stellst du selbst ein.
- **Diagramme:** Rest, Anzahl oder gedruckte Menge nach Material, Marke, Farbe, Ort und mehr. Bis zu zwölf, jedes mit eigenem Filter. Ein Klick auf einen Balken öffnet die Liste dazu.

![Übersicht mit Kennzahlen und drei Balkendiagrammen.](img/w-overview.png)

## NFC-Tags

Für NTAG213, 215 und 216.

- **Erkennen:** Tag an den Leser halten, die Karte der Spule öffnet sich. Eine Spule kann bis zu drei Tags haben, zum Beispiel auf jeder Seite einen.
- **Unbekannter Tag:** Neue Spule damit anlegen (Angaben vom Tag, aus einem AMS-Fach oder nur das Material) oder einer bestehenden geben.
- **Beschreiben:** Speichert die Adresse der Spule und ihre Angaben im offenen Format OpenSpool. Das Telefon öffnet mit dem Tag die Seite der Spule. Tags werden nie gesperrt.
- **Löschen:** Leert den Tag und löst ihn von der Spule.
- **Tags an Lagerorten:** Am Gerät räumst du damit Spulen ein, das Telefon öffnet den Ort im Browser.
- **Bambu-Spulen am eigenen Leser:** Liest Material, Farbe, Gewicht und Kennung. Den dafür nötigen Grundschlüssel trägst du selbst ein, Spulwart liefert ihn nicht mit. _(am Gerät noch nicht geprüft)_
- **OpenPrintTag:** Wird gelesen, wenn die Daten auf einem NTAG liegen. Die Originaltags (ISO 15693) kann der PN532 nicht lesen. _(am Gerät noch nicht geprüft)_

![Unbekannter Tag am Display: neue Spule anlegen oder eine bestehende wählen.](img/d-unknown.png)

## Waage

Der Leser sitzt neben der Waage: scannen und auflegen ist eine Bewegung.

- **Automatisch übernehmen:** Das Gewicht der gescannten oder eben entnommenen Spule wird gespeichert, sobald es ruhig steht. Abschaltbar.
- **Leergewicht einer vollen Spule:** Beim ersten Wiegen einer neuen, vollen Spule rechnet Spulwart das Leergewicht selbst aus und sagt es dazu.
- **Leergewicht einer leeren Spule:** **Leer** am Display speichert das Gewicht auf der Waage als Leergewicht und markiert die Spule als aufgebraucht.
- **Eigene Spulenarten:** Name und Leergewicht einmal eintragen, danach im Dialog der Spule nur noch auswählen.
- **Tara und Kalibrierung:** Am Display und im Browser. Tippe auf die Anzeige der Waage für das Gewicht in großen Ziffern.
- **Liste „bitte wiegen“:** Sammelt Spulen, deren Verbrauch nicht genau bekannt ist oder die nach einem Druck aus dem AMS kamen.

![Einstellungen der Waage im Browser: Gewicht, Kalibrierung, eigene Spulenarten.](img/w-scale.png)

## Lagerorte

Im Browser unter **Lager**.

- **Orte mit und ohne Plätze:** Regale mit bis zu 999 nummerierten Plätzen, Kisten ohne Nummern, höchstens 100 Orte.
- **Vorschlag beim Einlagern:** Zuerst der eigene Platz der Spule, sonst ein Ort, an dem schon gleiches Material oder dieselbe Marke liegt.
- **Nicht eingelagert:** Zeigt, welche Spulen aus dem AMS kamen und noch nicht zurück an ihrem Platz sind.
- **Regallicht:** Ein LED-Streifen am Regal zeigt weiß, wo eine Spule liegt, und grün, wohin sie gehört. Dafür brauchst du ein Gerät mit der freien Firmware WLED. _(am Gerät noch nicht geprüft)_

![Lagerorte im Browser: Regal mit Plätzen, Trockenbox, Kellerkiste.](img/w-storage.png)

## Drucker und AMS

Erprobt mit dem Bambu Lab H2C.

- **Status:** Zustand, Fortschritt, Schicht, Restzeit und voraussichtliches Ende, alle AMS mit Temperatur und Feuchte.
- **Einlegen ohne Tippen:** Spule scannen, einstecken: Spulwart erkennt das neu belegte Fach und ordnet sie zu.
- **Spule von Hand zuordnen:** Am Display oder im Browser. Passendes Material und ähnliche Farbe stehen oben, die zuletzt hier benutzte Spule zuerst.
- **Entnehmen:** Die Karte der Spule erscheint von selbst, mit Wiegen und Einlagern. Steckst du sie gleich wieder ein, bleibt alles, wie es war.
- **Fach am Drucker einstellen:** Material, Farbe, Temperaturen und Profil gehen beim Zuordnen an den Drucker, ebenso wenn du eine eingelegte Spule änderst. Druckt das Fach gerade, geschieht es danach. Braucht [Schreibzugriff](guide.md#schreibzugriff-wenn-du-ihn-möchtest).
- **Schreibzugriff:** Im Entwicklermodus des Druckers ohne weiteres Zutun, Spulwart erkennt ihn selbst. _(am Gerät noch nicht geprüft)_ Sonst mit dem Zertifikat aus deinem eigenen Bambu Studio.
- **Slicer-Profil:** Je Spule ein allgemeines, ein am Drucker gesehenes oder ein eigenes Profil aus Bambu Studio.
- **K-Wert:** Je Spule, Düse und Extruder aus der Tabelle des Druckers gewählt. _(am Gerät noch nicht geprüft)_
- **Bambu-Spulen im AMS:** Das AMS liest ihren Tag, Spulwart ordnet sie zu oder bietet an, sie anzulegen. _(am Gerät noch nicht geprüft)_
- **Pause, Fortsetzen, Stopp:** Am Display und im Browser, Stopp mit Rückfrage. Braucht Schreibzugriff. _(am Gerät noch nicht geprüft)_
- **Filament trocknen:** Im AMS 2 Pro und AMS HT: Temperatur und Dauer wählen, starten, beenden, Restzeit sehen. Der Vorschlag richtet sich nach dem empfindlichsten Material im AMS. Braucht Schreibzugriff.
- **Automatisch trocknen:** Beobachtet die Luftfeuchte je AMS und schlägt vor, was zu feucht ist. Nach deiner Freigabe trocknet Spulwart in Etappen von meist 6 Stunden, misst nach jeder und hört auf, sobald das Ziel erreicht ist. Mehrere AMS gleichzeitig, wenn der Strom reicht; während eines Drucks nur AMS, die er nicht braucht. Mit Verlauf der letzten sieben Tage; ab Werk aus. _(am Gerät noch nicht geprüft)_
- **Nach Zeitplan trocknen:** In einem festen Zeitfenster, zum Beispiel nachts: von allein an gewählten Wochentagen, wenn ein AMS deutlich zu feucht ist, oder nach deiner Freigabe. Schaltet Drucker und AMS HT dafür über ihre Steckdosen ein und danach wieder aus. _(am Gerät noch nicht geprüft)_
- **Meldungen des Druckers:** Code, Stufe und betroffenes Fach. Ein QR-Code oder Link führt zur Beschreibung des Herstellers.
- **Mehrere Drucker:** Bis zu drei. Ein Tipp auf den Namen schaltet um; Fehler oder Pause holen den betroffenen nach vorn. _(am Gerät noch nicht geprüft)_
- **Externe Spulen ausblenden:** Je Drucker, im Browser und am Display. _(am Gerät noch nicht geprüft)_

![Fach im Browser antippen und eine Spule zuweisen.](img/w-slot.png)

## Verbrauch

Woher die Zahlen kommen, steht in der [Anleitung](guide.md#9-verbrauch-zählen).

- **Aus der Druckdatei:** Gramm je Filament und Fach, am Ende des Drucks von jeder Spule abgezogen. Gelesen wird direkt vom Speicher des Druckers.
- **Während des Drucks:** Anzeige, wie viel jede Spule bisher verloren hat und wie viel es laut Datei wird.
- **Bei Abbruch:** Gezählt wird bis zur erreichten Schicht, berechnet aus dem G-Code. _(am Gerät noch nicht geprüft)_
- **Ohne Druckdatei:** Die beteiligten Spulen kommen auf die Liste „bitte wiegen“.
- **Verlauf:** Die letzten Drucke mit abgezogener Menge je Spule. Dazu zählt jede Spule, wie viel insgesamt mit ihr gedruckt wurde.

## Steckdose

Für Shelly-Zwischenstecker, an denen der Drucker und das AMS HT hängen.

- **Einschalten:** Mit einem Tipp am Display oder im Browser. Spulwart verbindet sich danach von selbst mit dem Drucker.
- **Ausschalten:** Mit Rückfrage und nur, wenn nichts druckt, die Düse unter 50 °C ist, kein AMS trocknet und keine Firmware eingespielt wird.
- **Nach dem Druck ausschalten:** Je Druck wählbar. Wartet, bis alles abgekühlt ist. Ein neuer Druck hebt es auf. _(am Gerät noch nicht geprüft)_
- **AMS HT:** Eine eigene Steckdose je AMS HT, auf der Seite „Status“ schaltbar. Solange es trocknet, bleibt sie an; das automatische Trocknen schaltet sie bei Bedarf selbst. _(am Gerät noch nicht geprüft)_
- **Unterstützte Geräte:** Shelly der ersten Generation und ab der zweiten, mit und ohne Passwort. Der Verbrauch in Watt wird angezeigt, wenn der Shelly ihn misst.

## Anbindung

Für Hausautomation und eigene Programme.

- **Home Assistant:** Druckzustand, Fortschritt, aktives Fach, Restgewicht je Fach, Waage und Inventar über MQTT. Home Assistant legt alles selbst an. Nur Meldungen, keine Befehle. _(am Gerät noch nicht geprüft)_
- **Zugriffsschlüssel:** Bis zu acht, jeder mit Namen und dem Recht „lesen“ oder „lesen und ändern“, einzeln löschbar. Einstellungen, Update und das Steuern eines Drucks sind damit nie möglich. _(am Gerät noch nicht geprüft)_
- **OpenAPI:** Beschreibung der Schnittstelle zum Herunterladen vom Gerät.

## Zugang und Netz

- **Passwort:** Schützt die Weboberfläche. Ein Browser bleibt bis zu 180 Tage angemeldet. Wer mag, schaltet das Passwort im eigenen Netz ab.
- **Steuern extra gesichert:** Ist das Passwort abgeschaltet, bleiben Pause, Stopp und Steckdose trotzdem gesperrt, bis du sie freigibst.
- **HTTPS:** Nach Wunsch, mit einem Zertifikat vom Gerät selbst. Der Browser warnt beim ersten Besuch. _(am Gerät noch nicht geprüft)_
- **Geheimnisse:** Passwörter, Zugangscode und Schlüssel lassen sich nur eintragen und ersetzen, nie wieder anzeigen.
- **WLAN:** Verbindet sich mit dem stärksten Access Point. Gewechselt wird erst, wenn der Empfang länger schwach ist und ein deutlich stärkerer da ist.
- **Zeitzone:** Nach Region und Ort, mit Sommer- und Winterzeit.
- **Ereignisse:** Was seit dem letzten Start geschah: Drucke, Zuordnungen, Verbindungen, Fehler.

## Sicherung und Update

Unter **Einstellungen → Sicherung** und **Update**.

- **Automatisch auf SD-Karte:** Einstellungen verschlüsselt, Inventar als lesbare Datei. Ist der Speicher des Geräts leer, holt es die Einstellungen beim Start zurück.
- **Exportieren und importieren:** Einstellungen als Datei mit eigenem Passwort, das Inventar als JSON-Zeilen, wahlweise angehängt oder als Ersatz.
- **Dateien auf der SD-Karte:** Ansehen und herunterladen im Browser, nur lesend.
- **Update über den Browser:** Datei hochladen; jeder offene Browser zeigt den Fortschritt und lädt danach neu. Startet die neue Version nicht, kehrt das Gerät zur alten zurück.
- **Update aus eigener Quelle:** Holt signierte Firmware von einer Adresse, die du festlegst. Gesucht wird nur, wenn du es anstößt. _(am Gerät noch nicht geprüft)_
