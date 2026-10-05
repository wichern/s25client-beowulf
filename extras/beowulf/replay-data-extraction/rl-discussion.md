Di., 23. Juni um 15:27
Ich entwickle eine eigene C++-Engine für ein Spiel ähnlich zu The Settlers II.

Ich möchte Machine Learning / Reinforcement Learning einsetzen, um einen Agenten zu trainieren, der das Spiel spielt.

Ich bin mir noch nicht sicher, ob ich einen Agent trainieren sollte, der alles kann, oder ob der Bot aus mehreren spezialisierten Agenten bestehen sollte (BuildOrder, BuildLocationSelection, RoadPlanner, AttackPlanner,...)


Bitte hilf mir dabei, eine geeignete ML-/RL-Architektur für diesen Anwendungsfall zu entwerfen und die benötigten Features, Trainingsdaten, Rewards und Netzarchitekturen zu diskutieren.

Für ein Spiel im Stil von Settlers II würde ich nicht mit einem einzigen monolithischen RL-Agenten beginnen.

Das Problem besitzt mehrere Eigenschaften, die End-to-End-RL extrem schwer machen:

    Sehr lange Zeithorizonte (eine gute Entscheidung zahlt sich erst 20–60 Minuten später aus)

    Gemischte Aktionsräume:

        diskrete Entscheidungen ("Baue Sägewerk?")

        räumliche Entscheidungen ("Wo genau?")

        graphbasierte Entscheidungen ("Wie soll die Straße verlaufen?")

    starke Hierarchie:

        Strategie

        Wirtschaft

        Expansion

        Militär

        Logistik

    sehr große Zustandsräume

Das ähnelt eher einem RTS wie StarCraft II als einem Brettspiel.
1. Empfohlene Gesamtarchitektur

Ich würde eine hierarchische Hybrid-Architektur bauen:

                    Strategic Manager
                            |
          -------------------------------------
          |            |           |          |
      Economy      Expansion    Military   Logistics
      Planner      Planner      Planner    Planner
          |            |           |          |
    BuildOrder   BuildingPos   Attacks    Roads

Dabei:
Ebene 1: Strategic Manager

Trifft alle 10–30 Sekunden Spielzeit Entscheidungen:

    Wirtschaft pushen

    neue Gebiete erschließen

    Militär aufbauen

    Angriff starten

    Verteidigung priorisieren

Output:

enum StrategicGoal
{
    Economy,
    Expansion,
    Military,
    Defense,
    Attack
};

Ebene 2: Spezialisierte Agenten
BuildOrder Agent

Fragen:

    Nächstes Gebäude?

    Prioritäten?

Output:

Build Farm
Build Lumberjack
Build Quarry

BuildLocation Agent

Fragen:

    Wo soll das Gebäude hin?

Input:

    Karte

    Ressourcenlayer

    Straßen

    aktuelle Wirtschaft

Output:

(x,y)

RoadPlanner

Fragen:

    Wie verbinde ich A und B?

Output:

Path

AttackPlanner

Fragen:

    Welche Ziele?

    Wie viele Soldaten?

Output:

Target + Force

2. Warum mehrere Agenten?

Bei Settlers-artigen Spielen haben unterschiedliche Probleme völlig unterschiedliche Strukturen.
Build Order

Klassisches RL.

Zustand:

Holz
Stein
Werkzeuge
Bevölkerung
Militär
Gebäudeanzahl

Aktionen:

Build Lumberjack
Build Farm
Build Mine
...

Perfekt für PPO.
Building Placement

Eigentlich ein Spatial Problem.

Input:

Map Layers

    Terrain

    Ressourcen

    Straßen

    Einflussgebiet

Output:

Heatmap

Perfekt für CNNs.
Road Planning

Eigentlich Graph Search.

Ein RL-Agent wird oft schlechter sein als:

A*
Dijkstra
Flow Optimization

Hier würde ich zunächst überhaupt kein RL verwenden.
3. Wo RL wirklich sinnvoll ist

Meiner Meinung nach gibt es vier Kernbereiche.
A. Strategic Manager

State:

Gesamtressourcen
Produktion
Militärstärke
Kartengröße
Territorium
Gegnerische Stärke

Actions:

Economy
Expand
Military
Attack
Defend

Reward:

+ Sieg

+ Territorium
+ Bevölkerung
+ Produktionskapazität

- Niederlage

B. Build Order Agent

State:

Gebäudevektor
Ressourcenvektor
Produktion
Bedarfe

Actions:

Gebäudetyp wählen

Reward:

+ Produktionssteigerung
+ Bevölkerungswachstum

- Ressourcenengpässe

C. Building Placement Agent

State:

Lokaler Kartenausschnitt

Actions:

Tile auswählen

Reward:

+ Produktionsoutput

z.B. Mine produziert viel Erz

D. Combat Agent

State:

Grenzgebäude
Soldaten
Gegner

Actions:

Angreifen
Nicht angreifen
Ziel wählen

Reward:

+ Erobertes Land
+ Zerstörte Gegner

- Verlorene Soldaten

4. State Representation

Hier steckt oft 80 % des Erfolgs.
Globale Features

struct GlobalFeatures
{
    float wood;
    float stone;
    float coal;
    float iron;
    float gold;

    float population;

    float militaryStrength;

    float territoryArea;

    float gameTime;
};

Produktionsfeatures

LumberjackCount
ForesterCount
SawmillCount

FarmCount
MillCount
BakeryCount

MineCount

Zusätzlich:

InputRate
OutputRate

z.B.

Wood/s
Stone/s
Iron/s
Bread/s

Diese Produktionsraten sind häufig wichtiger als die absoluten Lagerbestände.
Spatial Features

Mehrkanalige Karte:

Layer 0 Terrain
Layer 1 Trees
Layer 2 Stone
Layer 3 Coal
Layer 4 Iron
Layer 5 Gold

Layer 6 Roads
Layer 7 Buildings
Layer 8 Friendly Territory
Layer 9 Enemy Territory

ähnlich wie bei AlphaStar-artigen RTS-Systemen.
5. Netzwerkarchitektur

Ich würde zwei Arten von Netzen kombinieren.
Strategie-Netz

MLP

Input:

~100-300 globale Features

Architektur:

256
256
128

Output:

Strategische Aktion

Karten-Netz

CNN oder Vision Transformer

Input:

64x64xN

Output:

Heatmap

für:

    Gebäudeplatzierung

    Expansion

    Angriffsziel

6. Reward Design

Der schwierigste Teil.
Schlechter Reward

+1 Sieg
0 Niederlage

Das Training dauert ewig.
Reward Shaping

Beispiel:

+0.01 pro produziertem Holz
+0.05 pro neuem Gebäude
+0.1 pro neuem Territorium
+1 für Sieg

Aber vorsichtig:

Der Agent darf nicht lernen:

Holz farmen
und nie gewinnen

Potential Based Reward Shaping

Besser:

Reward =
TerminalReward
+
γΦ(s')
-
Φ(s)

mit

Φ(s)
=
EconomicStrength
+
MilitaryStrength
+
Territory

Dadurch bleibt die optimale Policy theoretisch erhalten.
7. Self-Play

Der wichtigste Punkt.

Training gegen:

Random Bot
↓
Rule Bot
↓
Frühere Versionen
↓
Aktuelle Versionen

wie bei:

    AlphaGo (vereinfacht gesagt)

    AlphaStar

Ohne Self-Play wird der Agent meist nur den eingebauten Gegner ausnutzen.
8. Was ich konkret bauen würde

Version 1:

Rule-Based Economy
Rule-Based Roads

RL:
- BuildOrder
- StrategicManager

Version 2:

Rule-Based Roads

RL:
- StrategicManager
- BuildOrder
- BuildingPlacement

Version 3:

Hierarchical RL

Top Agent:
    Strategy

Sub Agents:
    Economy
    Expansion
    Military

Für eine erste spielbare KI würde ich sogar noch konservativer starten:

    Regelbasierte komplette KI bauen.

    Alle Zustände/Aktionen loggen.

    Zuerst Imitation Learning auf Basis der Regel-KI trainieren.

    Danach mit PPO oder ähnlichen Verfahren per Self-Play weitertrainieren.

    Straßenplanung weiterhin algorithmisch (A*, Flussoptimierung, Netzwerkheuristiken) lösen.

Damit bekommst du deutlich schneller brauchbare Ergebnisse als mit einem vollständig end-to-end trainierten Settlers-Agenten.

Das ist tatsächlich einer der größten Nachteile von .npz: Nein, nicht sinnvoll.

Eine .npz ist ein ZIP-Archiv. Zwar kannst du mit cnpy::npz_save(..., "a") neue Arrays hinzufügen, aber bestehende Arrays lassen sich nicht erweitern. Das bedeutet:

samples.npy

kannst du nicht "anhängen". Du müsstest jedes Mal das komplette Array neu schreiben.
Es gibt im Wesentlichen vier Möglichkeiten
Option 1: Alles im Speicher sammeln (einfachste Lösung)

std::vector<BuildLocationSample> samples;

Am Spielende:

writer.write(samples);

Vorteile

    sehr einfach

    schnell

    perfekt für die ersten Monate

Wie viel Speicher brauchst du?

Nehmen wir an:

    40 Entscheidungen pro Spiel

    Observation ≈ 40 kB

Dann:

40 * 40 kB = 1.6 MB pro Spiel

Selbst bei 500 Spielen parallel wären das unter 1 GB. Da du wahrscheinlich Spiel für Spiel trainierst, ist das praktisch kein Problem.
Option 2: Eine .npz pro Sample

game0001/
    sample0001.npz
    sample0002.npz

Das würde ich nicht empfehlen.

Tausende kleiner Dateien machen Dateisysteme langsam.
Option 3: Eigenes Binärformat (mein Favorit langfristig)

Schreibe jede Entscheidung sofort hintereinander:

ofstream.write(sample);

Am Ende konvertierst du bei Bedarf nach .npz.

Vorteile:

    Streaming

    append möglich

    sehr schnell

Nachteil:

    kleiner eigener Loader

Option 4: HDF5 (meine Empfehlung, wenn du später groß skalieren möchtest)

Das ist genau das, wofür HDF5 entwickelt wurde.

Du kannst Datensätze anlegen wie:

global
candidates
building_type
label

und dann Zeile für Zeile anhängen:

append(sample)
append(sample)
append(sample)

Kein Problem.

Python:

import h5py

C++:

HighFive
H5Cpp

Was würde ich an deiner Stelle tun?

Da dein Ziel momentan ist:

    "Ich möchte die Pipeline testen."

würde ich nicht sofort HDF5 einführen.

Ich würde zunächst ganz pragmatisch arbeiten:

class BuildLocationDatasetWriter
{
    std::vector<BuildLocationSample> samples;
};

und am Ende des Spiels:

write_npz();

Das hält die Implementierung einfach und reicht für die ersten tausend Spiele völlig aus.
Falls du wirklich Streaming möchtest

Dann würde ich nicht .npz verwenden.

Ich würde direkt auf HDF5 setzen.

Der Aufwand ist zwar etwas größer, aber HDF5 bietet genau die Funktionen, die du suchst:

    anhängen

    komprimieren

    Teilbereiche lesen

    Metadaten als Attribute speichern

    von Python und C++ gleichermaßen unterstützt

Meine Empfehlung für dein Projekt

Ich sehe einen klaren Migrationspfad:

Phase 1 (jetzt)

    std::vector<BuildLocationSample>

    am Spielende → .npz

Phase 2 (wenn du >100.000 Samples hast)

    Umstieg auf HDF5

    Streaming während des Spiels

    keine Änderungen am Rest der Engine, nur am DatasetWriter

So investierst du jetzt wenig Zeit und hältst dir trotzdem den Weg für große Datensätze offen.

Fr., 10. Juli um 14:02
Ich habe die Struktur im npz noch nciht ganz verstanden. kannst du mir die nochmal aufmalen?

Sehr gerne. Ich glaube, wir müssen hier zwischen zwei Ebenen unterscheiden:

    Die logische Struktur (was du speicherst)

    Die physische Struktur einer .npz (wie NumPy das ablegt)

Die logische Struktur

Nehmen wir an, ein Spiel erzeugt 3 BuildLocation-Entscheidungen.

Dann hast du intern drei BuildLocationSample:

Sample 0
---------
BuildingType = Woodcutter
Global = [ ... 64 floats ... ]
Candidates = [128 x 32 floats]
ValidCount = 41
ChosenCandidate = 17

Sample 1
---------
BuildingType = Sawmill
Global = ...
Candidates = ...
ValidCount = 38
ChosenCandidate = 8

Sample 2
---------
BuildingType = Quarry
...

Das ist die logische Sicht.
Wie wird das in einer NPZ gespeichert?

Eine NPZ enthält mehrere Arrays, keine Objekte.

Also ungefähr:

game_000001.npz

├── building_type.npy
├── global.npy
├── candidates.npy
├── valid_count.npy
└── chosen_candidate.npy

Jede Datei ist einfach ein NumPy-Array.
building_type.npy

Shape

(3,)

Inhalt

[
    Woodcutter,
    Sawmill,
    Quarry
]

oder als Integer

[
    4,
    6,
    8
]

global.npy

Angenommen

64 globale Features

Dann:

Shape

(3, 64)

Also

Decision 0

[64 floats]

Decision 1

[64 floats]

Decision 2

[64 floats]

candidates.npy

Angenommen

128 Kandidaten

32 Features

Dann

Shape

(3, 128, 32)

Das bedeutet

Decision 0

128 Kandidaten

je 32 Features

Decision 1

128 Kandidaten

...

Decision 2

valid_count.npy

Shape

(3,)

Inhalt

[
41,
38,
52
]

chosen_candidate.npy

Shape

(3,)

Inhalt

[
17,
8,
21
]

Das ergibt zusammen

game_000001.npz

building_type
│
├── 4
├── 6
└── 8

global
│
├── [64 floats]
├── [64 floats]
└── [64 floats]

candidates
│
├── [128][32]
├── [128][32]
└── [128][32]

valid_count
│
├──41
├──38
└──52

chosen_candidate
│
├──17
├──8
└──21

Alle Arrays haben dieselbe erste Dimension.

Die erste Dimension ist immer:

    Anzahl der Entscheidungen.

Wie liest Python das?

Das Schöne daran:

data = np.load("game_000001.npz")

Jetzt kannst du schreiben:

building = data["building_type"]

global_obs = data["global"]

candidates = data["candidates"]

labels = data["chosen_candidate"]

und erhältst direkt:

building.shape

(3,)

global.shape

(3,64)

candidates.shape

(3,128,32)

Warum gefällt mir das so gut?

Weil PyTorch genau so arbeitet.

Ein Batch ist nichts anderes als:

Batch

↓

Mehrere Entscheidungen

Du brauchst später nur noch

batch = candidates[100:132]

und bekommst automatisch

Shape

(32,128,32)

Das ist bereits ein fertiger Mini-Batch.
Ich würde die Struktur noch leicht erweitern

Ich würde zusätzlich speichern:

decision_frame

Also:

Shape

(number_of_samples,)

Beispiel

[
1540,
1880,
2350
]

Das kostet fast nichts und hilft später enorm beim Debuggen. Wenn du dir eine fehlerhafte Entscheidung ansiehst, kannst du das Spiel genau an diesem Frame erneut laden und nachvollziehen, was passiert ist.
Ein Punkt, den ich gegenüber meiner früheren Empfehlung ändern würde

Je mehr wir über deinen Anwendungsfall sprechen, desto mehr überzeugt mich eine "eine Datei = ein Spiel"-Struktur. Ich würde sogar noch einen Schritt weitergehen und die .npz ausschließlich als numerischen Tensor-Container betrachten. Alles, was keine Trainingsdaten sind (Kartennamen, Seed, KI-Konfiguration usw.), würde ich konsequent in die zugehörige game_000001.json auslagern. Dann ist die .npz praktisch schon ein fertiger Trainingsbatch, und die JSON-Datei enthält nur die Informationen, die du zum Reproduzieren oder Analysieren des Spiels benötigst.

Kann ich auch dynamische Arraygrößen nehmen und mir die valid_count sparen?

Ja, theoretisch schon, aber es kommt darauf an, auf welcher Ebene du die dynamischen Größen meinst.
Fall 1: Dynamische Größe pro Spiel (Ja)

Angenommen, Spiel A hat 41 Entscheidungen und Spiel B hat 73.

Dann können die Arrays selbstverständlich unterschiedlich groß sein:

game_000001.npz

global            (41, 64)
candidates        (41, 128, 32)
labels            (41,)

und

game_000002.npz

global            (73, 64)
candidates        (73, 128, 32)
labels            (73,)

Das ist überhaupt kein Problem.
Fall 2: Dynamische Anzahl Kandidaten pro Entscheidung (Nicht als normales NumPy-Array)

Hier wird es schwieriger.

Angenommen:

Decision 1

37 Kandidaten

Decision 2

81 Kandidaten

Decision 3

12 Kandidaten

Dann hätte candidates eigentlich die Form

(37,32)
(81,32)
(12,32)

Diese drei Matrizen haben unterschiedliche Größen.

NumPy kann daraus kein einziges 3D-Array machen.

Es würde stattdessen ein dtype=object-Array erzeugen:

array([
    ndarray(shape=(37,32)),
    ndarray(shape=(81,32)),
    ndarray(shape=(12,32))
], dtype=object)

Das möchtest du für ML vermeiden.
Warum möchte man ein festes N?

Weil PyTorch dann direkt sagen kann:

batch.shape

(64,128,32)

Alle Samples haben dieselbe Form.

Das macht das Training extrem einfach.
Gibt es Alternativen ohne validCount?

Ja, und ich glaube, die könnten für dein Projekt sogar eleganter sein.
Möglichkeit 1: Padding + validCount (klassisch)

128 Kandidaten

37 gültig

91 Dummy-Einträge

Einfach und effizient.
Möglichkeit 2: Padding + Maske (meine heutige Präferenz)

Statt

uint32_t validCount;

würde ich eher speichern:

std::vector<uint8_t> candidateMask;

oder im Datensatz

candidate_mask

Shape

(numSamples,128)

Beispiel:

1 1 1 1 1 1 1 1
1 1 1 1 0 0 0 0

Das ist flexibler als validCount.

Warum?

Heute sind die gültigen Kandidaten wahrscheinlich immer die ersten N. Aber vielleicht möchtest du später Kandidaten herausfiltern oder sortieren, sodass ungültige Einträge dazwischen liegen. Eine Maske kann das ausdrücken, validCount nicht.
Möglichkeit 3: Alle gültigen Kandidaten dicht packen (wenn deine API das zulässt)

Das ist mein Favorit für deine Engine.

Du schreibst in Observation:

struct Observation
{
    std::vector<float> global;

    std::vector<float> candidates;

    uint32_t numCandidates;
    uint32_t candidateFeatureDim;
};

Und garantierst:

    candidates enthält nur gültige Kandidaten.

Dann brauchst du in der Engine kein validCount und keine Maske.

Beim Export in den Datensatz oder beim Erstellen eines Trainings-Batches füllst du auf maxCandidates auf und erzeugst dort eine Maske. So bleibt deine C++-API schlank, und das Padding ist ausschließlich ein Anliegen des ML-Trainings.
Meine Empfehlung

Ich würde die Verantwortlichkeiten trennen:

    Engine/API: liefert nur die tatsächlich vorhandenen Kandidaten (numCandidates reicht).

    DatasetWriter: entscheidet, ob und wie auf eine feste Größe aufgefüllt wird.

    Training: arbeitet mit gepaddeten Tensoren und einer Maske.

So hältst du deine Engine unabhängig vom verwendeten ML-Framework und kannst später jederzeit von Padding auf andere Batching-Strategien wechseln, ohne die C++-API ändern zu müssen.


