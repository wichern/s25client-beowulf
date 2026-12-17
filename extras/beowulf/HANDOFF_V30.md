# Beowulf nach V30

## Spielclient und Trainingsumgebung

Der Spielclient verwendet die gemeinsame Bau- und Versorgungsentscheidung
aus `libs/s25main/ai/beowulf/construction_model.bin`, das vorhandene Modell
für Bauplätze, die Holzgewichte aus `timber_v15.txt` und die Kampagnengewichte
aus `campaign_v21.txt`. Die Kampagne steuert Rekrutierung, Angriffsmargen,
Garnisonen, Münzen und das Ausspielen eines Vorsprungs. Für neue Militärgebäude
wird ein Soldat eingeplant. Die Versionsnummern bezeichnen Versuchskombinationen.
Sie entsprechen keiner fortlaufend wachsenden Zahl von neuronalen Netzen.

Die reguläre AIFactory wendet `Beowulf::applyBundledCampaign()` an.
Die kleinen Gewichtssätze sind im Programm enthalten. `test_late_focus.py`
prüft sie gegen die Exporte. Die binären Baumodelle werden weiter über die
vorhandenen Pfade unter `RttrConfig::getSourceDir()` aufgelöst.
Bei einem Wechsel immer beide Gewichtsquellen prüfen und eine Vergleichspartie
mit demselben Seed und derselben Position ausführen.

Der Trainingsmodus der Factory lässt die Kampagnengewichte offen, damit
eigene Modelle und Experimente isoliert bleiben. Das betrifft insbesondere
`beowulf-battle` und `s25py`. Für die gebündelte Konfiguration in
`beowulf-battle` die Option `--beowulf-bundled-campaign` verwenden. Der
Spielclient und AIJH brauchen keine zusätzlichen Kommandozeilenoptionen.

## Auswahl des Standards

Je Serie wurden dieselben zehn Seeds auf Eigen2, Suempfe und WIRLAND in beiden
Startpositionen gegen AIJH bis 400000 GF mit dem Ziel Domination ausgewertet.
Ein Zeitlimit zählt als eigene Kategorie, auch bei einer deutlichen Führung.
Die folgenden Ergebnisse stammen aus drei gemeinsamen Serien mit je 60 Starts
ab 280200, 290200 und 300200. Die ersten beiden Serien wurden später zum
Training und zur Validierung von V30 herangezogen. Daher ist V30 aus diesem
Vergleich ausgeschlossen.

| Kampagne | Siege | Niederlagen | Zeitlimits |
|---|---:|---:|---:|
| V21 | 66 | 32 | 82 |
| V25 | 57 | 44 | 79 |
| V28 | 57 | 43 | 80 |

V21 hat hier die meisten Siege und die wenigsten Niederlagen. Die bisherige
Client-Konfiguration ohne Kampagnen- und Holzgewichte wurde nur auf der Serie
300200 nachgespielt und erreichte dort 13/20/27 gegenüber 24/9/27 für V21.
Die Vergleiche gelten für die getesteten Karten und den Gegner AIJH.

## Diagnose und V30

Von 26 früheren V28-Zeitlimits endeten acht mit einem Vorsprung bei Land und
Waren. Wirtschaftliche Überlegenheit war also nur in einer Teilgruppe das
Problem. Bei 20 der 26 Zeitlimits kam in den letzten 100000 GF kein Rekrut
mehr hinzu. In der Teilgruppe mit Vorsprung waren es vier von acht.
Von 1346 Messungen ohne angriffsbereite Truppen trotz Feindkontakt in dieser
Teilgruppe hatten 363 Soldaten im Lager und 335 überschüssige Truppen in
entfernten Garnisonen. Das sind wiederholte Beobachtungen derselben Partien.

V30 trainiert auf V28 die Konzentration der Fronttruppen, den Einsatz von
Katapulten, Rückbau und Angriffsmargen bei stagnierendem Vorsprung. Es gab
60 Trainings- und 36 Validierungspartien. Die zwei folgenden Testserien hatten
je zehn neue Seeds ab 300200 und 300300. Sechs V28-Zeitlimits wurden zu
Siegen, ein Sieg zum Zeitlimit. Alle 30 Niederlagen blieben bestehen.
Der Nettogewinn von fünf Siegen entfiel vollständig auf WIRLAND.

V30b überträgt die acht ausgewählten Gewichte unverändert auf V21. Das ist
ein nachträglicher Vergleich auf denselben Starts. Die beiden Serien sind
für diesen Vergleich keine unabhängige Bestätigung.

## Entscheidung nach 120 gepaarten Partien je Variante

| Kampagne | Siege | Niederlagen | Zeitlimits |
|---|---:|---:|---:|
| V21 | 46 | 19 | 55 |
| V28 | 39 | 30 | 51 |
| V30 | 44 | 30 | 46 |
| V30b | 43 | 19 | 58 |

V21 bleibt im Client aktiv. Ziel waren mehr Siege bei möglichst wenigen
Niederlagen. V30 hatte weniger Zeitlimits, verlor aber elf Partien mehr als
V21. Die Übertragung V30b verwandelte gegenüber V21 vier Siege in Zeitlimits
und ein Zeitlimit in einen Sieg. Alle Niederlagen blieben gleich. Eine
weitere Gewichtssuche auf diesen Starts ist nicht zu empfehlen. Die Ergebnisse
sind deskriptiv. Nur drei Karten und ein Gegner wurden untersucht.

## Stand der Übergabe

Der Release-Client, beowulf-battle und s25py wurden gebaut. 302 C++-Tests
und 65 Python-Tests bestanden. Sechs Läufe mit der gebündelten Kampagne
auf Seed 300200 lieferten dieselben vollständigen JSON-Daten wie die expliziten
V21- und V15-Dateien. Die Trainingsprogramme benötigen die originalen Karten
und die eingerichtete Spielumgebung. Die früheren Arbeitsverzeichnisse
liegen unter .tmp/t30. Für die Serie 300200 liegen V21 unter check/v21,
die bisherige Konfiguration unter check/old und V25, V28 und V30 unter eval.
Die Serie 300300 liegt unter confirm. Die beiden V30b-Tests liegen unter
transfer1 und transfer2.

## Reproduktion

Vom Repository-Stamm aus zuerst das Kernmodul bauen. Für reale Laufzeiten
die Release-Konfiguration verwenden. Das Trainingsprogramm sucht standardmäßig
unter build_Release/bin. Die Trainingsskripte erwarten extras/beowulf als
Arbeitsverzeichnis. Pro Versuch ein neues Ausgabeverzeichnis wählen.

    cmake --build build_Release --target s25Main beowulf-battle -j8
    cd extras/beowulf
    .venv/bin/python -m unittest discover
    .venv/bin/python train_late_focus.py .tmp/repeat30/train
    .venv/bin/python -m analysis.evaluate_campaign .tmp/repeat30/first v21 --seed 300200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/repeat30/first v28 --seed 300200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/repeat30/first v30 --seed 300200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/repeat30/first v30b --seed 300200 --pairs 10 --supply
    .venv/bin/python -m analysis.late_focus .tmp/repeat30/first/v30

Für die zweite Serie das Zielverzeichnis und den Seed auf 300300 ändern.
Die Auswertung liest die versionierten Modelldateien im Skriptverzeichnis.
Der Trainer schreibt seine Kandidaten getrennt unter dem angegebenen Ziel.
Die früheren Trainingsstarts für V28 bis V30 liegen in campaign_starts.json.
Spielprotokolle, Zwischenstände und Replays bleiben lokal unter .tmp.
[WIRLAND_FINDINGS.md](WIRLAND_FINDINGS.md) enthält die Methoden und historischen
Ergebnisse der vorherigen Versuche.
