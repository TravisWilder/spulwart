[Überblick](../../README.de.md) · [Anleitung](guide.md) · **Funktionen** · [Technischer Aufbau](architecture.md) · [English](../en/features.md)

# Alle Funktionen

Stand Version 0.46.9. Was mit _(am Gerät noch nicht geprüft)_ gekennzeichnet ist, ist fertig gebaut und am PC getestet, hat sich aber noch nicht am echten Gerät bewährt.

**Inhalt**

- [Am Display](#am-display)
- [Inventar](#inventar)
- [Statistik](#statistik)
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

- **Druckeransicht:** Drucker, Fortschritt, Schicht, Restzeit und Uhrzeit des Endes. Darunter alle AMS mit Material und Restgewicht jeder Spule, Temperatur und Feuchte. Das Fach, dessen Filament im Extruder steckt, hat einen hellen Rahmen.
- **Karten:** Ein Scan oder ein Tipp öffnet die Karte einer Spule, eines Fachs, eines Lagerorts oder des Auftrags mit den Knöpfen, die gerade passen. **Zurück** geht einen Schritt zurück, das **X** oben rechts schließt die Karte ganz.
- **Karte der Spule:** Ein Balken zeigt den Rest, darunter stehen Düsentemperatur, letzte Trocknung und letzte Benutzung. Blau ist höchstens ein Knopf: was wahrscheinlich als Nächstes kommt. _(am Gerät noch nicht geprüft)_
- **Rückgängig:** Eine versehentlich angelegte Spule nimmst du gleich danach mit einem Tipp zurück, eine im Fach ersetzte innerhalb von zwei Minuten. _(am Gerät noch nicht geprüft)_
- **Auswahl bleibt offen:** Kommt beim Auswählen ein anderer Tag an den Leser, nennt ihn die Karte nur kurz. Wo er eine Antwort ist, zählt er als eine: eine Spule für das Fach, ein Regal für die Spule. _(am Gerät noch nicht geprüft)_
- **Links oder rechts:** Bei Druckern mit zwei Düsen zeigen **L** und **R** am Fach, in welcher Düse das Filament steckt. _(am Gerät noch nicht geprüft)_
- **Reicht die Spule?** Braucht der Druck mehr, als auf der Spule ist, steht das über den Fächern, mit dem gleichen Filament, das noch im AMS liegt. _(am Gerät noch nicht geprüft)_
- **Spule über ihre Nummer:** **Nr.** öffnet ein Ziffernfeld, für Spulen ohne Tag.
- **Ruhezustand:** Das Display geht nach 1, 5 oder 15 Minuten aus oder nie, im Browser feiner einstellbar. Kurz vorher wird es dunkler. Ein Tag, eine aufgelegte Spule oder ein Fehler am Drucker schaltet es ein.
- **Einstellungen:** Je eine Seite für Display, Waage, Netzwerk und Gerät. Unter **Netzwerk** verbindest du das WLAN neu, unter **Gerät** startest du ein Update. _(am Gerät noch nicht geprüft)_
- **Helligkeit und Drehung:** 20, 50, 80 oder 100 Prozent, im Browser stufenlos. Für den Einbau über Kopf lässt sich das Bild um 180 Grad drehen.
- **Sprache:** Deutsch und Englisch, am Gerät und im Browser.

![Druckeransicht am Display mit zwei AMS.](img/d-printing.png)

## Inventar

Im Browser unter **Inventar**.

- **Spulen im Drucker:** Oben stehen alle AMS wie auf der Seite **Status**, dazu die Nummer jeder Spule. Antippen bearbeitet die Spule, die Pfeile daneben ordnen eine andere zu.
- **Angaben je Spule:** Material, Untertyp, Marke, bis zu vier Farben mit Name und Deckkraft, Düsentemperatur, Lichtdurchlässigkeit (TD-Wert, etwa für HueForge), Gewichte, Ort und Platz, Slicer-Profil, Notiz.
- **Rest und Rechenweg:** Der Rest ergibt sich aus der letzten Wägung, dem Leergewicht und dem Verbrauch seither. Der Dialog zeigt die Rechnung.
- **Farben:** Frei wählen, als Farbcode eintippen oder aus einer Liste nehmen: Grundfarben und die Farben deiner eigenen Spulen.
- **Materialien als Knöpfe:** Über der Liste steht jedes Material mit seiner Anzahl; ein Klick zeigt nur dieses.
- **Suche und Filter:** Freitext oder genaue Bedingungen: `material:PETG rest<200g`, `farbe:rot`, `ist:wiegen`, `getrocknet>90t`, `ohne:ort`, mit Minus davor für „nicht“.
- **Spalten und Ansichten:** 22 Spalten zur Wahl. **Ort** zeigt, wo die Spule gerade ist: ihr AMS-Fach oder ihren Lagerort. **Lagerort** gibt es auch als eigene Spalte. Filter und Sortierung lassen sich als Ansicht merken und gelten in jedem Browser.
- **Bis zu 1000 Spulen:** So viele passen in den Speicher, aufgebrauchte zählen mit, bis du sie löschst.
- **Nummern:** Jede Spule bekommt eine eigene Nummer. Auf Wunsch vergibt Spulwart die Nummern gelöschter Spulen wieder, damit sie auf Etiketten kurz bleiben: Einstellungen → Allgemein → Spulen.
- **Seiten:** 20 Spulen je Seite, auf Wunsch 50, 100 oder alle. Suche, Filter, Sortierung, Etiketten und Tabelle gelten immer für alle Seiten. Der Browser holt nur, was sich geändert hat.
- **Trocknung je Spule:** Spulwart merkt sich, wann eine Spule zuletzt getrocknet wurde. Heizt ein AMS lange genug, trägt es das für alle Spulen darin selbst ein, egal wer das Trocknen gestartet hat. Eine Ampel zeigt je nach Material, wann es wieder Zeit ist. Trockene Lagerorte und ein AMS mit wenig Feuchte strecken die Frist; nur das ist _am Gerät noch nicht geprüft_.
- **Zuletzt benutzt:** Der letzte gezählte Druck jeder Spule. `benutzt>180t` findet, was lange liegt.
- **Vorrat:** Mehrere gleiche, unbenutzte Spulen stehen in einer Zeile. **Abteilen** macht daraus eine einzelne Spule. An einem Ort mit Plätzen belegt ein Vorrat einen Platz je Spule, nebeneinander, etwa 9–12.
- **Tabelle:** Die gezeigte Liste als CSV herunterladen, passend für Excel und LibreOffice.
- **Immer aktuell:** Was am Display oder in einem anderen Browser geschieht, erscheint nach wenigen Sekunden von selbst in **Inventar**, **Lager** und **Statistik**: neue Spulen, Gewichte, Tags. _(am Gerät noch nicht geprüft)_
- **Etiketten:** Drucke Etiketten mit QR-Code, Nummer, Material, Farbe und mehr, für eine Spule oder für die ganze gezeigte Liste. Auf Rollen von 30 × 20 bis 62 × 29 mm, in eigener Größe oder auf A4-Bögen. Der QR-Code öffnet die Spule im Browser wie ihr NFC-Tag. _(am Gerät noch nicht geprüft)_
- **Etikettendrucker über Home Assistant:** Ein Niimbot B1 druckt das Etikett sofort, aus dem Browser oder mit dem Druckersymbol am Display. [So richtest du es ein](guide.md#etiketten-über-home-assistant-drucken). _(am Gerät noch nicht geprüft)_
- **Preis:** Trage ein, was die volle Spule kostet. Daraus ergeben sich der Wert des Bestands und die Kosten jedes Drucks. Die Währung wählst du selbst. _(am Gerät noch nicht geprüft)_
- **Duplizieren und Aufbrauchen:** Eine Spule als Vorlage nehmen; leere Spulen als aufgebraucht markieren und auf Wunsch wieder einblenden.
- **Verlauf je Spule:** Drucke mit Gramm, Wägungen, Trocknen, Ortswechsel und jeder Aufenthalt im AMS mit der Feuchte dort, auf Wunsch gefiltert. Etwa die letzten 100 Einträge bleiben. [Was darin steht](guide.md#der-verlauf-einer-spule). _(am Gerät noch nicht geprüft)_
- **Bearbeiten, wo du gerade bist:** Ein Klick auf eine Spule öffnet ihr Fenster auch auf den Seiten **Status**, **Lager** und **Statistik**. Danach bist du wieder dort, wo du warst.
- **Löschen:** In der Liste und im Fenster einer Spule, nach einer Rückfrage. Ein Vorrat verschwindet dabei mit allen Spulen.
- **Übernahme aus SpoolEase:** Liest das Inventar von der alten SD-Karte oder aus Dateien, mit Vorschau. Schon übernommene Spulen werden übersprungen.

![Inventar im Browser: Fächer des Druckers und Liste aller Spulen.](img/w-inventory.png)

![Verlauf einer Spule: Drucke, Wägungen, Trocknen und Ortswechsel mit Datum und Rest.](img/w-history.png)

![Etiketten im Browser: Größe und Angaben wählen, daneben die Vorschau mit QR-Code.](img/w-labels.png)

## Statistik

Kennzahlen und Diagramme über alle Spulen.

- **Kennzahlen:** Zahl der Spulen, Filament insgesamt und sein Wert, Spulen mit wenig Rest und Spulen, die gewogen oder getrocknet werden sollten. Die Grenze für „wenig“ und die Fristen fürs Trocknen stellst du selbst ein.
- **Diagramme:** Rest, Anzahl oder gedruckte Menge nach Material, Marke, Farbe, Ort und mehr. Bis zu zwölf, jedes mit eigenem Filter. Ein Klick auf einen Balken öffnet die Liste dazu.

![Statistik mit Kennzahlen und drei Balkendiagrammen.](img/w-overview.png)

## NFC-Tags

Für NTAG213, 215 und 216. Was nach dem Scannen Schritt für Schritt passiert, zeigt der [Ablauf](scan-flow.md).

- **Erkennen:** Tag an den Leser halten, die Karte der Spule öffnet sich. Eine Spule kann bis zu drei Tags haben, zum Beispiel auf jeder Seite einen.
- **Unbekannter Tag:** Neue Spule damit anlegen (Angaben vom Tag, aus einem AMS-Fach oder nur das Material) oder einer bestehenden geben. Spulen, die du in den letzten 24 Stunden angelegt hast, stehen in der Auswahl oben und sind mit „neu“ gekennzeichnet. Hat Spulwart den Tag für eine Spule beschrieben, die ihn nicht mehr kennt, bietet es an, ihn wieder mit ihr zu verknüpfen. _(am Gerät noch nicht geprüft)_
- **Zweiter Tag:** Nach dem Verknüpfen fragt das Display nach dem Tag auf der anderen Seite. Kommt dann ein unbekannter Tag, fragt es, ob er zu dieser Spule gehört; es könnte schon die nächste sein. Lässt sich abschalten. _(am Gerät noch nicht geprüft)_
- **Wie eine vorhandene Spule:** Eine neue Spule übernimmt alle Angaben einer anderen, auch einer aufgebrauchten. Was zum Tag oder Gewicht passt, steht oben. _(am Gerät noch nicht geprüft)_
- **Tag ansehen:** Zeigt, was auf dem Tag steht und worin es sich von der gespeicherten Spule unterscheidet. _(am Gerät noch nicht geprüft)_
- **Beschreiben:** Speichert die Adresse der Spule und ihre Angaben im offenen Format OpenSpool. Das Telefon öffnet mit dem Tag die Seite der Spule. Tags werden nie gesperrt.
- **Löschen:** Leert den Tag und löst ihn von der Spule. Das Display fragt vorher nach.
- **Tags für Lagerorte:** Am Leser des Geräts räumst du damit mehrere Spulen nacheinander ein, das Telefon öffnet den Ort im Browser. [Wohin mit dem Tag](guide.md#6-lagerorte-anlegen)
- **Bambu-Spulen am eigenen Leser:** Liest Material, Farbe, Gewicht und Kennung. Den dafür nötigen Grundschlüssel trägst du selbst ein, Spulwart liefert ihn nicht mit. _(am Gerät noch nicht geprüft)_
- **OpenPrintTag:** Wird gelesen, wenn die Daten auf einem NTAG liegen. Die Originaltags (ISO 15693) kann der PN532 nicht lesen. _(am Gerät noch nicht geprüft)_

![Unbekannter Tag am Display: neue Spule anlegen oder eine bestehende wählen.](img/d-unknown.png)

## Waage

Der Leser sitzt neben der Waage: scannen und auflegen ist eine Bewegung.

- **Automatisch übernehmen:** Das Gewicht der gescannten oder eben entnommenen Spule wird gespeichert, sobald es ruhig steht. Es zählt immer der zuletzt gescannte Tag, und was schon einer Spule gutgeschrieben ist, bekommt keine andere, solange die erste noch auf der Waage liegt. Abschaltbar.
- **Neu oder angebrochen?** Wiegst du eine Spule zum ersten Mal und ihr Leergewicht fehlt, fragt Spulwart nach: Bei einer neuen, vollen Spule rechnet es das Leergewicht aus, bei einer angebrochenen nimmt es das deiner anderen Spulen derselben Marke. Das Gewicht ist vorher schon gespeichert, antworten kannst du auch später. _(am Gerät noch nicht geprüft)_
- **Leergewicht einer leeren Spule:** **Spule ist leer** am Display fragt nach, speichert das Gewicht auf der Waage als Leergewicht und markiert die Spule als aufgebraucht.
- **Aufgebraucht, aber doch nicht leer:** Scannst du eine Spule, die als aufgebraucht gilt, sagt es ihre Karte, auch wenn du sie über ihre Nummer öffnest. Ein Tipp auf **Wieder in Benutzung** holt sie zurück; vorher legt Spulwart sie weder ins AMS noch ins Lager. _(am Gerät noch nicht geprüft)_
- **Leergewicht für die ganze Marke:** Sobald du von einer Marke eine leere Spule gewogen hast, trägt Spulwart ihr Leergewicht auf Wunsch bei allen anderen Spulen dieser Marke und Größe nach, denen es noch fehlt. _(am Gerät noch nicht geprüft)_
- **Mit dem Lineal schätzen:** Drei Durchmesser messen, und Spulwart schätzt, wie viel Filament auf einer angebrochenen Spule ist. Ein geschätzter Wert ist mit „≈“ gekennzeichnet, bis ein gewogener ihn ersetzt. _(am Gerät noch nicht geprüft)_
- **Eigene Spulenarten:** Name und Leergewicht einmal eintragen, danach im Dialog der Spule nur noch auswählen. Auf Wunsch wählst du ein Bild aus der Liste leerer Spulen: Es steht dann neben der Spulenart und im Dialog der Spule, so siehst du, welche Spule gemeint ist. Dort kannst du die Art auch wählen, indem du ihr Bild antippst. Dein Browser lädt die Bilder von GitHub, ohne Internet fehlen sie einfach.
- **Liste leerer Spulen:** Kennst du ein Leergewicht nicht, führt im Browser ein Link zu [Leergewichten mit Bildern](empty-spools.md), im Dialog der Spule und bei den Spulenarten. Neue Spulen kommen ohne Update der Firmware dazu.
- **Nachfragen, wenn das Gewicht nicht passt:** Ist eine Spule schwerer, als sie nach dem letzten Wiegen und den Drucken seitdem sein kann, speichert Spulwart nicht, sondern fragt: mit Beutel, andere Spule oder trotzdem speichern. Auch, wenn die Spule offenbar nicht richtig aufliegt. Ab wie viel Gramm gefragt wird, stellst du ein. _(am Gerät noch nicht geprüft)_
- **Rückgängig:** Nach dem Wiegen zeigt das Display Rest, Rest vorher und Unterschied. Ein Tipp stellt das alte Gewicht wieder her; was inzwischen gedruckt wurde, bleibt abgezogen. _(am Gerät noch nicht geprüft)_
- **Mit Beutel wiegen:** Einmal eintragen, was dein Beutel oder deine Dose mit Trockenmittel wiegt, dann zieht ein Tipp das Gewicht ab. _(am Gerät noch nicht geprüft)_
- **Filament ohne Anlegen wiegen:** Eine Spule auflegen, die leere Spule aus der Liste wählen, und die Waage zeigt nur das Filament. _(am Gerät noch nicht geprüft)_
- **Tara und Kalibrierung:** Am Display und im Browser, am Ende mit Gegenprobe. Tippe auf die Anzeige der Waage für das Gewicht in großen Ziffern.
- **Selbstdiagnose:** Fehlt der Leser oder die Waage, setzt sie aus, kommt sie nicht zur Ruhe oder stimmt der Nullpunkt nicht, sagt es das Display unten in einer Zeile und der Browser unter **Einstellungen → Info**. Dort steht auch, was du prüfen kannst. _(am Gerät noch nicht geprüft)_
- **Liste „bitte wiegen“:** Sammelt Spulen, deren Verbrauch nicht genau bekannt ist oder die nach einem Druck aus dem AMS kamen.

![Einstellungen der Waage im Browser: Gewicht, Nachfragen bei unpassendem Gewicht, Kalibrierung.](img/w-scale.png)

## Lagerorte

Im Browser unter **Lager**.

- **Orte mit und ohne Plätze:** Regale mit bis zu 999 nummerierten Plätzen, Kisten ohne Nummern, höchstens 100 Orte.
- **Räume, Regale, Ebenen:** Orte lassen sich ineinander legen, zum Beispiel ein Raum mit einem Regal, dessen Ebenen und darin links, Mitte und rechts, bis zu sechs Stufen tief. Die Lagerseite zeigt sie wie im echten Regal nebeneinander, egal wie breit das Fenster ist. [So geht es](guide.md#räume-regale-und-ebenen) _(am Gerät noch nicht geprüft)_
- **Eigene Reihenfolge:** Verschiebe die Orte mit der Maus, dem Finger oder den Pfeilen oder sortiere sie alphabetisch. Display und Auswahllisten folgen ihr. _(am Gerät noch nicht geprüft)_
- **Vorschlag beim Einlagern:** Zuerst der eigene Platz der Spule, sonst ein Ort, an dem schon gleiches Material oder dieselbe Marke liegt.
- **Lagerort nach dem Wiegen:** Hat eine Spule noch keinen Ort, fragt das Display nach dem Wiegen danach. Lässt sich abschalten. _(am Gerät noch nicht geprüft)_
- **Nicht eingelagert:** Zeigt, welche Spulen aus dem AMS kamen und noch nicht zurück an ihrem Platz sind.
- **Trocken gelagert:** Markiere einen Ort, zum Beispiel eine dichte Box mit Trockenmittel. Dort zählt ein Tag seit dem Trocknen nur als Viertel. _(am Gerät noch nicht geprüft)_
- **Regallicht:** Ein LED-Streifen am Regal zeigt weiß, wo eine Spule liegt, und grün, wohin sie gehört. Dafür brauchst du ein Gerät mit der freien Firmware WLED. _(am Gerät noch nicht geprüft)_

![Lagerorte im Browser: ein Raum mit einem Regal mit Plätzen, einer Trockenbox und einer Kiste.](img/w-storage.png)

## Drucker und AMS

Erprobt mit dem Bambu Lab H2C.

- **Namen wie am Drucker:** Die AMS heißen AMS-A, AMS-B und so weiter, ihre Fächer A1 bis A4, B1 bis B4. Ein AMS HT ist AMS HT-A, sein einziges Fach HT-A.
- **Status:** Zustand, Fortschritt, Schicht, Restzeit und voraussichtliches Ende, dazu die Temperaturen von Düsen, Bett und Kammer, soweit der Drucker sie meldet.
- **Soll-Temperatur:** Was gerade heizt, steht in der Web-App mit Ist- und Soll-Temperatur da, etwa „Bett 41 / 55°“.
- **Spulen auf einen Blick:** Im Browser zeigt ein Ring um jede Spule im AMS, wie voll sie ist; er wird gelb, wenn sie zur Neige geht. In der Mitte steht, wie viel noch darauf ist, darunter Material und Farbname. Ein Klick auf die Spule öffnet sie zum Bearbeiten, der kleine Knopf rechts oben daran weist dem Fach eine andere zu. _(am Gerät noch nicht geprüft)_
- **Einlegen ohne Tippen:** Spule scannen, einstecken: Spulwart erkennt das neu belegte Fach und ordnet sie zu.
- **Spule von Hand zuordnen:** Am Display oder im Browser. Passendes Material und ähnliche Farbe stehen oben, am Display die zuletzt hier benutzte Spule zuerst, danach neu angelegte.
- **Entnehmen:** Die Karte der Spule erscheint von selbst, mit Wiegen und Einlagern. Steckst du sie gleich wieder ein, bleibt alles, wie es war.
- **Fach am Drucker einstellen:** Material, Farbe, Temperaturen und Profil gehen beim Zuordnen an den Drucker, ebenso wenn du eine eingelegte Spule änderst. Steht im Fach schon dasselbe Material, bleibt sein genaueres Profil, die Bezeichnung richtet sich nach der Spule. Druckt das Fach gerade, geschieht es danach. Braucht [Schreibzugriff](guide.md#schreibzugriff-wenn-du-ihn-möchtest).
- **Schreibzugriff:** Im Entwicklermodus des Druckers ohne weiteres Zutun, Spulwart erkennt ihn selbst. _(am Gerät noch nicht geprüft)_ Sonst mit dem Zertifikat aus deinem eigenen Bambu Studio.
- **Slicer-Profil:** Je Spule ein generisches wie „Generic PLA“, ein am Drucker gesehenes oder ein eigenes Profil aus Bambu Studio.
- **K-Wert:** Je Spule, Düse und Extruder aus der Tabelle des Druckers gewählt. _(am Gerät noch nicht geprüft)_
- **Bambu-Spulen im AMS:** Das AMS liest ihren Tag, Spulwart ordnet sie zu oder bietet an, sie anzulegen. _(am Gerät noch nicht geprüft)_
- **Pause, Fortsetzen, Stopp:** Am Display und im Browser, Stopp mit Rückfrage. Braucht Schreibzugriff.
- **Filament trocknen:** Im AMS 2 Pro und AMS HT: Temperatur und Dauer wählen, starten, beenden, Restzeit sehen. Der Vorschlag richtet sich nach dem empfindlichsten Material im AMS. Braucht Schreibzugriff.
- **Automatisch trocknen:** Beobachtet die Luftfeuchte je AMS und schlägt vor, was zu feucht ist. Nach deiner Freigabe trocknet Spulwart in Etappen von meist 6 Stunden, misst nach jeder und hört auf, sobald das Ziel erreicht ist. Mehrere AMS gleichzeitig, wenn der Strom reicht; während eines Drucks nur AMS, die er nicht braucht. Mit Verlauf der letzten sieben Tage; ab Werk aus. Auf der Seite **Status** ist die Feuchte grau, orange oder rot, je nachdem, wie weit sie [über dem Ziel](guide.md#automatisch-trocknen) liegt.
- **Nach Zeitplan trocknen:** In einem festen Zeitfenster, zum Beispiel nachts: von allein an gewählten Wochentagen, wenn ein AMS deutlich zu feucht ist, oder nach deiner Freigabe. Schaltet Drucker und AMS dafür über ihre Steckdosen ein und danach wieder aus.
- **Meldungen des Druckers:** Code, Stufe und betroffenes Fach. Ein QR-Code oder Link führt zur Beschreibung des Herstellers. In der Web-App blendet das **X** sie aus, bis eine neue Meldung kommt oder eine alte wiederkehrt, für jeden Browser einzeln. Wieder hervorholen: **Status → Technische Details**.
- **Mehrere Drucker:** Bis zu drei. Ein Tipp auf den Namen schaltet um; Fehler oder Pause holen den betroffenen nach vorn. _(am Gerät noch nicht geprüft)_
- **Anderer Drucker unter derselben Nummer:** Trägst du eine andere Seriennummer ein, fragt Spulwart nach und vergisst dann Fachzuordnungen, Verlauf und das automatische Trocknen mit Zeitplan. Spulen und Steckdosen bleiben. _(am Gerät noch nicht geprüft)_
- **Externe Spulen ausblenden:** Je Drucker, im Browser und am Display. _(am Gerät noch nicht geprüft)_

![Fach im Browser antippen und eine Spule zuweisen.](img/w-slot.png)

## Verbrauch

Woher die Zahlen kommen, steht in der [Anleitung](guide.md#9-verbrauch-zählen).

- **Aus der Druckdatei:** Gramm je Filament und Fach, am Ende des Drucks von jeder Spule abgezogen. Gelesen wird direkt vom Speicher des Druckers.
- **Während des Drucks:** Anzeige, wie viel jede Spule bisher verloren hat und wie viel es laut Datei wird.
- **Bei Abbruch:** Gezählt wird bis zur erreichten Schicht, berechnet aus dem G-Code. Vor der ersten Schicht zählt nichts, auch wenn der Drucker schon Fortschritt meldet.
- **Automatischer Nachschub:** Läuft eine Spule leer und der Drucker macht mit einer anderen Spule desselben Filaments weiter, bekommt diese eine eigene Zeile „Nachschub ab Schicht n“, und jede Spule wird mit ihrem Teil belastet. Die leer gelaufene Spule wird auf 0 g gesetzt, wenn der Drucker sie leer gemeldet hat; sonst wird ihr Teil berechnet, und sie kommt auf die Liste „bitte wiegen“, wenn die Schichten nicht bekannt sind.
- **Ohne Druckdatei:** Die beteiligten Spulen kommen auf die Liste „bitte wiegen“.
- **Verlauf:** Die letzten Drucke mit abgezogener Menge je Spule und, wenn ein Preis eingetragen ist, den Kosten. Dazu zählt jede Spule, wie viel insgesamt mit ihr gedruckt wurde.
- **Drucke ohne Namen:** Startest du einen Druck vom Speicher des Druckers, meldet dieser keinen Namen. Spulwart zeigt dann den der Druckdatei.

## Steckdose

Für Shelly-Zwischenstecker, an denen der Drucker und die Netzteile der AMS hängen.

- **Einschalten:** Mit einem Tipp am Display oder im Browser. Spulwart verbindet sich danach von selbst mit dem Drucker.
- **Ausschalten:** Mit Rückfrage und nur, wenn nichts druckt, die Düse unter 50 °C ist, kein AMS trocknet und keine Firmware eingespielt wird.
- **Nach dem Druck ausschalten:** Je Druck wählbar. Wartet, bis alles abgekühlt ist. Ein neuer Druck hebt es auf, nur das ist _am Gerät noch nicht geprüft_.
- **Solange sie aus ist:** Spulwart versucht nicht, den Drucker zu erreichen. Es verbindet sich wieder, sobald die Steckdose an ist.
- **Kurze Aussetzer im WLAN:** Antwortet die Steckdose einmal nicht, bleibt der letzte Stand stehen. Erst nach vier vergeblichen Versuchen, etwa 20 Sekunden, gilt sie als nicht erreichbar.
- **Netzteile der AMS:** Eine Steckdose für jedes AMS HT und jedes AMS 2 Pro mit eigenem Netzteil, auf der Seite **Status** schaltbar. Das automatische Trocknen schaltet sie bei Bedarf selbst. Schaltet Spulwart den Drucker aus, von Hand oder nach dem Druck, gehen die Steckdosen seiner AMS mit aus; nur das ist _am Gerät noch nicht geprüft_.
- **Eine Steckdose für mehrere AMS:** Hängen mehrere Netzteile an einem Shelly, geht er an, sobald eines davon Strom zum Trocknen braucht, und erst aus, wenn alle fertig und abgekühlt sind.
- **Unterstützte Geräte:** Shelly der ersten Generation und ab der zweiten, mit und ohne Passwort. Der Verbrauch in Watt wird angezeigt, wenn der Shelly ihn misst.

## Anbindung

Für Hausautomation und eigene Programme, unter **Einstellungen → APIs**. Dort richtest du auch das Regallicht ein.

- **Home Assistant:** Druckzustand, Fortschritt, aktives Fach, Restgewicht je Fach, Waage und Inventar über MQTT. Home Assistant legt alles selbst an. Nur Meldungen, keine Befehle; Etiketten gehen einen eigenen Weg ohne MQTT. _(am Gerät noch nicht geprüft)_
- **Zugriffsschlüssel:** Bis zu acht, jeder mit Namen und dem Recht „lesen“ oder „lesen und ändern“, einzeln löschbar. Einstellungen, Update und das Steuern eines Drucks sind damit nie möglich. _(am Gerät noch nicht geprüft)_
- **OpenAPI:** Beschreibung der Schnittstelle zum Herunterladen vom Gerät.

## Zugang und Netz

- **Passwort:** Schützt die Weboberfläche. Ein Browser bleibt bis zu 180 Tage angemeldet. Wer mag, schaltet das Passwort im eigenen Netz ab.
- **Steuern extra gesichert:** Ist das Passwort abgeschaltet, bleiben Pause, Stopp, Steckdose und die Einstellungen zum automatischen Trocknen trotzdem gesperrt, bis du sie freigibst.
- **Falsches Passwort:** Nach jedem Fehlversuch wartet der Absender länger, bis zu einer Minute. Wer sich richtig anmeldet, wird von fremden Fehlversuchen kaum aufgehalten.
- **HTTPS:** Nach Wunsch, mit einem Zertifikat vom Gerät selbst. Der Browser warnt beim ersten Besuch. _(am Gerät noch nicht geprüft)_
- **Geheimnisse:** Passwörter, Zugangscode und Schlüssel lassen sich nur eintragen und ersetzen, nie wieder anzeigen.
- **WLAN:** Verbindet sich mit dem stärksten Access Point. Gewechselt wird erst, wenn der Empfang länger schwach ist und ein deutlich stärkerer da ist.
- **WLAN über USB:** Nach der ersten Installation im Browser trägst du das WLAN gleich dort ein, ohne Umweg über das Telefon. _(am Gerät noch nicht geprüft)_
- **Sprache und Zeitzone:** Deutsch oder Englisch, Zeitzone nach Region und Ort mit Sommer- und Winterzeit. Beides unter **Einstellungen → Allgemein → Sprache**, dort steht auch die Währung.
- **Design:** Dunkel, hell oder wie das System, für jeden Browser einzeln.
- **Breite der Seite:** Normal, breit oder das ganze Fenster, für jeden Browser einzeln unter **Einstellungen → Allgemein → Web**. Ist genug Platz, stehen auf der Seite **Status** alle AMS in einer Reihe.
- **Ereignisse:** Was seit dem letzten Start geschah: Drucke, Zuordnungen, Verbindungen, Fehler.
- **Log:** Die eigenen Meldungen des Geräts seit dem letzten Start unter **Einstellungen → Log**: laufend mitlesen, nach Wichtigkeit filtern, herunterladen. Lesbar für jeden, der die Web-App öffnen darf, also ohne Anmeldung nur bei „Web-Zugang ohne Passwort“. Nie mit einem Zugriffsschlüssel. _(am Gerät noch nicht geprüft)_
- **Info:** Zustand der Konsole (WLAN, Leser, Waage, Speicher, Version), Links zu Projektseite, Anleitung und veröffentlichten Versionen auf GitHub sowie alle Lizenzen unter **Einstellungen → Info**.

## Sicherung und Update

Unter **Einstellungen → Sicherung** und **Update**.

- **Automatisch auf SD-Karte:** Einstellungen verschlüsselt, Inventar als lesbare Datei. Ist der Speicher des Geräts leer, holt es die Einstellungen beim Start zurück. Jede Sicherung wird nach dem Schreiben zur Probe gelesen; erst dann ersetzt sie die vorige.
- **Exportieren und importieren:** Einstellungen als Datei mit eigenem Passwort, das Inventar als JSON-Zeilen, wahlweise angehängt oder als Ersatz.
- **Dateien auf der SD-Karte:** Ansehen und herunterladen im Browser, nur lesend.
- **Update über den Browser:** Datei hochladen; jeder offene Browser zeigt den Fortschritt und lädt danach neu. Startet die neue Version nicht, kehrt das Gerät zur alten zurück.
- **Abgesicherter Modus:** Nach drei schnellen Abstürzen hintereinander starten nur WLAN, Web-App, Inventar und Update, damit du die Ursache beheben kannst. Hilft auch das nicht, startet das Gerät die andere Version.
- **Zwei Versionen auf dem Gerät:** Die Seite **Einstellungen → Info** (unter „Technische Details“) und die Einstellungen am Display zeigen beide Plätze für die Firmware, ihre Version und welcher gerade läuft.
- **Update über das Netz:** Holt signierte Firmware von den Releases des Projekts bei GitHub oder von einer eigenen Adresse mit eigenem Schlüssel. Einmal am Tag sieht das Gerät nach einer neuen Version und meldet sie im Browser und auf dem Display; das lässt sich abschalten. Installiert wird nur, wenn du es anstößt, und nie während eines Drucks.
