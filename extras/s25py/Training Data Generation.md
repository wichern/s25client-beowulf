Das ist eine sehr gute Frage. Die erfreuliche Antwort ist: **Du brauchst wahrscheinlich deutlich weniger Spiele, als du zunächst vermutest.** Entscheidend ist nicht die Anzahl der Spiele, sondern die Anzahl der **BuildLocation-Entscheidungen**.

## Rechne lieber in Entscheidungen als in Spielen

Angenommen eine typische Partie enthält:

* 30–50 Gebäude in der Anfangsphase
* davon vielleicht 20–40 Entscheidungen, die dein Agent treffen soll (Straßen und Spezialfälle ausgenommen)

Dann erhältst du ungefähr:

```text
1 Spiel  ≈ 30 Trainingsbeispiele
100 Spiele ≈ 3.000 Trainingsbeispiele
1.000 Spiele ≈ 30.000 Trainingsbeispiele
10.000 Spiele ≈ 300.000 Trainingsbeispiele
```

Das ist die relevantere Größe.

---

## Für den ersten Prototyp

Ich würde sehr klein anfangen.

### Meilenstein 1

**10–20 Spiele**

Ziel:

* Funktioniert das Logging?
* Sind alle Features plausibel?
* Sind die Labels korrekt?
* Kann Python die Daten laden?

Noch kein ernsthaftes Training.

---

### Meilenstein 2

**100–200 Spiele**

Das ergibt ungefähr:

```text
3.000–8.000 Entscheidungen
```

Damit kannst du bereits ein erstes kleines Netz trainieren und prüfen:

* Sinkt der Trainingsverlust?
* Kann das Netz den Expert imitieren?
* Gibt es offensichtliche Fehler in den Features?

---

### Meilenstein 3

**1.000+ Spiele**

Jetzt hast du vermutlich:

```text
30.000–50.000 Entscheidungen
```

Das ist bereits eine solide Datengrundlage für einen ersten BuildLocation-Agenten.

---

## Viel wichtiger als die Anzahl: Diversität

1000 identische Spiele auf derselben Karte bringen weniger als 200 abwechslungsreiche Spiele.

Ich würde deshalb möglichst früh variieren:

* verschiedene Karten
* verschiedene Startpositionen
* unterschiedliche Gegner
* unterschiedliche Zufalls-Seeds

Dadurch lernt das Netz Muster statt einzelner Karten.

---

## Ein Punkt, den ich von Anfang an messen würde

Ich würde während der Datengenerierung Statistiken sammeln, z.B.:

```text
BuildingType
----------------
Forester         8421
Woodcutter       8160
Sawmill          7933
Quarry           2910
Granite Mine      312
Gold Mine         287
...
```

Damit erkennst du sofort, wenn bestimmte Gebäudetypen kaum vorkommen. Das ist später wichtig, weil das Netz sonst diese Entscheidungen kaum lernt.

---

## Mein Vorschlag für dein Projekt

Ich würde die ersten Wochen so planen:

| Phase               |      Spiele | Ziel                                     |
| ------------------- | ----------: | ---------------------------------------- |
| Pipeline testen     |          10 | Logging und Laden der Daten              |
| Erstes Netz         |         100 | Funktioniert das Training?               |
| Erste Evaluation    |         500 | Spielt der Agent ähnlich wie der Expert? |
| Gute Datengrundlage | 2.000–5.000 | Erste ernsthafte Imitation               |
| Vor RL              |     10.000+ | Robuste Initialisierung                  |

---

## Eine letzte Empfehlung

Ich würde die Daten nicht einfach "sammeln", sondern **versionieren**.

Zum Beispiel:

```text
dataset/
    v1/
        game_000001.npz
        game_000002.npz
        ...

    metadata.json
```

`metadata.json` könnte enthalten:

```json
{
    "feature_version": 1,
    "generator": "DefaultBot",
    "maps": ["AKARTE02.WLD", "AKARTE03.WLD"],
    "games": 1000,
    "samples": 37218
}
```

Das kostet fast nichts, macht deine Datensätze aber auch Monate später noch nachvollziehbar. Gerade bei einem längerfristigen Projekt wie deinem wird sich das sehr auszahlen.
