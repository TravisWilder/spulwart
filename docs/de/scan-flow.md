[Überblick](../../README.de.md) · [Anleitung](guide.md) · [Funktionen](features.md) · [Technischer Aufbau](architecture.md) · [English](../en/scan-flow.md)

# Ablauf nach dem Scannen

Was am Display passiert, nachdem du einen NFC-Tag an den Leser gehalten hast: jede Karte, jede mögliche Eingabe und wohin sie führt. Zum Einstieg genügt die [Anleitung](guide.md#8-der-tägliche-ablauf), diese Seite ist zum Nachschlagen. _(am Gerät noch nicht geprüft)_

**Im Alltag brauchst du kaum etwas davon:** Scanne eine bekannte Spule und stecke sie ins AMS oder lege sie auf die Waage. Beides geht ohne Tippen.

## Auf einen Blick

![Ablaufbild: alle Schritte vom Scannen bis zum Einlagern, Einstecken und Wiegen, mit jeder Eingabe und der Nummer des nächsten Schritts.](img/scan-flow.svg)

Klicke auf das Bild, um es groß zu sehen. Jeder Schritt hat eine Nummer, im Bild und im Text dieselbe.

## Schritte und Eingaben

- **Erkennen:** [1 Tag an den Leser halten](#1-tag-an-den-leser-halten) · [2 Welche Karte kommt?](#2-welche-karte-kommt)
- **Unbekannter Tag:** [4 Unbekannter Tag](#4-unbekannter-tag) · [5 Neue Spule](#5-neue-spule) · [24 Aus einem AMS-Fach](#24-aus-einem-ams-fach) · [6 Spulenliste](#6-spulenliste) · [7 Noch ein Tag auf der anderen Seite?](#7-noch-ein-tag-auf-der-anderen-seite) · [23 Zweiter Tag oder andere Spule?](#23-zweiter-tag-oder-andere-spule)
- **Bekannte Spule:** [3 Karte der Spule](#3-karte-der-spule) · [8 In welches Fach?](#8-in-welches-fach) · [9 Spule ins AMS stecken](#9-spule-ins-ams-stecken) · [10 Karte des Fachs](#10-karte-des-fachs)
- **Lagern:** [13 Karte des Lagerorts](#13-karte-des-lagerorts) · [11 Wohin?](#11-wohin) · [12 Eingelagert](#12-eingelagert) · [22 Spule in der Hand](#22-spule-in-der-hand)
- **Wiegen:** [14 Spule auf die Waage legen](#14-spule-auf-die-waage-legen) · [15 Gewicht passt nicht](#15-gewicht-passt-nicht) · [16 Welche Spule?](#16-welche-spule) · [17 Neu oder angebrochen?](#17-neu-oder-angebrochen) · [18 Gewogen](#18-gewogen)
- **Mehr zur Spule:** [19 Karte über die Nummer](#19-karte-über-die-nummer) · [20 Ist die Spule leer?](#20-ist-die-spule-leer) · [21 Tag ansehen](#21-tag-ansehen) · [25 Tag löschen?](#25-tag-löschen)

In den Tabellen steht links, was du tun kannst. **Fett** ist ein Knopf; alles andere tippst du in einer Liste an oder tust es am Leser, an der Waage oder am AMS. Unter **Weiter** steht der nächste Schritt. „zu“ heißt, die Karte schließt, „bleibt“, sie bleibt offen.

### 1 Tag an den Leser halten

Das Display geht an. Dreierlei passiert gleichzeitig, egal welche Karte danach kommt:

| Fall | Weiter | Was passiert |
|---|---|---|
| Display | [2](#2-welche-karte-kommt) | entscheidet, welche Karte kommt |
| AMS | [9](#9-spule-ins-ams-stecken) | eine bekannte Spule gilt 2 Minuten als „in der Hand“ und wird beim Einstecken zugeordnet |
| Waage | [14](#14-spule-auf-die-waage-legen) | eine bekannte Spule ist 2 Minuten lang das Ziel; liegt der Tag weiter auf dem Leser, länger |

- Es zählt immer der zuletzt gescannte Tag: Ein unbekannter Tag oder der eines Lagerorts beendet für die Spule davor beides. Steckt sie schon in einem Fach, wird sie noch zugeordnet.
- Die 2 Minuten beginnen mit dem Wiegen neu.
- Bei einem unbekannten Tag merkt sich Spulwart den Tag 2 Minuten. Legst du in dieser Zeit eine Spule damit an, gilt sie als gerade gescannt.

### 2 Welche Karte kommt?

Spulwart prüft der Reihe nach, der erste Fall gilt:

| Fall | Weiter | Was passiert |
|---|---|---|
| Genau diese Spule wird gerade bearbeitet | bleibt | eine Auswahl oder Frage zu ihr ist offen ([5](#5-neue-spule), [6](#6-spulenliste), [8](#8-in-welches-fach), [11](#11-wohin), [15](#15-gewicht-passt-nicht), [17](#17-neu-oder-angebrochen), [20](#20-ist-die-spule-leer), [21](#21-tag-ansehen), [23](#23-zweiter-tag-oder-andere-spule), [24](#24-aus-einem-ams-fach), [25](#25-tag-löschen)): keine neue Karte |
| Frage [7](#7-noch-ein-tag-auf-der-anderen-seite) oder [23](#23-zweiter-tag-oder-andere-spule) ist offen, Tag unbekannt | [23](#23-zweiter-tag-oder-andere-spule) | gehört er zu dieser Spule oder schon zur nächsten? |
| Eine Auswahl ist offen, anderer Tag | bleibt | bei [5](#5-neue-spule), [6](#6-spulenliste), [8](#8-in-welches-fach), [11](#11-wohin), [24](#24-aus-einem-ams-fach): 6 s lang nur oben genannt. Als Antwort zählen: Spule fürs Fach in [6](#6-spulenliste), Lagerort in [11](#11-wohin) |
| Tag eines Lagerorts | [13](#13-karte-des-lagerorts) |  |
| Einlagern läuft, Spule bekannt | [12](#12-eingelagert) | in den 60 s nach [13](#13-karte-des-lagerorts) oder [12](#12-eingelagert): sofort eingelagert |
| Fach vorher angetippt, frei, Spule bekannt | [10](#10-karte-des-fachs) | die Spule kommt ohne Frage in dieses Fach |
| Spule bekannt | [3](#3-karte-der-spule) | ersetzt die Karte einer anderen Spule und Fragen, die von selbst kamen |
| Tag unbekannt | [4](#4-unbekannter-tag) |  |

- Während einer Kalibrierung der Waage bleibt deren Karte immer stehen.
- Eine aufgebrauchte Spule wird weder eingelagert noch in ein Fach gelegt: Es kommt immer [3](#3-karte-der-spule).

### 3 Karte der Spule

Tag einer bekannten Spule gescannt, oder zurück aus [7](#7-noch-ein-tag-auf-der-anderen-seite), [8](#8-in-welches-fach), [11](#11-wohin), [15](#15-gewicht-passt-nicht), [17](#17-neu-oder-angebrochen), [18](#18-gewogen), [20](#20-ist-die-spule-leer), [21](#21-tag-ansehen), [23](#23-zweiter-tag-oder-andere-spule).

| Bekannte Spule, gerade gescannt | Leerer Tag: „Tag beschreiben“ ist blau |
|---|---|
| ![Bekannte Spule, gerade gescannt](img/s-03.png) | ![Leerer Tag: „Tag beschreiben“ ist blau](img/s-03e.png) |
| **Fach A1 vorher angetippt: „In A1 legen“** | **Nach dem Wiegen: „Ändern“** |
| ![Fach A1 vorher angetippt: „In A1 legen“](img/s-03b.png) | ![Nach dem Wiegen: „Ändern“](img/s-03c.png) |
| **Aufgebraucht: „Wieder in Benutzung“** |  |
| ![Aufgebraucht: „Wieder in Benutzung“](img/s-03d.png) |  |

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **In A1 legen** | [10](#10-karte-des-fachs) | nur wenn vorher ein belegtes Fach angetippt war; dann blau und statt „Spule ist leer“ |
| **Einlagern** | [11](#11-wohin) | blau, wenn die Spule weder eingelagert ist noch in einem Fach steckt |
| **Fach wählen** | [8](#8-in-welches-fach) | nur nötig für ein AMS HT ohne Einfädeln und für externe Spulen |
| **Spule ist leer** | [20](#20-ist-die-spule-leer) |  |
| **Tag ansehen** | [21](#21-tag-ansehen) | dort auch: beschreiben und löschen |
| **Tag beschreiben** | bleibt | nur bei leerem Tag, statt „Tag ansehen“ und blau. Das Ergebnis steht auf der Karte |
| **Ändern** | [18](#18-gewogen) | neben „Gewicht übernommen“, bis 2 Minuten nach dem Wiegen |
| **Wieder in Benutzung** | [3](#3-karte-der-spule) | nur bei einer aufgebrauchten Spule; dort gibt es sonst nur „Tag ansehen“ |
| Spule ins AMS stecken | [9](#9-spule-ins-ams-stecken) | ohne Tippen |
| Spule auf die Waage legen | [14](#14-spule-auf-die-waage-legen) | ohne Tippen; das Ergebnis steht auf dieser Karte |
| Nach dem Wiegen abnehmen | [11](#11-wohin) | nur wenn der Platz offen ist |

**Tipp auf den Text:** schließt die Karte. **Keine Eingabe:** schließt 30 s, nachdem der Tag weg ist oder du zuletzt etwas berührt hast; liegt der Tag auf dem Leser, bleibt sie.

- Immer zwei Reihen Knöpfe, höchstens einer ist blau: was wahrscheinlich als Nächstes kommt.
- Steckt die Spule in einem Fach, steht es auf der Karte („In B2“).
- Steht unter dem Material „Auf der Waage liegt noch Spule 5“: Deren Gewicht ist schon gespeichert. Erst abnehmen.
- „Wieder in Benutzung“: Die Spule gilt als nicht eingelagert. Ein Rest von 0 g wird unbekannt, bis du sie wiegst; ihren Lagerplatz behält sie, wenn er noch frei ist.

### 4 Unbekannter Tag

Tag gehört zu keiner Spule und zu keinem Lagerort, oder zurück aus [5](#5-neue-spule), [6](#6-spulenliste), [21](#21-tag-ansehen), [23](#23-zweiter-tag-oder-andere-spule).

| Unbekannter Tag mit Angaben zum Material | Für Spule 1 beschrieben: „Mit Spule 1 verknüpfen“ |
|---|---|
| ![Unbekannter Tag mit Angaben zum Material](img/s-04.png) | ![Für Spule 1 beschrieben: „Mit Spule 1 verknüpfen“](img/s-04b.png) |

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Mit Spule 1 verknüpfen** | [7](#7-noch-ein-tag-auf-der-anderen-seite) | nur wenn Spulwart den Tag für diese Spule beschrieben hat und sie noch gibt |
| **Neue Spule** | [5](#5-neue-spule) |  |
| **Bestehende Spule** | [6](#6-spulenliste) | Tag einer Spule geben, die schon angelegt ist |
| **Tag ansehen** | [21](#21-tag-ansehen) |  |

**Tipp auf den Text:** schließt die Karte. **Keine Eingabe:** wie bei [3](#3-karte-der-spule).

- Bambu-Tags ohne Schlüssel bekommen einen eigenen Hinweis auf der Karte.

### 5 Neue Spule

„Neue Spule“ in [4](#4-unbekannter-tag), oder „Rückgängig“ in [7](#7-noch-ein-tag-auf-der-anderen-seite).

| Material wählen, Vorlage nehmen oder Angaben aus dem AMS | Ein anderer Tag kam dazwischen und wird nur oben genannt |
|---|---|
| ![Material wählen, Vorlage nehmen oder Angaben aus dem AMS](img/s-05.png) | ![Ein anderer Tag kam dazwischen und wird nur oben genannt](img/s-05b.png) |

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Übernehmen** | [7](#7-noch-ein-tag-auf-der-anderen-seite) | Angaben vom Tag; nur wenn dort ein Material steht |
| PLA PETG ABS ASA TPU PA PC | [7](#7-noch-ein-tag-auf-der-anderen-seite) | legt die Spule sofort an: nur Material, 1000 g, ohne Farbe |
| **Wie eine vorhandene Spule** | [6](#6-spulenliste) | Vorlage aus der Liste wählen |
| **Aus einem AMS-Fach** | [24](#24-aus-einem-ams-fach) | nur wenn ein Fach etwas meldet |
| **Zurück** | [4](#4-unbekannter-tag) |  |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

- Alles passt ohne Schieben auf die Karte.

### 6 Spulenliste

Aus [4](#4-unbekannter-tag) (Tag verknüpfen), aus [5](#5-neue-spule) (Vorlage) oder aus [10](#10-karte-des-fachs) (Spule für das Fach).

![Liste der Spulen: Welche bekommt diesen Tag?](img/s-06.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| Zeile, für einen Tag | [7](#7-noch-ein-tag-auf-der-anderen-seite) | Tag wird verknüpft; von einem Vorrat wird eine Spule abgetrennt |
| Zeile, als Vorlage | [7](#7-noch-ein-tag-auf-der-anderen-seite) | neue Spule mit denselben Angaben |
| Zeile, für ein Fach | [10](#10-karte-des-fachs) | Spule wird zugeordnet |
| **Weitere / Vorige** | bleibt | 5 Spulen je Seite |
| **Zurück** | [4](#4-unbekannter-tag) / [5](#5-neue-spule) / [10](#10-karte-des-fachs) | dorthin, wo du herkamst |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

- Oben stehen neue Spulen und solche, deren Gewicht zu dem auf der Waage passt (±15 g).
- Für ein Fach geht auch hier: Spule scannen statt antippen.

### 7 Noch ein Tag auf der anderen Seite?

Direkt nach dem Anlegen oder Verknüpfen.

![Spule 9 ist angelegt, Frage nach dem Tag auf der anderen Seite](img/s-07.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Rückgängig** | [5](#5-neue-spule) | nur nach dem Anlegen: Die Spule ist wieder weg, der Tag wieder unbekannt |
| Unbekannten Tag scannen | [23](#23-zweiter-tag-oder-andere-spule) | Spulwart fragt, ob er zu dieser Spule gehört |
| Denselben Tag noch einmal | bleibt | die 60 s beginnen neu |
| **Fertig** | [3](#3-karte-der-spule) |  |

**Tipp auf den Text:** schließt die Karte. **Keine Eingabe:** nach 60 s weiter mit [3](#3-karte-der-spule), wenn der Tag noch auf dem Leser liegt; sonst schließt sie.

- Kommt nicht bei Bambu-Tags und nicht, wenn die Spule schon einen zweiten Tag hat. In den Einstellungen abschaltbar; dann geht es gleich mit [3](#3-karte-der-spule) weiter, dort steht auch „Rückgängig“.

### 8 In welches Fach?

„Fach wählen“ in [3](#3-karte-der-spule), [11](#11-wohin), [19](#19-karte-über-die-nummer), oder von selbst, wenn beim Einstecken zwei Fächer fast gleichzeitig gefüllt werden.

![Alle Fächer mit Material und Farbe zur Auswahl](img/s-08.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| Fach antippen | [10](#10-karte-des-fachs) | gilt sofort; die Spule verlässt ihr altes Fach, eine andere in diesem Fach verliert ihre Zuordnung („Rückgängig“ in [10](#10-karte-des-fachs)) |
| **Zurück** | [3](#3-karte-der-spule) / [11](#11-wohin) / [19](#19-karte-über-die-nummer) | dorthin, wo du herkamst; kam die Frage von selbst, heißt der Knopf „Schließen“ |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

- Alle Fächer aller Drucker und die externen Spulen (wenn nicht ausgeblendet).

### 9 Spule ins AMS stecken

Ohne Tippen, bis 2 Minuten nach dem Scannen, Wiegen oder Entnehmen.

![Karte der Spule, sie steckt in A3 und wird gleich zugeordnet](img/s-09.png)

| Fall | Weiter | Was passiert |
|---|---|---|
| Ein Fach wird gefüllt | [10](#10-karte-des-fachs) | zugeordnet, wenn das Fach 5 s ruhig ist und das AMS fertig eingelesen hat |
| Zwei Fächer innerhalb von 3 s | [8](#8-in-welches-fach) | Spulwart fragt |
| Drucker nicht verbunden | nichts |  |
| AMS HT ohne Einfädeln | nichts | wird nicht erkannt: von Hand über [3](#3-karte-der-spule) → [8](#8-in-welches-fach) |

- Bis zur Zuordnung steht auf Karte [3](#3-karte-der-spule): „Steckt in A3, wird gleich zugeordnet ...“.
- Ist die Karte schon zu, steht im Hauptbild „Spule #4 bereit: ins AMS stecken“. Ein Tipp darauf öffnet [22](#22-spule-in-der-hand).
- Das Fach muss vorher mindestens 2 s leer gewesen sein. Fächer, aus denen gerade gedruckt wird, zählen nicht.

### 10 Karte des Fachs

Nach jeder Zuordnung, oder wenn du ein Fach im Hauptbild antippst.

| Eingesteckt und von selbst zugeordnet | Von Hand ersetzt: „Rückgängig“ holt die vorige zurück |
|---|---|
| ![Eingesteckt und von selbst zugeordnet](img/s-10.png) | ![Von Hand ersetzt: „Rückgängig“ holt die vorige zurück](img/s-10c.png) |

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Am Drucker einstellen** | bleibt | nur mit Schreibzugriff; das Ergebnis steht auf der Karte |
| **Andere Spule / Spule wählen** | [6](#6-spulenliste) |  |
| **Zuordnung lösen** | zu |  |
| **Rückgängig** | [10](#10-karte-des-fachs) | 2 min lang statt „Zuordnung lösen“, wenn von Hand eine andere Spule ersetzt wurde; beide sind wieder da, wo sie waren |
| **Schließen** | zu |  |
| Spule scannen | [10](#10-karte-des-fachs) | nur wenn du das Fach selbst geöffnet hast und es frei ist; sonst [3](#3-karte-der-spule) mit „In A1 legen“ |

**Tipp auf den Text:** schließt die Karte. **Keine Eingabe:** schließt nach 30 s, wenn gerade zugeordnet wurde, von selbst oder von Hand; ein angetipptes Fach bleibt offen, bis das Display dunkel wird.

- Das Einstellen am Drucker läuft nach dem Zuordnen von selbst. Meldungen: „Wird am Drucker eingestellt …“, „Drucker ist schon passend eingestellt“, „sobald die Spule im AMS steckt“, „Fach druckt gerade: wird nach dem Druck eingestellt“, „Kein Bambu-Profil …“.
- Meldet das Fach eine unbekannte Bambu-Spule, stehen hier „Anlegen“, „Zuordnen“ und „Später“.

### 11 Wohin?

„Einlagern“ in [3](#3-karte-der-spule), [19](#19-karte-über-die-nummer), [22](#22-spule-in-der-hand), oder von selbst nach dem Abnehmen von der Waage, wenn die Spule in keinem Fach steckt und nicht eingelagert ist.

![Lagerorte zur Auswahl, der Vorschlag ist blau](img/s-16.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| Lagerort antippen | [12](#12-eingelagert) | der Vorschlag steht vorn und ist blau; ist der Ort voll, kommt eine Fehlerkarte |
| Tag eines Lagerorts scannen | [12](#12-eingelagert) | wie antippen; nur wenn du „Einlagern“ getippt hast |
| **Fach wählen** | [8](#8-in-welches-fach) | nur wenn die Frage von selbst kam |
| **Zurück** | [3](#3-karte-der-spule) / [19](#19-karte-über-die-nummer) / [22](#22-spule-in-der-hand) | dorthin, wo du herkamst; kam die Frage von selbst, heißt der Knopf „Schließen“ |

**Tipp auf den Text:** nichts. **Keine Eingabe:** von selbst geöffnet: schließt nach 30 s; sonst bleibt sie, bis das Display dunkel wird.

- Die Frage nach dem Wiegen ist in den Einstellungen abschaltbar.

### 12 Eingelagert

Nach [11](#11-wohin), oder nach dem Scan einer Spule, solange das Einlagern läuft ([13](#13-karte-des-lagerorts)).

![Spule 4 ist eingelagert, Platz 7](img/s-17b.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Fertig** | zu | beendet auch das fortlaufende Einlagern |
| Nächste Spule scannen | [12](#12-eingelagert) | nur nach [13](#13-karte-des-lagerorts): Sie kommt an denselben Ort, die 60 s beginnen neu |
| Eine andere Karte öffnet sich | vorbei | beendet das fortlaufende Einlagern, auch eine Frage der Waage |

**Tipp auf den Text:** schließt die Karte, beendet das Einlagern. **Keine Eingabe:** schließt nach 10 s, nach [13](#13-karte-des-lagerorts) erst nach 60 s.

- Der Platz steht groß da, das Regallicht leuchtet (wenn eingerichtet). Die Spule verlässt dabei ihr Fach.
- Kein Platz frei: rote Karte mit „Schließen“, 15 s.

### 13 Karte des Lagerorts

Tag eines Lagerorts gescannt. Das Einlagern läuft ab jetzt 60 s.

![Regal A mit drei Spulen, bereit für die nächste](img/s-18.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| Spule scannen | [12](#12-eingelagert) | wird sofort hier eingelagert |
| **Fertig** | zu | beendet das Einlagern |
| **Tag beschreiben** | bleibt | nur bei beschreibbarem Tag |

**Tipp auf den Text:** nichts. **Keine Eingabe:** schließt nach 60 s.

### 14 Spule auf die Waage legen

Ohne Tippen, bis 2 Minuten nach dem Scan. Zählt ab 50 g, wenn das Gewicht 1 s ruhig ist.

| Fall | Weiter | Was passiert |
|---|---|---|
| Gewicht passt | [18](#18-gewogen) | gespeichert. Ist eine Karte dieser Spule offen ([3](#3-karte-der-spule), [7](#7-noch-ein-tag-auf-der-anderen-seite), [10](#10-karte-des-fachs), [12](#12-eingelagert), [22](#22-spule-in-der-hand)), steht es dort statt auf [18](#18-gewogen) |
| Zu schwer oder zu leicht | [15](#15-gewicht-passt-nicht) | noch nichts gespeichert |
| Leergewicht unbekannt | [17](#17-neu-oder-angebrochen) | Gewicht gespeichert, Rest noch offen |
| Eine Auswahl ist offen | wartet | das Ergebnis kommt, sobald die Auswahl zu ist |
| Vorige Spule liegt noch auf der Waage | wartet | ihr gespeichertes Gewicht bekommt keine andere; weiter, sobald sie abgenommen ist |
| Danach abnehmen, Platz offen | [11](#11-wohin) |  |

- Nach „Rückgängig“ ist das Gewicht auf der Waage wieder frei: Die Spule, die du als Nächstes scannst, bekommt es ohne Abnehmen.
- Das automatische Übernehmen ist in den Einstellungen abschaltbar.
- „Zu schwer“ heißt: mehr als 15 g über dem Gewicht, das nach dem letzten Wiegen und den Drucken seitdem zu erwarten ist (einstellbar). „Zu leicht“ heißt: weniger als das halbe Leergewicht.

### 15 Gewicht passt nicht

Aus [14](#14-spule-auf-die-waage-legen). Noch ist nichts gespeichert.

| Schwerer als erwartet | Zu leicht |
|---|---|
| ![Schwerer als erwartet](img/s-12.png) | ![Zu leicht](img/s-12b.png) |

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Mit Beutel** | [18](#18-gewogen) | zieht das Gewicht des Beutels ab; nur wenn es in den Einstellungen steht |
| **Andere Spule** | [16](#16-welche-spule) |  |
| **Trotzdem speichern** | [18](#18-gewogen) | über [17](#17-neu-oder-angebrochen), wenn das Leergewicht fehlt |
| **Nicht speichern** | [3](#3-karte-der-spule) / zu | nur bei „Zu leicht“ |
| Spule abnehmen | [3](#3-karte-der-spule) / zu | die Frage ist damit weg, nichts wird gespeichert |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis die Spule abgenommen wird.

- „3 / zu“: zurück zu [3](#3-karte-der-spule), wenn du von dort kamst und der Tag noch auf dem Leser liegt, sonst schließt die Karte.

### 16 Welche Spule?

„Andere Spule“ in [15](#15-gewicht-passt-nicht). Dieselbe Karte öffnet „Nr.“ im Hauptbild, dann führt ✓ zu [19](#19-karte-über-die-nummer).

![Zifferntasten für die Nummer der Spule](img/s-13.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| Nummer eintippen, ✓ | [14](#14-spule-auf-die-waage-legen) | das Gewicht auf der Waage zählt für diese Spule |
| Tag der richtigen Spule scannen | [3](#3-karte-der-spule) | ihr Gewicht wird gleich übernommen |
| **Schließen** | zu |  |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

### 17 Neu oder angebrochen?

Aus [14](#14-spule-auf-die-waage-legen), wenn das Leergewicht der Spule nicht bekannt ist.

![Frage, ob die Spule neu oder angebrochen ist, mit beiden Leergewichten](img/s-14.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Neu und voll** | [18](#18-gewogen) | Leergewicht = Gewicht minus Füllmenge |
| **Angebrochen** | [18](#18-gewogen) | übliches Leergewicht deiner Spulen dieser Marke; heißt „Übernehmen“, wenn nur dieser Wert in Frage kommt |
| **Später** | [18](#18-gewogen) | bleibt offen, auch im Browser zu beantworten |

**Tipp auf den Text:** nichts. **Keine Eingabe:** schließt nach 60 s, die Frage bleibt offen.

### 18 Gewogen

Aus [14](#14-spule-auf-die-waage-legen), wenn keine Karte dieser Spule offen ist; aus [15](#15-gewicht-passt-nicht), [17](#17-neu-oder-angebrochen) oder über „Ändern“ in [3](#3-karte-der-spule).

![Gewicht gespeichert, mit dem Rest vorher und dem Unterschied](img/s-15.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Fertig** | [3](#3-karte-der-spule) / zu | zurück zu [3](#3-karte-der-spule), wenn du von dort kamst und der Tag noch auf dem Leser liegt |
| **Rückgängig** | bleibt | das vorige Gewicht gilt wieder |
| **Mit Beutel** | bleibt | zieht den Beutel nachträglich ab |
| **Leergewicht auch für 2 andere** | bleibt | trägt es bei gleichen Spulen ohne Leergewicht nach |
| Spule abnehmen, Platz offen | [11](#11-wohin) |  |

**Tipp auf den Text:** schließt die Karte. **Keine Eingabe:** schließt nach 15 s, mit Hinweis nach 30 s.

### 19 Karte über die Nummer

Eine Nummer über „Nr.“ im Hauptbild, oder zurück aus [8](#8-in-welches-fach), [11](#11-wohin), [20](#20-ist-die-spule-leer).

![Dieselbe Spule, über ihre Nummer geöffnet](img/s-19.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Einlagern** | [11](#11-wohin) |  |
| **Fach wählen** | [8](#8-in-welches-fach) |  |
| **Spule ist leer** | [20](#20-ist-die-spule-leer) |  |
| **Wieder in Benutzung** | [19](#19-karte-über-die-nummer) | nur bei einer aufgebrauchten Spule, statt der drei anderen |
| **Schließen** | zu |  |
| Tag der Spule scannen | [3](#3-karte-der-spule) |  |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

### 20 Ist die Spule leer?

„Spule ist leer“ in [3](#3-karte-der-spule), [19](#19-karte-über-die-nummer) oder [22](#22-spule-in-der-hand).

![Rückfrage vor dem Leermelden, mit dem Leergewicht von der Waage](img/s-20.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Ja, sie ist leer** | zu | aufgebraucht, Fach frei; liegt sie auf der Waage, wird das ihr Leergewicht. Bestätigung für 6 s, 30 s mit Angebot für gleiche Spulen |
| **Zurück** | [3](#3-karte-der-spule) / [19](#19-karte-über-die-nummer) / [22](#22-spule-in-der-hand) | dorthin, wo du herkamst |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

### 21 Tag ansehen

„Tag ansehen“ in [3](#3-karte-der-spule) oder [4](#4-unbekannter-tag).

![Inhalt des Tags, er passt zu Spule 4](img/s-21.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Tag beschreiben** | bleibt | nur bei bekannter Spule und beschreibbarem Tag; blau, wenn der Tag die Daten dieser Spule nicht trägt |
| **Tag löschen** | [25](#25-tag-löschen) |  |
| **Zurück** | [3](#3-karte-der-spule) / [4](#4-unbekannter-tag) | schließt, wenn inzwischen ein anderer Tag da war |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

### 22 Spule in der Hand

Von selbst, wenn du eine Spule aus dem AMS nimmst, oder nach dem Scan über die Zeile „Spule #4 bereit“ im Hauptbild.

![Spule 4 aus A1 genommen](img/s-22.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Einlagern** | [11](#11-wohin) |  |
| **Spule ist leer** | [20](#20-ist-die-spule-leer) |  |
| **Ändern** | [18](#18-gewogen) | neben „Gewicht übernommen“, bis 2 Minuten nach dem Wiegen |
| **Nicht einlegen** | zu | das AMS wartet nicht mehr auf sie |
| **Schließen** | zu | das AMS wartet weiter |
| In ein Fach stecken | [9](#9-spule-ins-ams-stecken) |  |
| Auf die Waage legen | [14](#14-spule-auf-die-waage-legen) |  |

**Tipp auf den Text:** schließt die Karte. **Keine Eingabe:** schließt, wenn die 2 Minuten um sind.

### 23 Zweiter Tag oder andere Spule?

Unbekannten Tag gescannt, während [7](#7-noch-ein-tag-auf-der-anderen-seite) offen ist.

![Frage, ob der Tag auch zu Spule 9 gehört](img/s-23.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Ja, andere Seite** | [3](#3-karte-der-spule) | wird der zweite Tag der Spule; liegt sie auf der Waage, wird sie gleich gewogen |
| **Nein, andere Spule** | [4](#4-unbekannter-tag) | weiter mit dem neuen Tag; die erste Spule bleibt, wie sie ist |
| Einen der beiden Tags noch einmal | bleibt |  |
| Noch einen unbekannten Tag | [23](#23-zweiter-tag-oder-andere-spule) | dann geht es um diesen |
| Bekannte Spule scannen | [3](#3-karte-der-spule) | die Frage ist damit weg |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

### 24 Aus einem AMS-Fach

„Aus einem AMS-Fach“ in [5](#5-neue-spule).

![Fächer zur Auswahl, leere sind blass](img/s-24.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| Fach antippen (A1 … HT-A) | [7](#7-noch-ein-tag-auf-der-anderen-seite) | Material und Farbe aus dem Fach; die Spule gilt sofort als dort eingelegt |
| **Zurück** | [5](#5-neue-spule) |  |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

- Fächer, die nichts melden, sind blass und lassen sich nicht antippen.

### 25 Tag löschen?

„Tag löschen“ in [21](#21-tag-ansehen).

![Rückfrage vor dem Löschen des Tags](img/s-25.png)

| Eingabe | Weiter | Was passiert |
|---|---|---|
| **Ja, löschen** | [21](#21-tag-ansehen) | der Tag ist leer und gehört zu keiner Spule mehr |
| **Zurück** | [21](#21-tag-ansehen) |  |

**Tipp auf den Text:** nichts. **Keine Eingabe:** bleibt, bis das Display dunkel wird.

## Gilt überall

- **Display dunkel:** Nach 5 Minuten ohne Berührung, Scan oder neues Gewicht (einstellbar) schließen alle Karten, und das Einlagern ist beendet. Nur [15](#15-gewicht-passt-nicht), [17](#17-neu-oder-angebrochen) und eine Kalibrierung bleiben. Der erste Tipp weckt dann nur das Display.
- **X oben rechts:** Steht auf jeder Karte und schließt sie ganz, aus jeder Tiefe. Eine offene Frage bleibt damit unbeantwortet: Ein Gewicht, das nicht passt ([15](#15-gewicht-passt-nicht)), wird nicht gespeichert, das Einlagern ([12](#12-eingelagert), [13](#13-karte-des-lagerorts)) ist beendet. „Zurück“ geht nur einen Schritt zurück.
- **Neben die Karte tippen:** Schließt nichts. Trifft der Finger dort einen Knopf oder ein Fach des Hauptbilds, wirkt er.
- **Karten mit einer Auswahl:** [5](#5-neue-spule), [6](#6-spulenliste), [8](#8-in-welches-fach), [11](#11-wohin), [16](#16-welche-spule), [19](#19-karte-über-die-nummer), [20](#20-ist-die-spule-leer), [21](#21-tag-ansehen), [23](#23-zweiter-tag-oder-andere-spule), [24](#24-aus-einem-ams-fach), [25](#25-tag-löschen): Ein Tipp daneben oder ein neues Gewicht nimmt sie nicht weg. Das Ergebnis der Waage kommt danach.
- **Von selbst:** Karten nach dem Einstecken, Entnehmen und Abnehmen erscheinen nur, wenn nichts anderes offen ist oder die offene Karte zu derselben Spule gehört.
- **Einstellungen, die den Ablauf ändern:** Gewicht automatisch übernehmen, ab wie viel Gramm nachgefragt wird, Gewicht des Beutels, Frage nach dem zweiten Tag ([7](#7-noch-ein-tag-auf-der-anderen-seite)), Frage nach dem Platz ([11](#11-wohin)), Zeit bis zum dunklen Display.
