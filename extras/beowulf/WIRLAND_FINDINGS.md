# Beowulf – Übergabe zur gemeinsamen Bauentscheidung und zu WIRLAND

Stand 13. Dezember 2026. Der [bisherige Architekturüberblick](FINDINGS.md)
beschreibt die gebündelte Variante und das breitere Benchmarkprotokoll.
Diese Übergabe dokumentiert die anschließenden Experimente.

## Modell und Trainingsbefunde

- Ziel ist ein gelerntes Modell, das AIJH schlägt. Die optionale gemeinsame
  Bauentscheidung lernt einen kategorischen Zug über Gebäudetypen und
  Warten. Sie bündelt BuildOrder und Supply. AIJH führt die Bauaufträge
  aus, die Platzierungsgewichte bleiben in diesem Training eingefroren.
  Die gebündelten Modelle sind weiterhin der Vergleichsmaßstab.
- Die gemeinsame Entscheidung erreichte im gepaarten 64-Partien-Vergleich
  nach 2.000 Trainingspartien mit 100.000 GF **7 Siege, 33 Niederlagen,
  13 Führungen und 11 Rückstände am Limit**. Nach 640 längeren
  Trainingspartien mit maximal 400.000 GF waren es **7/32/12/13**.
  Der gebündelte Beowulf kam auf **13/30/9/12**. Der längere Lauf hatte
  289 regulär beendete Trainingspartien und 351 Zeitlimits.
- Bedarfsgesteuertes Eisen verlor im direkten 96-Paare-Test gegen die
  bisherige Verteilung (5 gegenüber 10 Siegen). Auf Eigen2 verbesserte
  eine kleine Werkzeugreserve den getesteten Bedarfsansatz ebenfalls
  nicht. Die späteren Versuche verwenden die bisherige Eisenzuteilung.
- Die PPO-Ablation zum Produktionsbonus startete für beide Varianten am
  selben Langpartien-Checkpoint. Je 384 Partien auf acht Karten, maximal
  250.000 GF. Im anschließenden 96-Paare-Test bis 400.000 GF gewann die
  Bonusvariante 9, die Kontrolle 7 Spiele. Sechs Kontrollpartien kippten
  zu einem Sieg, vier Siege in die andere Richtung. Frühe Produktion
  eignet sich hier als Diagnose, der Siegvorteil blieb klein.

## Was die WIRLAND-Spuren zeigen

| Versuch oder Diagnose | Ergebnis |
| --- | --- |
| Bonusmodell gegenüber Kontrollmodell | In zehn vollständigen Fenstern von GF 50.000 bis 75.000 verlor das Bonusmodell 23 fertige Kohleminen durch AIJH-Eroberungen, die Kontrolle drei durch Eroberung und eine durch eigenen Abriss. AIJH eroberte 87 bzw. 84 Militärgebäude. Beim Bonusmodell lagen mehr Minen im Wirkungsradius von Grenzgebäuden, und alle neun Eroberungen mit Minenverlust trafen auf genau einen stationierten Soldaten. |
| Sicherere Minenplätze | In den je Seed gleich langen Fenstern von GF 50.000 bis höchstens 75.000 gingen 10 statt 31 Kohleminen verloren. Minennahe Grenzbesetzung allein kam auf 26, beide Änderungen zusammen auf 17. Alle Varianten blieben ohne Sieg. Die Standortregel allein reduzierte Niederlagen von sieben auf vier und steigerte die Kohleförderung. |
| Versorgung und Rekrutierung danach | Die Standortvariante produzierte bis GF 75.000 im Paarvergleich 108 statt 96 Schwerter, rekrutierte aber 144 statt 150 Soldaten. Sie hatte bis GF 50.000 zehn statt 16 besetzte Brauereien und erzeugte 123 statt 252 Brunnenwasser. Die meisten gebrauten Biereinheiten erreichten ihr Lager. |
| Erster Brunnen und erste Brauerei vorziehen | Zusammen 638 statt 347 Einheiten Bier im Lager und 163 statt 144 Rekruten bis GF 75.000. Ein Sieg auf 73811. Nach GF 150.000 lag die Variante mit 65 gegenüber 108 neuen Rekruten zurück. Die Hütten hatten 62 % weniger besetzte Betriebszeit und lieferten 168 statt 429 Eisen. 73801 litt besonders unter fehlender Minennahrung und dem Gebietsverlust einer Hütte nach einem Katapulttreffer. Auf 73807 war ab GF 165.000 in den Stichproben kein Erz mehr im eigenen Gebiet. |
| Minennahrung und Ersatz ausgefallener Betriebe | Beide Maßnahmen zusammen erhöhten die Eisenproduktion ab GF 100.000 von 396 auf 533, ab GF 150.000 von 185 auf 210. Alle Varianten gewannen nur 73811. Im späten Fenster kamen trotz höherer Produktion insgesamt 127 statt 192 Eisen in den Waffenschmieden an. Von der Neuproduktion gingen 88 statt 40 direkt dorthin, aus den Lagern hingegen 38 statt 152. |
| Frühe Platzreservierung und Straßenprüfung für Waffenschmieden | Am gemeinsamen Partieende standen 29 fertige Schmieden in der Kontrolle, 33 mit Reservierung, 32 mit Straßenprüfung und 33 mit beiden. Schwerter: 269/448/278/447. Vorprüfung allein bzw. kombiniert verhinderte alle beobachteten Anschlussfehler in diesen Testarmen. Siege: 1/0/1/0. Alle zwölf Reservierungspartien blieben am Limit offen. |
| Militärische Wirkung der Reservierung | Im separaten Paarvergleich bis zum früheren Ende von Kontrolle und Reservierung: 526 statt 328 Rekruten, 15,1 statt 12,1 Frontsoldaten im Mittel, 199 statt 140 Eroberungen. AIJH kam gegen die Reservierung auf 735 Rekruten, 16,8 Frontsoldaten und 241 Eroberungen. Die Erfolgsquote abgeschlossener Angriffswellen blieb ähnlich (76,5 % statt 77,8 %). |

**Leitfälle.** Auf 73806 scheiterten ursprünglich zwei Schmiedebaustellen
am Straßennetz, später gab es keine geeignete Baufläche. Mit
Reservierung stand die erste Schmiede bei GF 37.920, mit Straßenprüfung
allein bei GF 166.468. Alle Varianten auf diesem Seed liefen bis zum
Limit. Auf 73800 hielt die Reservierung am Limit 88 % des besiedelten
Landes. In der Schlussphase stand in jedem der zehn Grenzgebäude nur
ein Soldat, der als Besatzung zurückbleiben musste. Auf den drei Seeds
mit Landführung gab es in den letzten 50.000 GF insgesamt einen Angriff
auf ein reguläres Militärgebäude und keine Eroberung. Der Kontrollsieg
auf 73811 verlief anders: Beowulf brannte das gegnerische Hauptquartier
bei GF 51.776 nieder. Der Dominationsmodus verlangt das gesamte
besiedelte Land. Eine Führung am Limit bleibt eine offene Partie.

## Wiederholen und weiterarbeiten

- **Protokoll:** WIRLAND, AIJH Hard, `domination`, maximal 400.000 GF.
  Beide Zufallsseeds identisch von 73800 bis 73811 setzen. Gerade Seeds
  spielen Beowulf auf Platz 0, ungerade auf Platz 1. Bei Zeitverläufen
  je Seed bis zum früheren Partieende der verglichenen Varianten zählen.
  Die Prozentwerte verschiedener Vergleichsfenster sind dadurch nicht
  direkt austauschbar. Separat ausweisen, welche Partien tatsächlich enden.
- **Checkpoint-Pfade relativ zu diesem Verzeichnis:** Das Bonusmodell ist
  `.tmp/ppo/supply-milestones/iter_0008/buildorder_model.bin`
  (SHA-256 `5148cfc19c19d5d0a7583978a2c452df1c51587ca0a09e2dafef7c33418cbbde`).
  Die Kontrolle ohne Bonus ist
  `.tmp/ppo/supply-no-bonus/iter_0008/buildorder_model.bin`
  (SHA-256 `49ea5b9fcab34d962bf10b747bed10189d3c523559961b41c80ccec7003b258f`).
  Die Trainingsartefakte und Rohlogs liegen lokal in `.tmp/` und sind
  gitignoriert. Ein frischer Clone braucht die Checkpoints separat.
- **Letzter Kontrolllauf:** Mit `beowulf-battle` und dem Bonus-Checkpoint
  `--beowulf-unified-construction --beowulf-protected-mine-sites
  --beowulf-early-well --beowulf-early-brewery --beowulf-mine-food
  --beowulf-mine-replacement` setzen. Bei einer Aufteilung nur den
  jeweiligen Testschalter ergänzen: `--beowulf-reserve-armory-site`
  und/oder `--beowulf-armory-road-check`. Der Kontrolllauf verwendet
  die bisherige Eisenzuteilung. Die experimentellen Schalter sind
  standardmäßig aus.
- **Diagnose:** `--trace-armory-causes --trace-supply-producers
  --trace-building-removal --trace-military-defense 400000
  --trace-recruitment --trace-brewing --stats-interval 5000`
  mit `--result-json` verwenden. Die jeweiligen `run.py`,
  `analyse.py`, `befund.md` und `vergleich_je_seed.csv` unter
  `.tmp/benchmarks/` bilden die lokale Versuchsakte. Die aktuellsten
  Ordner sind `wirland-armory-placement-test`,
  `wirland-armory-placement-followup` und
  `wirland-mine-defense-late-supply-paced`. Die erste
  ungebremste Ersatzvariante legte wiederholt nicht anschließbare
  Baustellen an. Die ausgewertete Regel wartet nach einer zusätzlichen
  Freigabe desselben Typs 6.000 GF.
- **Nächster Lernversuch:** Die Fortschritte bei Ressourcen und Waffen
  sind Zwischenziele. Auf den führenden Seeds mangelte es in der
  Schlussphase an wirksamen Angriffen. Ein sinnvoller nächster
  Vergleich ist eine gelernte Wahl von Truppenstärke und Angriffsziel
  mit Endspielsignalen und bereits ausgespielten, engen Alternativen.
  AIJH kann die Befehle weiterhin ausführen. Erst auf zusätzlichen
  Karten und neuen Seeds bewerten, ob der Ansatz Siege verlässlich
  erhöht. Die WIRLAND-Ergebnisse dienen zur Diagnose und zur Auswahl
  der nächsten Messung.

## Truppenverteilung auf drei Karten, 13. Dezember 2026

Der Versuch verwendet die gebündelten Modelle und die bisherige Angriffsregel.
Die WIRLAND-Sonderregeln aus dem vorherigen Versuch bleiben aus. Mit
`python3 analysis/train_garrison.py .tmp/benchmarks/garrison-v2` aus
`extras/beowulf` lässt sich der Lauf mit einem neu gebauten Release-Binary
wiederholen. Für jeden Lauf ein neues Ausgabeverzeichnis wählen.
`train.json` und `test.json` enthalten die Ergebnisse pro Start und Variante.

Alle 1.000 GF bewertet Beowulf besetzte Grenzgebäude der Kategorie Near.
Die vier Gewichte gelten für einen konstanten Term, die Anzahl sichtbarer
Ziele in Basisreichweite (höchstens vier), die Differenz zwischen
Basisreichweite und nächster Zieldistanz (ohne Ziel null) und die Kapazität.
Bei negativem Wert begrenzt die KI die Besetzung auf einen Platz für einen
Gefreiten. Der letzte stationierte Soldat bleibt unabhängig vom Rang.
Die beste Gruppe, das Ausbildungsgebäude, angegriffene Gebäude und Gebäude
mit laufenden Einsätzen bleiben ausgenommen. Die Spielengine regelt die
Rückkehr und Nachbesetzung. Ein freier Rückweg ist nicht garantiert.

Die Gittersuche vergleicht fünf vorgegebene Gewichtsvektoren mit der
Kontrolle auf DUELL, Yy, Bergruft und EISBERGE, Seed 75100, je beide
Startplätze bis 100.000 GF. Siege zählen +1, Niederlagen −1, am Limit
zählt die Landdifferenz geteilt durch die Summe der Landflächen.
Alle 48 Spiele liefen ins Limit. Die beste aktive Variante
`--beowulf-garrison="-2 2 1 -1"` lag mit 0,08434 knapp hinter der Kontrolle
mit 0,08440. `--beowulf-garrison="0 0 0 0"` aktiviert nur die Messung.

Der separate Vergleich umfasst die Seeds 75200 bis 75202, beide
Startplätze, Domination bis 200.000 GF. Ein Kontakt ist ein Messzeitpunkt
mit mindestens einem sichtbaren feindlichen Ziel in Basisreichweite eines
betrachteten Grenzgebäudes. Bereit bedeutet, dass mindestens eines dieser
Gebäude selbst nicht angegriffen wird und laut Spielengine mindestens
einen Soldaten zu einem solchen Ziel entsenden kann.

| Karte | Kontrolle bereit / Kontakte | Variante bereit / Kontakte |
| --- | ---: | ---: |
| Eigen2 | 181 / 475 | 181 / 445 |
| Suempfe | 99 / 287 | 307 / 368 |
| WIRLAND | 234 / 713 | 382 / 651 |
| Gesamt | 514 / 1475 | 870 / 1464 |

Die aggregierten Anteile gewichten längere Kontaktphasen stärker.
Die Stichproben sind voneinander abhängig. Sie erfassen weder die
Entscheidung der Angriffsregel noch die Erfolgsaussicht eines Angriffs.
In 20 der 961 Kontrollstichproben ohne verfügbaren Angreifer gab es
Soldaten in Lagern, in 166 mindestens ein Far-Gebäude mit mehr als
einem Soldaten. Die Kategorien können sich überschneiden. Mid-Gebäude
und Soldaten auf dem Weg bleiben hier unberücksichtigt.

Beide Varianten gewannen dieselben drei Partien auf Suempfe. Die Kontrolle
verlor sechs, die Variante sieben. Beide führten viermal am Limit.
Die Verteilung bleibt experimentell. Als Nächstes lohnt die getrennte
Messung, wie oft die KI trotz verfügbarer Soldaten wegen zu geringer
gemeinsamer Stärke verzichtet und was sie nach einem Angriff verliert.

## Goldstatistik und lokale Ränge

Die 18 Kontrollstarts erneut mit --trace-military-defense 200000 ausspielen.
Alle bisherigen Ergebnisfelder stimmten pro Partie überein. Auswertung mit
python3 analysis/gold_front.py .tmp/benchmarks/gold-front/*.json aus extras/beowulf.

Beim ersten Entsenden gegen ein reguläres Militärgebäude erfasst der Trace
die zuletzt in der 15-Minuten-Statistik sichtbare kumulierte Münzproduktion
und den nach Rang aufgeschlüsselten Pool für den Landangriff auf dieses Ziel.
Bei eingeschränkter Statistik bleibt der gegnerische Wert unbekannt.
Als hoch zählen die Ränge 3 und 4. Offene Wellen bleiben unberücksichtigt.

| Gegner hat mehr Münzen geprägt | Kein hoher Rang verfügbar | Mindestens ein hoher Rang verfügbar |
| --- | ---: | ---: |
| Nein | 64/82 erobert | 74/80 erobert |
| Ja | 45/68 erobert | 51/64 erobert |

Das sind 294 abgeschlossene Wellen aus 18 Spielen. Die Beobachtungen
innerhalb eines Spiels sind abhängig. Die bisherige KI wählt die Ziele
bereits nach Stärke aus. Der Vergleich sagt nichts über nicht gestartete
Angriffe, Verluste nach einer Eroberung oder den Nutzen von Katapulten aus.
Ältere Logs mit --stats-interval liefern separat ausgewiesen nur Näherungen
aus der letzten vorherigen Produktionsstichprobe und den im ersten Frame
entsandten Soldaten. Diese Zahlen sind mit der Tabelle nicht direkt vergleichbar.

## Gelernte Wahl zwischen Angriff, Verstärkung, Katapult und Warten

[train_front.py](train_front.py) optimiert eine lineare Bewertung je Aktion
gegen AIJH Hard. Der [gespeicherte Kandidat](front_v1.txt) lässt sich aus
diesem Verzeichnis mit `--beowulf-front-policy front_v1.txt` laden. Ohne
Schalter bleibt das bisherige Verhalten erhalten. Die [Anleitung](README.md)
beschreibt Eingaben, Aktionsgrenzen und Ausführung.

Drei Generationen mit sechs Kandidaten und vier Spielen pro Kandidat
ergaben 72 Trainingspartien bis 120.000 GF. Zwei Finalisten und die
Startgewichte spielten anschließend je sechs neue Starts bis 150.000 GF.
Die mittleren Bewertungen betrugen 0,152 und 0,203 gegenüber 0,002 für
die Startgewichte. Die zweite gelernte Variante wurde vor den Tests fixiert.
Die Bewertung zählt einen Sieg als +1 und eine Niederlage als −1.
Am Limit zählt die Landdifferenz geteilt durch die Summe der Landflächen.

Alle Testarme spielten gegen AIJH auf Eigen2, Suempfe und WIRLAND mit
beiden Startpositionen. Die kurze Serie verwendet Seeds 76600 bis 76602,
die lange Serie 76700 bis 76702. Innerhalb einer Serie sind die Starts
gepaart. Wegen der unterschiedlichen Seeds lässt sich der Effekt des
Zeitlimits allein daraus nicht ableiten. Die zusätzliche Kontrolle
verwendet die neue Zielwahl und greift bei jeder zugelassenen Gelegenheit
an. Die bestehenden Bau- und Wirtschaftsmodelle bleiben in allen Armen aktiv.

| Limit | Beowulf-Variante | Siege | Niederlagen | Führung am Limit | Rückstand am Limit |
| --- | --- | ---: | ---: | ---: | ---: |
| 200.000 | Bisher | 2 | 1 | 5 | 10 |
| 200.000 | Nur neue Zielwahl | 1 | 5 | 6 | 6 |
| 200.000 | Gelernt | 5 | 3 | 6 | 4 |
| 400.000 | Bisher | 1 | 5 | 8 | 4 |
| 400.000 | Gelernt | 3 | 6 | 6 | 3 |

Die gelernte Variante behielt alle drei bisherigen Siege. Fünf zuvor
offene Partien wurden zu Siegen, vier zu Niederlagen. Eine bisherige
Niederlage blieb offen. Auf WIRLAND gewann die gelernte Variante drei
von zwölf Partien, die Kontrolle keine. Im langen Vergleich lag die
mittlere Bewertung mit −0,135 nur knapp über der Kontrolle mit −0,150.
Bei dieser Stichprobe ist ein stabiler Vorteil offen.

Die gelernte Variante wählte über beide Testserien 749 Angriffe, 847
Verstärkungsversuche, 271 zusätzliche Katapultaufträge und 34.435-mal
Warten. Warten umfasst auch Situationen ohne zulässige Alternative.
Insgesamt wurden 99 Katapulte fertiggestellt, einschließlich der Aufträge
aus dem normalen Bauplan. Die Zahlen messen weder die Ankunft der
einzelnen Verstärkungen noch den kausalen Anteil der Katapulte an Siegen.
Die Aktivierung bleibt optional.

Die lokalen Rohdaten liegen in .tmp/benchmarks/front-v1/. Mit
python3 train_front.py .tmp/benchmarks/front-run --long aus extras/beowulf
lassen sich 72 Trainingsspiele, 18 Auswahlspiele und 90 Testspiele in einem
neuen Verzeichnis ausführen.

## Risiko nach eigenen Angriffen

Die [Auswertung](analysis/front_risk_pairs.py) betrachtet reguläre
Militärgebäude. Jede Beobachtung umfasst alle Soldaten, die ein Gebäude
im selben Frame zu einem Angriff entsendet. Das Ziel des Lernens ist eine
Eroberung dieses Ausgangsgebäudes innerhalb der nächsten 3.000 GF.
Unvollständige Beobachtungsfenster entfallen. Mehrere Abmärsche können
dieselbe Eroberung vorhersagen. Die Ergebnistabellen zählen diese Eroberung
nur einmal. Abrisse, Gebietsverlust ohne Eroberung und Angriffe auf
Hauptquartiere und Häfen sind in dieser Kennzahl nicht enthalten.

30 Trainingspartien mit front_v1 auf DUELL, ZIMA, EISBERGE, Iceland1 und
Feuertaufe ergaben 786 Beobachtungen. Die Zahl der Fälle mit späterer
Eroberung hing deutlich von der verbleibenden Besatzung und der Lage
beim Abmarsch ab.

| Ausgangsgebäude | Einer bleibt | Mehrere bleiben |
| --- | ---: | ---: |
| Bereits angegriffen | 27/32 | 3/6 |
| Kein laufender Angriff | 113/680 | 2/68 |

Die Angriffsplanung zählt Truppen aus angegriffenen Gebäuden nicht mit.
Der Spielbefehl übergibt jedoch nur eine Gesamtzahl. Bei der Ausführung
wählt die Engine die stärksten verfügbaren Soldaten auch aus solchen
Gebäuden. Deshalb bildet Beowulf für die Risikoprognose die Reihenfolge
der Engine nach. Der Zustand kann sich bis zur Ausführung noch ändern.

[Training](train_front_risk.py) per regularisierter logistischer Regression.
Verwendet werden Restbesetzung und Stärke, angeforderte Soldaten, Reserven
im Lager, Zahl und Nähe weiterer sichtbarer Militärgebäude des Gegners,
Zielentfernung und laufende Angriffe. Die Eingaben entstehen im Training
beim tatsächlichen Abmarsch und zur Laufzeit als Prognose für jeden
weiteren entsandten Soldaten. Die Reihenfolge der Engine begrenzt, welche
Soldaten sich zurückhalten lassen. Wenn die verbleibende Gruppe zu schwach
wäre, bewertet die Vier-Aktionen-Strategie die übrigen Optionen erneut.

Vier Schwellen wurden auf acht weiteren Starts pro Variante geprüft.
Die erste Auswahl (98. Perzentil) verringerte in den beiden Testserien
zusammen die Abmärsche aus bereits angegriffenen Gebäuden von 46 auf 25,
bei gleich langen Beobachtungsfenstern. Die Zahl der danach eroberten
Ausgangsgebäude über alle Abmärsche blieb bei 186 in beiden Varianten.
In der kurzen Serie wurde bei vier von fünf ersten Abweichungen dasselbe
Ziel schon 100 GF später erneut angegriffen.

Für den Folgeversuch wurden auf acht neuen Trainingsstarts je Kombination
drei Schwellen mit zwei Schutzdauern verglichen. Die Bewertung gewichtet
Spielergebnis, Landanteil am Limit, den Anteil der Verluste nach Abmarsch
und zusätzlich die Differenz zwischen Eroberungen und Verlusten.
[front_v2.txt](front_v2.txt) verwendet das 95. Perzentil und 500 GF.
Die Testkarten Eigen2, Suempfe und WIRLAND waren an der Anpassung der
Gewichte und der Auswahl der Parameter nicht beteiligt. Die zweite
Versuchsreihe verwendet neue Seeds. Alle Partien laufen gegen AIJH Hard
mit beiden Startplätzen und Domination. Die Vergleichsgruppe verwendet
jeweils front_v1.

### Vergleich der zweiten Variante gegen AIJH Hard

| Limit und Seeds | Modell | Siege | Niederlagen | Führung am Limit | Rückstand am Limit |
| --- | --- | ---: | ---: | ---: | ---: |
| 200.000, 77210–77212 | V1 | 3 | 2 | 9 | 4 |
| 200.000, 77210–77212 | V2 | 5 | 2 | 4 | 7 |
| 400.000, 77310–77312 | V1 | 4 | 2 | 9 | 3 |
| 400.000, 77310–77312 | V2 | 6 | 2 | 8 | 2 |

Die zuvor beschriebene erste Variante ohne Schutzdauer spielte auf
77200–77202 und 77300–77302. Die beiden Serien mit Schutzdauer betreffen
36 neue Karten-, Seed- und Sitzkombinationen. V2 erzielte vier zusätzliche
Siege, führte aber bei sechs Zeitlimits weniger. Der Vergleich reicht
nicht aus, um eine stabile Verbesserung der Spielstärke zu belegen.

Für die folgenden Werte endet jedes Paar mit dem früheren Partieende.
Abmärsche werden nur mit vollständigen 3.000 GF Nachbeobachtung gewertet.
Eroberungen zählen jeweils einmal, auch wenn sie in mehrere Fenster fallen.

| Kennzahl | V1 | V2 |
| --- | ---: | ---: |
| Abmärsche je Gebäude und Frame | 1.186 | 1.137 |
| Davon aus bereits angegriffenen Gebäuden | 44 | 14 |
| Eroberte Ausgangsgebäude binnen 3.000 GF | 148 | 141 |
| Alle eigenen durch Eroberung verlorenen Militärgebäude | 570 | 609 |
| Eigene Eroberungen | 425 | 463 |

Die Verluste nach Abmarsch blieben mit 12,5 und 12,4 je 100 Beobachtungen
fast gleich. V2 begrenzte in den vollständigen Partien 20 Angriffe und
wich bei 359 Entscheidungen auf eine andere Aktion aus. Wiederholte
Entscheidungen zum selben Ziel zählen dabei mehrfach.

In 24 Paaren ließ sich die erste abweichende Entsendung bei zuvor identischem
Verlauf der protokollierten Militärereignisse vergleichen. 67 Gebäude
entsandten in V2 bei dieser Gelegenheit weniger Soldaten. Binnen 3.000 GF
gingen 24 in beiden Varianten verloren, fünf nur in V1 und neun nur in V2.
Auf Eigen2, Seed 77211, Sitz 0, ab GF 49.620 blieb in V2 Gebäude 9913
erhalten, dafür fiel 8738. Eine hohe Verlustwahrscheinlichkeit identifiziert
also noch keine Situation, in der Zurückhalten die Eroberung verhindert.
Die folgende Entwicklung umfasst auch spätere Entscheidungen. Ein nächster
Lernversuch sollte die Differenz der Folgen zweier Aktionen im gleichen
Zustand vorhersagen.

Die 270 Partien liegen lokal unter .tmp/benchmarks/front-risk/.
[Reproduktion und Modellformat](README.md#source-building-risk).
V2 bleibt optional.

## V3 – jetzt angreifen oder 500 GF warten?

In 50 Partien gegen AIJH auf DUELL, ZIMA, EISBERGE, Iceland1 und Feuertaufe
wurden 226 Situationen zweimal aus demselben Spielzustand weitergespielt.
Ein Zweig greift ein bestimmtes Ziel sofort an, der andere pausiert die
Frontentscheidungen für 500 GF. Danach entscheidet jeweils V2. Das Fenster
endet nach insgesamt 4.000 GF oder am Spielende. Der Vergleich untersucht
damit einen Aufschub. Ein späterer Angriff bleibt möglich.

Nach dem Grundwert aus Spielausgang, Land, Militärstärke und Gebäudezahl
lag der sofortige Angriff 115-mal vorne, 103-mal hinten und achtmal gleichauf.
Bei 56 Zielen war vorab ein strategischer Gebäudewert sichtbar. In 24 dieser
Fälle wurde am Ziel mindestens ein wichtiges Gebäude zerstört, gegenüber 13
von 170 ohne sichtbaren Wert. Von den 37 Angriffen mit solchen Zerstörungen
lagen 21 beim Grundwert trotzdem hinten.

Die Wichtigkeit ist vorgegeben. Ein Hauptquartier zählt 10 Punkte, Hafen
und Lagerhaus je 5, Waffenschmiede, Eisenschmelze und Münzprägerei je 4,
Gold-, Eisen- und Kohlebergwerk sowie Katapult je 3, Sägewerk, Brauerei und
Schlosserei je 2. Benachbarte Hauptquartiere und Häfen überstehen einen
Gebietswechsel und zählen nur als direkte Ziele. V3 belohnt sowohl den
Unterschied der Nettozerstörung als auch den beim gewählten Ziel zerstörten
Wert, selbst wenn der zweite Zweig später dasselbe Ziel erobert. Die gelernte
Regression erhöht die Bewertung pro sichtbarem Wertpunkt um 0,128 bei sonst
gleichen Eingaben, bis zur Eingabegrenze von 30 Punkten.

V3 bewertet die nach der V2-Risikoprüfung möglichen Angriffe und wählt den
besten oberhalb der Schwelle. Falls keiner die Schwelle übertrifft, wartet
Beowulf. Ohne geeigneten Kandidaten bleibt die bisherige Frontsteuerung
zuständig. Der Kontrolllauf „Zeitpunkt“ verwendet denselben Ablauf ohne
Wertpunkte im Lernziel und in den Eingaben. In 48 separaten Kalibrierpartien
auf vier Trainingskarten ergaben sich Schwellen von −0,406 für den
Kontrolllauf und 0 für V3.

### Vergleich gegen AIJH

Eigen2, Suempfe und WIRLAND mit je drei Seeds und beiden Startpositionen
ergeben 18 Partien pro Zeile. Die kurzen Läufe verwenden Seeds 78200–78202,
die langen 78300–78302. Der Spielwert beträgt +1 für Sieg, −1 für Niederlage
und bei Zeitablauf die Landdifferenz geteilt durch die Summe beider Gebiete.
Für die Gebäude zählt je Start nur die Zeit bis zum frühesten Ende der drei
Varianten. Gezählt werden fertige wichtige Gebäude, die durch Eroberung oder
direkte Zerstörung fallen. Der Punktesaldo zieht eigene Verluste ab.

| GF-Limit | Variante | Siege | Niederlagen | Zeitlimit | Ø Spielwert | Gegner zerstört | Eigene verloren | Punktesaldo |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 200.000 | V2 | 5 | 1 | 12 | 0,339 | 108 | 156 | −77 |
| 200.000 | Zeitpunkt | 0 | 1 | 17 | 0,083 | 67 | 154 | −242 |
| 200.000 | V3 | 6 | 1 | 11 | 0,359 | 137 | 179 | −60 |
| 400.000 | V2 | 1 | 2 | 15 | 0,089 | 122 | 142 | −21 |
| 400.000 | Zeitpunkt | 3 | 2 | 13 | 0,134 | 92 | 168 | −186 |
| 400.000 | V3 | 2 | 4 | 12 | −0,034 | 104 | 222 | −307 |

Über beide Serien gewinnt V3 achtmal gegenüber sechs Siegen von V2 und
verliert fünfmal gegenüber drei Niederlagen. V3 wartet nur bei 55 von 924
Bewertungen mit geeigneten Kandidaten. Der Kontrolllauf wartet bei 3.655
von 4.438 Bewertungen. Warten erzeugt weitere Entscheidungsmöglichkeiten,
deshalb sind die Nenner unterschiedlich. Der positive Gebäudewert geht
mit einer hohen Angriffsbereitschaft einher. Auch die Schwellen und die
übrigen Gewichte unterscheiden sich zwischen den Varianten.

Besonders auf Eigen2 fällt der mittlere Spielwert im langen Test von
+0,046 bei V2 auf −0,410 bei V3. Insgesamt verliert V3 in den langen
Vergleichsfenstern 80 wichtige eigene Gebäude mehr als V2. Die Serien
verwenden unterschiedliche Seeds, sodass sich der Unterschied zwischen
ihnen nicht allein durch die Laufzeit erklären lässt. V3 bleibt optional.
Als nächstes bietet sich an, den direkten Zerstörungsbonus zu reduzieren
und spätere eigene Verluste über längere Zweigverläufe einzubeziehen.

Die Rohdaten liegen lokal unter `.tmp/benchmarks/front-value-final/`.
[Training und Auswertung](README.md#attack-timing-and-economic-target-value).

## V4 – Gebäude und Gegenangriffe über 20.000 GF

V4 ersetzt die V3-Zielbewertung. Die Risikoprüfung für die abgebenden
Gebäude und die Auswahl der übrigen Frontaktionen bleiben erhalten.
Die Alternative zum sofortigen Angriff ist weiterhin eine Pause von
500 GF bei den Frontentscheidungen. Anschließend spielt V2 weiter.

Auf den fünf V3-Trainingskarten mit Seeds 79100–79107 und beiden Sitzen
entstanden in 80 Partien 449 Paare. Nach dem neuen Lernziel war der
Angriff 239-mal besser, 160-mal schlechter und 50-mal gleichwertig.
Bei 117 Paaren endete mindestens ein Zweig vorzeitig. Dort zählt nur
der Spielausgang. In 332 Paaren liefen beide Zweige die vollen 20.000 GF.

| Messgröße im Angriffsverlauf | Höher | Niedriger | Gleich |
|---|---:|---:|---:|
| Eigene verlorene Einzelkämpfe | 163 | 125 | 44 |
| Eroberungen durch AIJH | 136 | 94 | 102 |
| Eigene zerstörte Gebäude | 80 | 92 | 160 |
| Produktionsvorsprung in Wareneinheiten | 169 | 158 | 5 |

Die Eroberungen umfassen alle gegnerischen Übernahmen im Zeitraum.
Ein unmittelbarer Gegenschlag an derselben Stelle ist damit nicht belegt.
Die Produktionsstatistik zählt alle erfassten Wareneinheiten gleich.
Der neue Ansatz bewertet zuerst die beobachtete Differenz der Produktion
bei unterschiedlichen Gebäudeverlusten beider Seiten. Diese Schätzung
ist ein schwacher Ausgangswert für die Regression auf sichtbare Gebäude
und den übrigen Spielzustand. Die V3-Punktetabelle beeinflusst noch die
Auswahl der Trainingssituationen. Ihr Eingabegewicht in V4 ist null.

| Gebäudetyp | Paare mit unterschiedlichem Nettoverlust | Geschätzte Warenbilanz je zusätzlichem gegnerischen Nettoverlust | Bereich bei Weglassen je einer Karte |
|---|---:|---:|---:|
| Holzfäller | 147 | +14,8 | +10,4 bis +17,0 |
| Münzprägerei | 36 | +9,7 | +6,8 bis +10,8 |
| Eisenbergwerk | 52 | +9,5 | +5,1 bis +13,0 |
| Kohlebergwerk | 100 | +6,3 | +2,8 bis +7,5 |
| Sägewerk | 106 | +4,1 | +2,0 bis +7,9 |
| Goldbergwerk | 34 | +3,5 | −0,2 bis +5,1 |

Diese Zusammenhänge erlauben keine isolierte kausale Bewertung eines Gebäudes.
Oft fallen mehrere Gebäude zugleich. Auch der Zeitpunkt der Zerstörung variiert.
Eine sichtbare Münzprägerei hat trotz positiver Produktionsschätzung im
fertigen Modell ein negatives Angriffsgewicht. Nur 27 Situationen zeigten
eine Münzprägerei. Die tatsächliche Eroberung und eigene Verluste bleiben
unsicher. Eine stabile Rangliste der Angriffsziele ergibt sich daraus noch nicht.

### Vergleich gegen AIJH auf neuen Startwerten

48 Kalibrierpartien auf vier Trainingskarten ergaben eine Schwelle von 490
bei einer Gewichtsskalierung von 1.000. Die Testkarten waren Eigen2,
Suempfe und WIRLAND mit beiden Sitzen. Für 200.000 GF wurden die Seeds
79200–79202 eingesetzt, für 400.000 GF die Seeds 79300–79302. Alle drei
Varianten spielten die gleichen Starts. Vergleiche mit der vorigen Serie
sind wegen der geänderten Startwerte nur eingeschränkt möglich.
Die Gebäudespalten umfassen alle durch Gebietswechsel oder direkten Angriff
zerstörten fertigen Gebäude bis zum frühesten Ende des jeweiligen Dreiervergleichs.
Der Spielwert folgt der Definition aus dem V3-Vergleich.

| GF-Limit | Variante | Siege | Niederlagen | Zeitlimit | Ø Spielwert | Gegner zerstört | Eigene verloren |
|---|---|---:|---:|---:|---:|---:|---:|
| 200.000 | V2 | 2 | 2 | 14 | 0,030 | 382 | 519 |
| 200.000 | V3 | 2 | 1 | 15 | 0,062 | 383 | 496 |
| 200.000 | V4 | 4 | 4 | 10 | −0,054 | 420 | 699 |
| 400.000 | V2 | 4 | 3 | 11 | 0,156 | 487 | 448 |
| 400.000 | V3 | 2 | 1 | 15 | 0,210 | 487 | 451 |
| 400.000 | V4 | 3 | 3 | 12 | 0,074 | 494 | 449 |

V4 gab insgesamt 620 Angriffsbefehle, V3 955 und V2 869.
In der langen Serie war der Verlust wichtiger Gebäude nach der alten
V3-Klassifikation mit 113 geringer als bei V3 (136) und V2 (149).
Über beide Serien verlor V4 jedoch 1.148 Gebäude aller Typen gegenüber
947 bei V3 und 967 bei V2. Der mittlere Spielwert lag bei V4 in beiden
Serien niedriger. V4 bleibt optional. Als nächster Vergleich bietet sich
an, bei abgelehnten Angriffen auch Verstärkung oder Katapultbau zuzulassen.
Derzeit pausieren dabei sämtliche Frontentscheidungen für 500 GF.

Die Rohdaten liegen lokal unter `.tmp/benchmarks/front-long/`.
[Training und Auswertung](README.md#long-term-attack-value-bwfr4).

## V5 – ein gemeinsames Modell für fünf Frontaktionen

V5 ersetzt alle drei bisherigen Kampfkomponenten durch eine gemeinsam
trainierte Matrix. Sie vergleicht Angriff mit allen verfügbaren Soldaten,
kleineren Angriff, Verstärkung, Katapultbau und Abwarten. Die Zielauswahl
bleibt regelbasiert und verwendet die V2-Priorität. Dafür ändern sich
gegenüber V3 und V4 sowohl die Zielauswahl als auch die Aktionsauswahl.
Der Vergleich misst den Gesamteffekt. Die Entscheidung verwendet weiterhin
die im Simulator bekannte Verteidigerstärke.

Ein kleiner Angriff entsendet mindestens die Hälfte der verfügbaren
Soldaten in der Reihenfolge des Spielbefehls. Ihre Stärke muss die der
Verteidiger übertreffen und mindestens ein weiterer Soldat bleibt zurück.
Verstärkung gibt über ein zeitweiliges Ranglimit einen Soldaten aus einem
anderen Gebäude für die reguläre Verteilung frei. Das garantiert keine
Ankunft an genau dieser Front. Katapultbau verlangt einen gültigen Platz.
Abwarten pausiert die Frontentscheidungen für 500 GF.

### Training

40 Partien auf DUELL, ZIMA, EISBERGE, Iceland1 und Feuertaufe mit Seeds
80100–80103 und 32 zusätzliche Partien auf DUELL und ZIMA mit Seeds
80104–80111 lieferten 300 Situationen. Alle fünf Aktionen waren 56-mal
möglich. Die 876 Zweige umfassen 140 volle Angriffe, 94 kleinere Angriffe,
224 Verstärkungen, 118 Katapultaufträge und 300 Warteentscheidungen.
Jeder Zweig läuft bis zu 20.000 GF. Nach der ersten Wahl übernimmt in
allen Zweigen dieselbe feste Ausgangsstrategie. Sie bevorzugt den vollen
Angriff, danach den kleineren Angriff, Katapultbau, Verstärkung und Warten.

Die Regression vergleicht die Differenzen aller 1.052 möglichen Paare
nach dem V4-Lernziel. Jede Situation bekommt insgesamt dasselbe Gewicht.
Der feste Gebäudebonus und die alte Risikobewertung bleiben abgeschaltet.
Stattdessen stehen unter anderem sichtbare Gebäudetypen, Reserven und
gefährdete Ausgangsgebäude als Merkmale zur Verfügung.

| Erste Aktion | Alternative | Besser | Gleich | Schlechter |
|---|---|---:|---:|---:|
| Kleiner Angriff | Voller Angriff | 43 | 14 | 37 |
| Verstärkung | Voller Angriff | 55 | 6 | 37 |
| Verstärkung | Kleiner Angriff | 42 | 8 | 28 |
| Voller Angriff | Warten | 62 | 8 | 70 |
| Kleiner Angriff | Warten | 41 | 9 | 44 |
| Verstärkung | Warten | 115 | 10 | 99 |
| Katapultbau | Warten | 50 | 14 | 54 |

Die Zeilen beziehen sich jeweils nur auf Situationen, in denen beide
Aktionen möglich waren. Das sind Vergleiche der Trainingszweige und
keine Siege gegen AIJH.

### Vergleich gegen AIJH

48 Kalibrierpartien auf vier Trainingskarten mit Seeds 80120 und 80121
ergaben eine Regularisierungsstärke von 60 bei den Kandidaten 10, 60 und
300. Der Test umfasst Eigen2, Suempfe und WIRLAND mit beiden Sitzen.
Die kurzen Partien verwenden Seeds 80200–80202, die langen 80300–80302.
Die drei Varianten spielten dieselben Starts. Der Spielwert beträgt +1
für einen Sieg, −1 für eine Niederlage und bei Zeitablauf die relative
Landdifferenz. Die Gebäudespalten umfassen alle durch direkten Angriff
oder Gebietswechsel zerstörten fertigen Gebäude bis zum frühesten
Partieende der drei Varianten pro Start.

| GF-Limit | Variante | Siege | Niederlagen | Zeitlimit | Ø Spielwert | Gegner zerstört | Eigene verloren |
|---|---|---:|---:|---:|---:|---:|---:|
| 200.000 | V3 | 6 | 2 | 10 | 0,283 | 405 | 426 |
| 200.000 | V4 | 5 | 3 | 10 | 0,087 | 447 | 531 |
| 200.000 | V5 | 3 | 4 | 11 | 0,062 | 179 | 487 |
| 400.000 | V3 | 7 | 2 | 9 | 0,387 | 483 | 467 |
| 400.000 | V4 | 7 | 1 | 10 | 0,477 | 634 | 431 |
| 400.000 | V5 | 6 | 1 | 11 | 0,315 | 433 | 520 |

V5 wählte in den vollständigen Partien 332 volle und 302 kleinere
Angriffe, 895 Verstärkungen, 161 Katapultaufträge und 10.744 Pausen.
Die Pausen enthalten auch Situationen ohne andere legale Aktion.
73 Katapulte wurden fertiggestellt. V3 stellte 130 und V4 121 fertig.
Die geringere Zerstörung gegnerischer Gebäude bei V5 fiel besonders in
der kurzen Serie auf. Die langen Partien hatten andere Startwerte.
Aus dem Vergleich ergibt sich kein gesicherter Vorteil von V5.

V5 bleibt optional. Ein nächster Versuch sollte mehrere Ziele mit derselben
Matrix bewerten und die Folgezustände mit der gelernten Strategie erzeugen.
Das würde die Abweichung zwischen Trainingsfortsetzungen und tatsächlichem
Spiel reduzieren. Die Rohdaten liegen lokal unter `.tmp/benchmarks/front-joint/`.
[Training und Auswertung](README.md#joint-five-action-policy-bwfr5).

## V6 – Zielvergleich und zwei Trainingsrunden

V6 verwendet weiterhin eine einzige Matrix für die fünf Frontaktionen.
Pro Entscheidung prüft es bis zu drei angreifbare Ziele in der bisherigen
Prioritätsreihenfolge. Für jedes Ziel berechnet es den Vorteil des vollen
und, falls möglich, des kleineren Angriffs gegenüber Warten am selben Ziel.
Verstärkung und Katapultbau beziehen sich weiterhin auf die Hauptfront.
Der Vergleich berücksichtigt also mehrere Angriffsziele, aber keine
alternativen Standorte für dieselbe Verteidigungsaktion.

Die ersten 24 Partien auf DUELL, ZIMA und EISBERGE mit Seeds 81100–81103
verwenden die V5-Gewichte bei aktivem Zielvergleich. Nach dem ersten
Lernschritt spielt das aktualisierte Modell weitere 24 Partien mit
Seeds 81110–81113. Beide Runden verwenden beide Startpositionen und
130.000 GF pro Hauptpartie. Die Zweige folgen nach der ersten Aktion
bis zu 20.000 GF der jeweils aktuellen Strategie. Jeder Lernschritt
passt die bisherigen Gewichte anhand der neuen Vergleiche an.
Die Regularisierung von 60 und das Lernziel stammen aus V5.

| Runde | Situationen | Mehrere Ziele | Zweige | Paarvergleiche |
|---|---:|---:|---:|---:|
| 1 | 73 | 19 | 326 | 682 |
| 2 | 62 | 6 | 205 | 311 |

Bei voller Truppenstärke schnitt das alternative Ziel gegenüber dem
vorrangigen Ziel 17-mal besser und 19-mal schlechter ab. Ein Vergleich
endete gleichwertig. Bei reduzierter Truppenstärke waren es 20 bessere
und fünf schlechtere Ergebnisse. Diese Vergleiche stammen aus nur 25
Situationen mit mehreren Zielen. Verschiedene Ziele desselben Spielstands
sind keine unabhängigen Stichproben.

### Vergleich gegen AIJH

Alle Varianten spielen auf Eigen2, Suempfe und WIRLAND mit beiden Sitzen.
Die kurzen Partien verwenden Seeds 81200–81202, die langen 81300–81302.
Die Kontrolle verwendet V5-Gewichte mit aktivem Zielvergleich. V6 bezeichnet
das Modell nach beiden Lernschritten. Der Spielwert folgt dem V5-Vergleich.
Die Gebäudespalten zählen fertige Gebäude, die durch direkten Angriff oder
Gebietswechsel bis zum frühesten Ende des jeweiligen Dreiervergleichs fallen.

| GF-Limit | Variante | Siege | Niederlagen | Zeitlimit | Ø Spielwert | Gegner zerstört | Eigene verloren |
|---|---|---:|---:|---:|---:|---:|---:|
| 200.000 | V5 | 4 | 4 | 10 | −0,047 | 246 | 577 |
| 200.000 | Kontrolle | 4 | 4 | 10 | +0,019 | 374 | 569 |
| 200.000 | V6 | 4 | 1 | 13 | +0,128 | 340 | 481 |
| 400.000 | V5 | 4 | 3 | 11 | −0,050 | 294 | 539 |
| 400.000 | Kontrolle | 3 | 5 | 10 | −0,083 | 297 | 524 |
| 400.000 | V6 | 2 | 6 | 10 | −0,118 | 370 | 555 |

Bei Spielende zählt der Sieg +1 und die Niederlage −1. Bei Zeitablauf
zählt die Landdifferenz geteilt durch die Summe der Landflächen.
Im Mittel liegt V6 mit +0,005 vor V5 mit −0,049. Bei identischen Starts
lag V6 gegenüber V5 13-mal vorne und 13-mal hinten, zehnmal gleichauf.
Gegenüber der Kontrolle waren es zwölf bessere und 14 schlechtere Werte
bei zehn Gleichständen. V6 gewann weniger Spiele als V5. Die beiden
Serien verwenden verschiedene Seeds. Die längere Laufzeit allein erklärt
den Unterschied zwischen den Serien daher nicht sicher.

V6 wich bei 200 von 690 Angriffen vom ersten Ziel ab. V5 gab 522
Angriffsbefehle. Die Zahl der Verstärkungsaufträge sank von 672 auf 179,
die der fertiggestellten Katapulte stieg von 49 auf 88. In den langen
Vergleichsfenstern verlor V6 201 wichtige Gebäude gegenüber 170 bei V5,
gemessen an der alten V3-Klassifikation. Ein genereller Vorteil von V6
ist nicht belegt. V6 bleibt optional. Für weiteres Training sollten
gezielt mehr Situationen mit mehreren Zielen gesammelt werden.

Die Rohdaten liegen lokal unter `.tmp/benchmarks/front-multi/`.
[Training und Auswertung](README.md#iterative-multi-target-front-policy-bwfr6).

## V6 mit zusätzlichen Trainingsdaten für die Zielauswahl

Die ursprünglichen V6-Runden enthielten nur 25 Entscheidungen mit
mehreren angreifbaren Zielen. Die Fortsetzung startet mit den Gewichten
aus `front_v6.txt`. Sie reserviert die Trainingszweige für Situationen mit
mindestens zwei möglichen Angriffszielen. Entscheidungen mit einem Ziel
bleiben Teil der Partie und verbrauchen kein Zeitfenster für die nächste
Stichprobe. Alle zulässigen Aktionen bleiben im Vergleich, einschließlich
Verstärkung, Katapult und Warten. Dieser Filter gilt nur im Training.

Beide Runden verwenden DUELL, ZIMA und EISBERGE mit beiden Sitzen und
145.000 GF pro Partie. Die Seeds sind 82100–82105 und 82110–82115.
Jeder Zweig läuft maximal 20.000 GF. Die zweite Runde verwendet die
Gewichte aus der ersten. Der Trainer verwirft den Lauf bei unvollständigen
Aktionsgruppen oder einer Stichprobe ohne zweites Ziel. Für je einen
ZIMA-Start pro Runde wurde das Ergebnis der Hauptpartie zusätzlich ohne
Trainingszweige reproduziert. Die JSON-Ergebnisse waren jeweils identisch.

| Runde | Partien mit geeigneten Situationen | Zwei Ziele | Drei Ziele | Zweige | Paarvergleiche |
|---|---:|---:|---:|---:|---:|
| 1 | 31 | 41 | 41 | 559 | 1.728 |
| 2 | 30 | 38 | 18 | 318 | 796 |
| Gesamt | 61 | 79 | 59 | 877 | 2.524 |

In den zusätzlichen 138 Situationen schnitt bei voller Truppenstärke
das alternative Ziel 82-mal besser und 104-mal schlechter ab als das
erste Ziel. Elf Vergleiche waren gleichwertig. Bei reduzierter Stärke
waren es 55 bessere, 72 schlechtere und vier gleichwertige Ergebnisse.
Diese Werte betreffen nur Paare, bei denen dieselbe Angriffsgröße an
beiden Zielen zulässig war. Mit drei Zielen sind mehrere Vergleiche pro
Spielstand möglich. Die Vergleiche sind daher nicht unabhängig.

### Vergleich gegen AIJH mit frischen Seeds

V5, V6 und die Fortsetzung spielen auf Eigen2, Suempfe und WIRLAND mit
beiden Sitzen. Für 200.000 GF werden die Seeds 82200–82202 verwendet,
für 400.000 GF die Seeds 82300–82302. Der Spielwert entspricht dem
vorigen V6-Vergleich. Zerstörte fertige Gebäude werden je Start bis zum
frühesten Ende der drei Varianten gezählt.

| GF-Limit | Variante | Siege | Niederlagen | Zeitlimit | Ø Spielwert | Gegner zerstört | Eigene verloren |
|---|---|---:|---:|---:|---:|---:|---:|
| 200.000 | V5 | 3 | 2 | 13 | −0,028 | 271 | 488 |
| 200.000 | V6 | 1 | 5 | 12 | −0,156 | 218 | 610 |
| 200.000 | Nachtraining | 3 | 4 | 11 | −0,038 | 342 | 596 |
| 400.000 | V5 | 3 | 2 | 13 | +0,187 | 341 | 494 |
| 400.000 | V6 | 4 | 2 | 12 | +0,267 | 371 | 595 |
| 400.000 | Nachtraining | 4 | 3 | 11 | +0,149 | 274 | 470 |

Über alle 36 Starts lag der Spielwert der Fortsetzung 16-mal über V6,
zwölfmal darunter und achtmal gleichauf. Der Durchschnitt veränderte
sich von +0,0555 auf +0,0557. Gegenüber V5 mit +0,0793 gab es elf
Verbesserungen, 17 Verschlechterungen und acht Gleichstände.

Die Zahl der Angriffe sank gegenüber V6 von 715 auf 444, die der
kleineren Angriffe von 344 auf 77. Die Zahl der Verstärkungsaufträge
stieg von 423 auf 545. Nur 24 Katapulte wurden fertiggestellt gegenüber
137 bei V6. In den gemeinsamen Zeitfenstern gingen 1.066 statt 1.205
eigene Gebäude verloren. Die direkten Siege stiegen von fünf auf sieben,
die Niederlagen blieben bei sieben. Das Nachtraining verändert mehrere
Aktionen zugleich. Ein allgemeiner Spielstärkegewinn ist nicht belegt.

`front_v6_focused.txt` bleibt eine separate Variante. Die Rohdaten liegen
lokal unter `.tmp/benchmarks/front-focused/`.
[Training und Auswertung](README.md#additional-v6-training-on-decisions-with-multiple-targets).

## Zusammenführung von BuildOrder und Supply am 14. Dezember 2026

Die gemeinsame Bauplanung ist jetzt Standard. `construction_model.bin`
enthält den oben beschriebenen PPO-Checkpoint aus `supply-milestones`,
Iteration 8 mit Produktionsbonus. Der SHA-256-Wert stimmt mit dem
dokumentierten Checkpoint überein. Das Platzierungsmodell ist bytegleich
mit dem beim Training verwendeten Modell. Es gab keinen neuen Trainingslauf.

Die gemeinsame Regelung wählt alle 50 GF aus den erlaubten Gebäudetypen
und Warten. Ein Typ mit ungenutzter Baufreigabe ist gesperrt. Die frühere
zweite Entscheidung alle 250 GF entfällt. Mit `--beowulf-split-construction`
lässt sich die bisherige Kombination laden.

### Vergleich mit AIJH

Auf Eigen2, Suempfe und WIRLAND liefen beide Bauplanungen mit beiden
Startplätzen, der normalen Kampfsteuerung und dem Ziel Domination.
Die kurzen Partien verwenden Seeds 83200–83202, die langen 83300–83302.
Der Spielwert misst Sieg (+1), Niederlage (−1) oder die relative
Landdifferenz am Zeitlimit.

| GF-Limit | Planung | Siege | Niederlagen | Zeitlimit | Davon vorne | Ø Spielwert |
|---|---|---:|---:|---:|---:|---:|
| 200.000 | Getrennt | 1 | 6 | 11 | 7 | −0,194 |
| 200.000 | Gemeinsam | 1 | 5 | 12 | 6 | −0,189 |
| 400.000 | Getrennt | 1 | 5 | 12 | 9 | −0,004 |
| 400.000 | Gemeinsam | 3 | 6 | 9 | 6 | −0,061 |

35 der 36 Startpaare erreichten beiderseits 50.000 GF. Dort ergaben sich
folgende Mittelwerte. Die Produktionszahlen sind kumuliert.

| Messgröße | Getrennt | Gemeinsam |
|---|---:|---:|
| Offene Baustellen | 14,4 | 9,0 |
| Nahrung | 122,7 | 105,9 |
| Kohle | 53,6 | 39,4 |
| Eisen | 28,9 | 23,2 |
| Münzen | 16,3 | 15,7 |
| Schwerter und Schilde | 15,9 | 8,7 |

Die gemeinsame Planung gewinnt zwei Partien mehr bei gleicher Zahl
an Niederlagen. Am Zeitlimit liegt sie seltener vorn. Der mittlere
Spielwert sinkt von −0,099 auf −0,125. Die geringere frühe Produktion
in der Nahrungskette und bei Kohle und Eisen ist ein Ansatzpunkt für
weiteres Training. Die Ergebnisse zeigen keinen allgemeinen Vorteil
der gemeinsamen Planung.

Lokale Rohdaten liegen unter `.tmp/benchmarks/construction-merge/`.
Die letzte Ziffer vor `.json` steht für gemeinsam (0) oder getrennt (1).

## Größerer PPO-Lauf für die gemeinsame Bauplanung

Der Lauf `construction-large` setzt den Checkpoint `supply-milestones`
nach Runde 8 inklusive Optimierer und Wertnetz fort. Die exportierten
Startgewichte für Bauplanung und Platzierung sind bytegleich mit den
gebündelten Modellen. Nur die Bauplanung und das Wertnetz werden trainiert.
Die Platzierung bleibt unverändert. Im Training verwendet Beowulf seine
Standard-Kampfsteuerung.

24 zusätzliche Runden mit jeweils 48 Partien und maximal 250.000 GF
ergaben 1.152 Partien mit 4.971.156 Entscheidungen. Davon endeten 104
mit Sieg, 261 mit Niederlage und 787 am Zeitlimit. Die Trainingskarten
waren Bergruft, Yy, DUELL, ZIMA, Vulkan2, Feuertaufe, EISBERGE und
STEFFEN5. Seed 43, Lernrate 0,00003, Produktionsbonus 1 und die übrigen
PPO-Einstellungen entsprechen dem bisherigen Lauf. Lokale Konfiguration,
Zwischenstände und Metriken stehen unter `.tmp/ppo/construction-large/`.

### Modellauswahl

Je 16 Partien auf TueranTuer und Iceland1, mit identischen Startwerten
und beiden Sitzen. Für die Auswahl zählen Siege und Landführungen am
Zeitlimit gleich. Bei Gleichstand entscheiden mehr Siege, weniger
Niederlagen und anschließend die frühere Runde. Die drei Karten für den
Abschlusstest sind von dieser Auswahl getrennt.

| Runde | Siege | Niederlagen | Zeitlimit | Siege plus Führungen |
|---|---:|---:|---:|---:|
| 8 (bisher) | 17 | 8 | 7 | 20 |
| 12 | 16 | 9 | 7 | 22 |
| 16 | 17 | 6 | 9 | 24 |
| 20 | 20 | 7 | 5 | 23 |
| 24 | 17 | 8 | 7 | 22 |
| 28 | 19 | 4 | 9 | 21 |
| 32 | 17 | 8 | 7 | 22 |

`construction_large.bin` enthält die Gewichte von Runde 16. Ihr SHA-256
ist `6beaeeec38b1b40388eec8a06013c3e304b4b6029ad3e01e35720b96c547972a`.
Runde 32 bleibt als letzter Checkpoint für die Fortsetzung erhalten.

### Abschlusstest gegen AIJH

Eigen2, Suempfe und WIRLAND mit beiden Sitzen und jeweils drei Seeds
pro Laufzeit. 84200–84202 für 200.000 GF, 84300–84302 für 400.000 GF.
Jede Bauplanung spielt 36 Partien mit der Standard-Kampfsteuerung und
dieselben 36 Starts mit `front_v6_focused.txt`. Die 144 Rohprotokolle
liegen unter `.tmp/benchmarks/construction-large/`. Die folgenden Befehle
wiederholen den Vergleich aus `extras/beowulf` in einem neuen Verzeichnis.

```sh
.venv/bin/python analysis/compare_construction.py .tmp/benchmarks/large-repeat
.venv/bin/python analysis/compare_construction.py .tmp/benchmarks/large-repeat --training .tmp/ppo/construction-large
```

| Kampfsteuerung | Bauplanung | Siege | Niederlagen | Zeitlimit | Davon vorne | Ø Spielwert |
|---|---|---:|---:|---:|---:|---:|
| Standard | Bisher | 3 | 10 | 23 | 13 | −0,170 |
| Standard | Runde 16 | 5 | 6 | 25 | 8 | −0,092 |
| V6 nachtrainiert | Bisher | 4 | 8 | 24 | 11 | −0,211 |
| V6 nachtrainiert | Runde 16 | 5 | 8 | 23 | 9 | −0,140 |

Nach der Wertung der Modellauswahl sinkt die Summe aus Siegen und
Führungen bei Zeitablauf von 31 auf 27 bei je 72 Partien. Der mittlere
Spielwert mit +1 für Sieg, −1 für Niederlage und relativer Landdifferenz
bei Zeitablauf steigt dagegen von −0,191 auf −0,116. Im direkten
Vergleich gibt es 32 Verbesserungen, 32 Verschlechterungen und acht
Gleichstände. Die beiden Kampfvarianten verwenden dieselben Starts.

Auf WIRLAND steigt der mittlere Spielwert von −0,671 auf −0,295,
auf Eigen2 von −0,181 auf −0,126. Auf Suempfe fällt er von +0,280
auf +0,074. Das Ergebnis hängt stark von der Karte ab.

### Wirtschaft bei 50.000 GF

Alle 72 Startpaare erreichten diesen Zeitpunkt. Die Werte sind Mittel
über beide Kampfvarianten. Produktionsmengen sind bis dahin kumuliert.

| Messgröße | Bisher | Runde 16 |
|---|---:|---:|
| Nahrung | 111,71 | 105,94 |
| Kohle | 41,85 | 38,17 |
| Eisen | 23,79 | 21,67 |
| Schwerter und Schilde | 8,67 | 7,72 |
| Militärstärke | 92,36 | 91,56 |
| Offene Baustellen | 9,83 | 9,15 |

Runde 16 gewinnt mehr Partien direkt und verliert weniger. Die frühe
Versorgung fällt schwächer aus und die zur Auswahl verwendete Wertung
verschlechtert sich auf den Testkarten. Deshalb bleibt das bisherige
Modell Standard. Für den separaten Kandidaten aus extras/beowulf
die Optionen --beowulf-unified-construction und
--beowulf-buildorder-model construction_large.bin kombinieren.

## 5.000 Partien mit laufender Versorgungsbelohnung

Ausgangspunkt war construction_large.bin (Runde 16), das Wertnetz wurde neu
initialisiert. 50 Runden mit jeweils 100 Partien gegen AIJH, davon zwei Runden
zum Einlernen des Wertnetzes, insgesamt 20.175.133 Entscheidungsschritte.
Das Standortmodell blieb in allen 50 Exporten bytegleich. Die beiden
Versorgungsbelohnungen waren mit Faktor 1 aktiv, das Endergebnis mit Faktor 5.
Die genaue Berechnung steht in README.md unter Sustained supply rewards.

Trainingsseed 51, maximal 250.000 GF, 250 Partien je Karte, beide Seiten
gleich häufig. Karten waren Bergruft, Yy, DUELL, ZIMA, Vulkan2, Feuertaufe,
EISBERGE, STEFFEN5, ALASKA, AUG, AUSTRALIA, BORKUM, Bergschlumpf,
DICKEGRE, ICE, WAIDHEIL, WELT_002, Wiese1, ZWEIKAMP und Insel3.
Lokales Startskript und Messungen liegen in .tmp/ppo/sustained-5000/.

Alle fünf Runden 32 feste Validierungspartien auf TueranTuer und Iceland1
(Seedbasis 86). Runde 30 und 35 erreichen jeweils 24 von 32 mit Siegen
und Gebietsvorsprung am Zeitlimit. Runde 30 gewinnt den Gleichstand mit
19 direkten Siegen gegenüber 18 und erreicht dieselbe Bilanz wie das
Ausgangsmodell. Die letzte Runde erreicht nur 21 von 32.

### Separater Vergleich gegen AIJH

Je Modell und Kampfsteuerung 36 identische Starts auf Eigen2, Suempfe
und WIRLAND. Seeds 85200 bis 85202 mit 200.000 GF, 85300 bis 85302 mit
400.000 GF, jeweils beide Startplätze. Die letzte Spalte zählt eine
Teilmenge der Zeitlimits. Beide Kampfvarianten verwenden dieselben Starts.

| Bauentscheidung | Kampf | Siege | Niederlagen | Zeitlimits | Davon vorne |
| --- | --- | ---: | ---: | ---: | ---: |
| Standard | Standard | 4 | 10 | 22 | 8 |
| Runde 16 alt | Standard | 8 | 11 | 17 | 7 |
| Runde 30 neu | Standard | 8 | 10 | 18 | 7 |
| Standard | Front V6 | 5 | 10 | 21 | 9 |
| Runde 16 alt | Front V6 | 8 | 7 | 21 | 7 |
| Runde 30 neu | Front V6 | 7 | 9 | 20 | 10 |

Mittelwerte bei 50.000 GF mit Standardkampf über die 33 Starts, bei denen
alle drei Varianten diesen Messpunkt erreichten.

| Messwert | Standard | Runde 16 alt | Runde 30 neu |
| --- | ---: | ---: | ---: |
| Nahrung | 104,91 | 113,15 | 111,30 |
| Kohle | 40,55 | 39,42 | 44,97 |
| Eisenerz | 31,61 | 35,09 | 30,48 |
| Eisen | 25,21 | 24,97 | 23,73 |
| Schwerter und Schilde | 9,18 | 9,36 | 10,24 |
| Militärstärke | 90,94 | 87,09 | 93,09 |
| Offene Baustellen | 10,33 | 8,67 | 8,91 |

Mit Standardkampf verbessert sich WIRLAND von 0 Siegen und 7 Niederlagen
beim Ausgangsmodell auf 1 Sieg und 4 Niederlagen. Eigen2 fällt von 4 Siegen
und 3 Niederlagen auf 3 Siege und 5 Niederlagen zurück. Suempfe bleibt
bei 4 Siegen und 1 Niederlage. Die vielen Zeitlimits und die Unterschiede
zwischen den Karten erlauben keine klare Aussage über eine höhere Spielstärke
gegenüber Runde 16. Der Lauf isoliert den Effekt der Belohnung nicht, da auch
Karten und Trainingsumfang geändert wurden.

Der Standard bleibt unverändert. Für den neuen Kandidaten aus extras/beowulf
die Optionen --beowulf-unified-construction und --beowulf-buildorder-model
construction_sustained.bin kombinieren. Die Rohdaten liegen lokal unter
.tmp/benchmarks/sustained-5000/.

## Eisenproduktion und direkte Siege

### Diagnose der bisherigen Eröffnungen

Die 36 Standardstarts aus dem 5.000er-Lauf mit --trace-supply-producers
bis 50.000 GF wiederholt. 34 Paare erreichen den Messpunkt. Mit
analysis/iron_flow.py .tmp/iron/base .tmp/iron/candidate nachrechenbar.

| Pro Partie bei 50.000 GF | Standard | construction_sustained |
| --- | ---: | ---: |
| Geförderte Kohle | 39,91 | 44,59 |
| Kohlelieferungen an Schmelzen | 26,47 | 24,76 |
| Fehlende Kohle bei vorhandenem Erz, Meldungen | 11,24 | 12,65 |
| Fehlendes Erz bei vorhandener Kohle, Meldungen | 0,79 | 0,32 |
| Eisenproduktion | 24,47 | 23,21 |
| Erste Eisenausgabe in GF, bei 50.000 gedeckelt | 19.484 | 22.047 |

In 30 Paaren mit Eisenproduktion auf beiden Seiten erzeugt der Standard
746 Eisen, der Kandidat 783. In den übrigen vier Paaren sind es 86 zu 6.
Bei Eigen2 85202 und 85301 sowie Suempfe 85202 auf Platz 1 (nullbasiert)
fehlt beim Kandidaten bereits die Freigabe der Schmelze. In den gleichen
Spielen blieb deshalb auch die Baustelle aus. Die Meldungen über fehlende
Kohle beschreiben weitere lokale Engpässe. Ihre Häufigkeit misst keine
Wartezeit und identifiziert keine einzelne Ursache im Transportnetz.

### Versuch 1 mit --conversion-reward

Ausgehend von construction_sustained.bin, 560 Partien auf 20 Karten,
Trainingsseed 72, 200.000 GF, 14 Runden inklusive zwei Aufwärmrunden.
Sieg und Niederlage zählen +8 und −8, Zeitlimit 0 ohne Wertfortschreibung.
Gamma und GAE-Lambda jeweils 0,9999. Standort- und Kampfsteuerung bleiben
unverändert. Validierung alle zwei Runden auf TueranTuer und Iceland1,
Seedbasis 95. Auswahl nach direkten Siegen, dann weniger Niederlagen und
erst danach nach Gebietswertung. Runde 6 erzielt 21/5/6 gegenüber 17/4/11
zu Beginn (Siege/Niederlagen/Zeitlimits). Export construction_conversion.bin.

Auf Eigen2, Suempfe und WIRLAND mit Seeds 86200–86202 und 86300–86302,
beiden Seiten und 200.000 bzw. 400.000 GF erreicht der Kandidat 5/7/24
gegenüber 5/8/23 beim Ausgangsmodell. Mit Front V6 sind es 6/6/24 gegenüber
8/8/20. Bei 15 Zeitlimits je Variante hat der Kandidat mehr Gebiet, das
Ausgangsmodell bei 12 bzw. 9. Ergebnisse unter .tmp/benchmarks/conversion.

Die Zusatzdiagnose auf Seeds 87200–87223 (137 von 144 Startpaaren bis
50.000 GF) zeigt einen Rückschritt gegenüber construction_sustained.
Drei statt einer fehlenden Freigabe, sechs statt drei Partien ohne Eisen,
21,92 statt 24,83 Eisen sowie 23,58 statt 26,76 Kohlelieferungen pro Partie.
Auch beim Ausschluss der Fälle ohne Eisen ist der Ertrag niedriger.

Die 23 bzw. 24 offenen Spiele mit Standardkampf wurden mit unveränderten
Seeds und 600.000 GF wiederholt. Die Messreihen bis zum alten Limit
stimmen überein. Das Ausgangsmodell gewinnt keine seiner 12 Führungen,
der Kandidat gewinnt eine von 15. Die restlichen Führungen bleiben offen.

### Versuch 2 mit Beispielen für die frühe Bauentscheidung

Wieder vom selben Ausgangsmodell construction_sustained.bin gestartet,
400 zusätzliche Trainingspartien, 20 pro Karte. Trainingsseed 73,
10 Runden, --opening-examples und --bc-coef 0.0004 zusätzlich zu den
Einstellungen aus Versuch 1. Keine zusätzlichen Regeln im Spiel.
Runde 6 erreicht 19/3/10 auf der Validierung und wird vor dem Test als
construction_guided.bin exportiert. Die beiden Versuche nutzen andere
Trainings- und Testseeds, daher jeweils nur mit der eigenen Kontrolle
vergleichen. Lokale Skripte und Protokolle unter .tmp/ppo/conversion/
und .tmp/ppo/conversion-guided/ (jeweils train.sh).

Zusatzdiagnose über 144 Startpaare, Seeds 89200–89223. Bei 142 Paaren
erreichen beide Spielerläufe 50.000 GF. Die Spalten vergleichen das
vorherige 5.000er-Modell mit dem zweiten Versuch.

| Messgröße | Ausgangsmodell | Mit Beispielen |
| --- | ---: | ---: |
| Partien ohne Schmelzenfreigabe | 1 | 0 |
| Partien ohne Baustelle für die Schmelze | 2 | 0 |
| Partien ohne Eisenproduktion | 5 | 1 |
| GF bis zum ersten Eisen, gedeckelt | 20.652 | 17.328 |
| Kohleförderung | 44,77 | 43,20 |
| Kohlelieferungen an Schmelzen | 25,23 | 26,70 |
| Meldungen über fehlende Kohle bei vorhandenem Erz | 13,68 | 16,56 |
| Erzförderung | 33,21 | 30,53 |
| Eisenproduktion | 23,61 | 25,34 |
| Schwerter und Schilde | 11,18 | 11,30 |
| Militärstärke | 91,49 | 92,30 |

In den 136 Paaren mit Eisenproduktion auf beiden Seiten steigt die
Gesamtproduktion von 3.313 auf 3.500. Die frühere Inbetriebnahme und
höheren Kohlelieferungen gehen mit mehr Eisen einher. Engpässe bei der
Kohleanlieferung bleiben sichtbar. Die Zahl der Meldungen hängt auch von
der Betriebszeit und Anzahl der Schmelzen ab.

Abschlusstest auf Eigen2, Suempfe und WIRLAND mit Seeds 88200–88202
und 88300–88302, je 36 Partien. Die Zeitlimits mit Gebietsvorsprung
sind in der Spalte Zeitlimits enthalten.

| Modell | Kampf | Siege | Niederlagen | Zeitlimits | Davon vorne |
| --- | --- | ---: | ---: | ---: | ---: |
| Ausgeliefert | Standard | 3 | 6 | 27 | 12 |
| Ausgangsmodell | Standard | 8 | 8 | 20 | 12 |
| Mit Beispielen | Standard | 8 | 8 | 20 | 12 |
| Ausgeliefert | Front V6 | 4 | 8 | 24 | 11 |
| Ausgangsmodell | Front V6 | 8 | 8 | 20 | 15 |
| Mit Beispielen | Front V6 | 11 | 6 | 19 | 8 |

Auf WIRLAND verschlechtert sich die Bilanz mit Standardkampf von 1/1/10
auf 0/3/9. Die zusätzlichen V6-Siege kommen von Eigen2 und Suempfe.

### Zusätzliche Prüfung mit Front V6

72 weitere Starts pro Modell mit unveränderter Auswahl und Front V6
(Seedbasen 90200 und 91200, jeweils plus 100 für das längere Limit).
Ausgangsmodell 9/17/46, mit Beispielen 13/18/41. Zusammen mit den ersten
36 V6-Starts ergeben sich 108 identische Starts je Modell.

| Karte | Ausgangsmodell S/N/Z | Mit Beispielen S/N/Z |
| --- | --- | --- |
| Eigen2 | 3/17/16 | 8/14/14 |
| Suempfe | 13/3/20 | 13/4/19 |
| WIRLAND | 1/5/30 | 3/6/27 |
| Gesamt | 17/25/66 | 24/24/60 |

Neun Siege sind beiden gemeinsam. 15 Starts gewinnt nur der Kandidat,
acht nur das Ausgangsmodell. Die Anzahl offener Spiele mit Gebietsvorsprung
sinkt von 29 auf 27. Die Richtung bei direkten Siegen ist ermutigend,
aber die Stichprobe und der fehlende Vorteil mit Standardkampf rechtfertigen
keine automatische Umstellung. Die Daten stehen unter
.tmp/benchmarks/conversion-guided/ (front und confirm).
Für den Kandidaten --beowulf-unified-construction --beowulf-buildorder-model
construction_guided.bin --beowulf-front-policy front_v6_focused.txt verwenden.

## Front V7 mit Wirtschaftsdaten

Das Baumodell construction_guided.bin und die 66 bisherigen Gewichte je
Aktion von front_v6_focused.txt blieben fest. Nur die zehn zusätzlichen
Gewichte je Aktion wurden gelernt. Die Merkmale und der Trainingsablauf
stehen in README.md unter BWFR7. Es gibt weiterhin eine Frontmatrix.

40 Trainingspartien gegen AIJH auf DUELL, ZIMA, EISBERGE, Iceland1 und
Feuertaufe (Seeds 92100–92103, beide Plätze, 155.000 GF) ergaben 266
Entscheidungen, darunter 102 mit mehreren Zielen. Die 1.192 alternativen
Verläufe reichen bis zu 20.000 GF weiter. 99 endeten mit einem Ergebnis.
Bei 29 Entscheidungen gab es Unterschiede im Endergebnis innerhalb des
Fensters. Während der Erfassung endete eine Hauptpartie schon bei 24.000 GF.
Die Auswertung toleriert jetzt fehlende Zeitreihen vor dem ersten Messpunkt.
Alle 40 Hauptspiele und die Alternativblöcke wurden vor der Anpassung geprüft.
Eine erneute Anpassung ergab bytegleiche Gewichte.

### Vergleich mit Front V6

Dasselbe Baumodell und dieselben Gegner, Karten, Plätze und Startwerte
für beide Varianten. Je Seedbasis drei Seeds mit 200.000 GF sowie drei
weitere ab Basis + 100 mit 400.000 GF. Beide Plätze auf Eigen2, Suempfe
und WIRLAND. Die erste Serie nutzte 93200, 94200 und 95200, die zweite
96200, 97200 und 98200. Keine Anpassung zwischen den Serien. Daten in
.tmp/benchmarks/econ-v7 und .tmp/benchmarks/econ-v7-confirm.
Für die zweite Serie beim Aufruf von train_front_economy.py --stage report
zusätzlich --seeds 96200 97200 98200 angeben.

| Serie | V6 Siege/Niederlagen/Zeitlimits | V7 Siege/Niederlagen/Zeitlimits |
| --- | --- | --- |
| Erste Serie | 19/24/65 | 22/22/64 |
| Zweite Serie | 23/30/55 | 26/27/55 |
| Gesamt | 42/54/120 | 48/49/119 |
| Eigen2 | 17/25/30 | 18/24/30 |
| Suempfe | 21/5/46 | 26/7/39 |
| WIRLAND | 4/24/44 | 4/18/50 |

Beide Varianten gewannen 33 gemeinsame Starts, nur V6 neun, nur V7
15. V6 führte bei 53 Zeitlimits nach Gebiet, V7 bei 66. Der Vorsprung
bei direkten Siegen stammt hauptsächlich von Suempfe. V7 bleibt optional.

In 112 Startpaaren lagen beide Varianten nach 50.000 GF vor AIJH bei der
Summe aus produziertem Eisen, Bier, Waffenartikeln und Münzen. Dort erzielte
V6 27/14/71, V7 33/18/61. Die Auswahl hängt vom bisherigen Spielverlauf ab
und erlaubt keine kausale Zuordnung zum Produktionsvorsprung.

V6 entschied sich 2.054-mal für Angriff, V7 3.166-mal. Die Frontentscheidungen
für Katapultbau stiegen von 216 auf 1.385. Über sämtliche Bauaufträge
entstanden 740 bzw. 1.847 Katapultbaustellen und 432 bzw. 849 fertiggestellte
Katapulte. Diese Zähler umfassen auch Bauentscheidungen außerhalb der
Frontsteuerung. Kosten und Nutzen des zusätzlichen Baus bleiben offen.

Zum Testen aus extras/beowulf die Optionen --beowulf-unified-construction
--beowulf-buildorder-model construction_guided.bin --beowulf-front-policy
front_v7.txt verwenden.

## Front V8 und die Kosten zusätzlicher Katapultaufträge

Die gemeinsame Bauentscheidung construction_guided.bin bleibt fest.
Nur die Bewertung eines zusätzlichen Katapultauftrags durch die Front wird
angepasst. Dazu erhält V8 acht weitere Eingänge zu Lagerbestand, Produktion,
Baustellen, vorhandenen Katapulten und Spielzeit. Die anderen vier Aktionen
haben dieselben Gewichte wie in V7. Der Ablauf steht in README.md unter BWFR8.

### Vergleich aus identischen Spielständen

60 Trainingspartien auf den fünf V7-Trainingskarten, Seeds 101100 bis
101105, beide Plätze, maximal 180.000 GF. An 177 Entscheidungspunkten war
ein Bau möglich. 707 Verläufe ergeben 530 Vergleiche mit den jeweils
verfügbaren Alternativen. Nur die erste Aktion ist vorgegeben. Danach
spielen dieselben Modelle bis zu 40.000 GF weiter. Späterer Bau ist auch
nach anfänglichem Abwarten möglich.

Gegenüber Abwarten erzielt der sofortige Auftrag nach der kombinierten
Bewertung 75 bessere, 22 gleiche und 80 schlechtere Ergebnisse. In den
33 Paaren mit vorzeitigem oder entschiedenem Ausgang zählt nur das
Spielergebnis. Sechs Vorteile stehen sechs Nachteilen und 21 Gleichständen
gegenüber. In den 144 übrigen Paaren entstehen mit sofortigem Auftrag
im Mittel 0,33 zusätzliche fertige Katapulte und 1,06 weniger sonstige
Produktionsgebäude. Die Rekrutierung steigt im Schnitt um 0,13 Soldaten.
Die Differenz der Schlussbestände beträgt +0,72 Bretter und −0,63 Steine.
Die Werte umfassen sämtliche Folgewirkungen und sind keine Stückkosten.

Ab zehn laufenden oder vorgemerkten Baustellen (31 Fälle) beträgt die
mittlere Bewertungsdifferenz zum Abwarten −2,97, darunter +0,36 (146 Fälle).
Bei weniger als zehn Steinen im Lager sind es −3,35 (16 Fälle).
Diese Aufteilung beschreibt die Trainingsdaten. Es wurden keine festen
Schwellen ins Spiel übernommen.

### Getrennte Prüfung gegen AIJH

108 identische Starts je Modell auf Eigen2, Suempfe und WIRLAND,
Seedbasen 102200, 103200 und 104200, je drei Seeds bis 200.000 GF
und nochmals drei ab Basis + 100 bis 400.000 GF, jeweils beide Plätze.
V7 gewinnt 21 Partien, verliert 27 und führt in 30 der 60 offenen Partien.
V8 gewinnt ebenfalls 21, verliert 26 und führt in 31 der 61 offenen
Partien. Zwei Siege entfallen jeweils exklusiv auf eine Variante.
Auf WIRLAND verbessert sich die Bilanz von 1/9/26 auf 2/8/26,
auf Eigen2 fällt sie von 9/14/13 auf 8/15/13, auf Suempfe ändert sie
sich von 11/4/21 auf 11/3/22. Bei 56 gemeinsamen Produktionsführungen
nach 50.000 GF erreichen beide 15 Siege.

### Kontrolle ohne zusätzlichen Bauauftrag durch die Front

Die Kontrollmatrix setzt den Wert des Bauauftrags gleich dem des Abwartens.
Alle übrigen V7-Werte und die normale Bauplanung bleiben unverändert.

| Front | Aufträge durch Front | Baustellen gesamt | Fertige Katapulte | Siege/Niederlagen/Zeitlimits |
| --- | ---: | ---: | ---: | --- |
| V7 | 604 | 841 | 432 | 21/27/60 |
| V8 | 598 | 849 | 431 | 21/26/61 |
| Kontrolle | 0 | 275 | 194 | 19/30/59 |

Baustellen und Fertigstellungen zählen Katapulte aus beiden Auftragspfaden.
Die Kontrolle verschlechtert sich vor allem auf Eigen2. Die wenigen
abweichenden Siege liefern keine belastbare Rangfolge. V8 bleibt ein
separater Kandidat. Daten und Kontrollmatrix unter .tmp/benchmarks/cost-v8/.

## V9 – Führungen und Zeitlimits

### Diagnose der 108 V8-Starts aus cost-v8

Das Ziel TotalDomination verlangt das gesamte besiedelte Gebiet. Die
Dreiviertelregel gehört zum separaten Spielziel Conquer3_4. Die Bewertung
bleibt für alle Tests unverändert. Von 61 Partien am Zeitlimit führt
Beowulf in 31 nach Gebiet. In 19 liegt er auch bei der kumulierten Summe
von Eisen, Bier, Münzen und Waffenartikeln vorn. In 18 gilt das bereits
zum vorletzten Messpunkt. Acht haben am Ende mindestens 75 Prozent des
besiedelten Landes. In 11 Fällen stimmen die Flächen beider Spieler mit
den Werten 50.000 GF zuvor überein. Das schließt zwischenzeitliche
Bewegungen nicht aus.

In 17 der 19 Fälle fehlen Soldatenreserven in den Lagern, in zwölf fehlt
eine Kohlemine und in zehn wurde in den letzten 50.000 GF kein Eisen
produziert. Die zusätzlichen Lieferprotokolle unter v9-diagnose stimmen
in allen 19 Fällen mit den ursprünglichen Zeitreihen überein. Auf Suempfe
fehlt bei allen zehn doppelten Führungen die Kohlemine, bei neun steht
die Eisenproduktion still. Die Bierproduktion läuft weiter. Hohe
aufsummierte Produktion überschätzt hier die aktuelle Leistungsfähigkeit.

### Entscheidungsspielraum

Nochmals dieselben 19 Starts mit V9-Messung und deaktivierten Eingriffen.
Die Zeitreihen stimmen erneut überein. Die Fenster folgen der öffentlichen
Lage im Spiel, mit Gebietsvorsprung und mehr Warenbestand oder höherer
Militärstärke, während das gegnerische Gebiet seit dem letzten Vergleich
nicht kleiner geworden ist. Sie sind keine unabhängigen Partien.

| Karte | Stockende Fenster | Lager ohne Soldaten | Kein Ziel in Reichweite sichtbar | Kein geeignetes Ziel | Geeignetes Ziel |
| --- | ---: | ---: | ---: | ---: | ---: |
| Eigen2 | 67 | 6 | 67 | 0 | 0 |
| Suempfe | 160 | 159 | 34 | 124 | 2 |
| WIRLAND | 70 | 68 | 20 | 39 | 11 |
| Gesamt | 297 | 233 | 121 | 163 | 13 |

Das Lagermerkmal überschneidet sich mit den drei Zielkategorien.
Die Einstufung erfolgt vor der abschließenden Prüfung durch die
Frontsteuerung. Fehlender Kontakt belegt keine geografische Unerreichbarkeit.

### Training und Auswahl

Der Stand BWFR9 behält die V8-Matrix und construction_guided.bin. Der
Lerner testet acht diskrete Kombinationen aus einem Bonus für bereits
zulässige Angriffe, der bestehenden Garnisonsbewertung mit den Gewichten
−2, 2, 1, −1 und dem Zurückstellen neuer Militärbauten bei leeren Reserven
und sichtbarem Kontakt. Das Modell prüft ab 50.000 GF alle 10.000 GF,
ob es die gelernte Kombination für das nächste Intervall nutzen soll.
Voraussetzungen sind ein öffentliches Eins-gegen-eins, eigenes größeres
Gebiet, ein Vorsprung bei Warenbestand oder Militärstärke und keine
Abnahme des gegnerischen Gebiets im letzten Intervall.

Training auf DUELL, ZIMA, EISBERGE, Iceland1, Feuertaufe und Yy, Seeds
105100–105103, beide Plätze bis 200.000 GF. Die Ausgangsvariante liefert
48 Spiele, davon 22 mit mindestens einem passenden Intervall. Für die
anderen 26 gilt für alle Varianten derselbe Verlauf. Das ergibt 202
tatsächlich simulierte Spiele. Es zählen vorrangig direkte Siege, dann
weniger Niederlagen und zuletzt die Gesamtwertung inklusive der normierten
Gebietsdifferenz bei Zeitablauf.

| Bonus | Umverteilen | Baugenehmigungen zurückstellen | Siege | Niederlagen |
| ---: | --- | --- | ---: | ---: |
| 0 | aus | aus | 6 | 13 |
| 0 | aus | an | 7 | 13 |
| 0 | an | aus | 7 | 15 |
| 0 | an | an | 7 | 14 |
| 12000 | aus | aus | 6 | 12 |
| 12000 | aus | an | 7 | 12 |
| 12000 | an | aus | 8 | 14 |
| 12000 | an | an | 6 | 13 |

Variante 6 mit Bonus und Umverteilung wurde vor dem ersten Test als
front_v9.txt eingefroren. Bei Wiederholung der ursprünglichen 19 offenen
Spiele ab Spielbeginn gewinnt sie zwei auf Suempfe und eines auf WIRLAND,
die restlichen 16 bleiben offen. Diese Fälle dienten der Diagnose.
Sie zählen nicht zur unabhängigen Auswertung.

### Zwei getrennte Tests gegen AIJH

Die unveränderte Auswahl spielte gegen AIJH auf Eigen2, Suempfe und
WIRLAND, jeweils beide Plätze. Je Seedbasis drei Seeds bis 200.000 GF
und drei weitere ab Basis + 100 bis 400.000 GF. Die erste Serie nutzt
106200, 107200, 108200, die zweite 109200, 110200, 111200.
Rohdaten unter .tmp/benchmarks/finish-v9 und finish-v9-confirm.
Auswertung mit analysis/finish_pairs.py und train_front_finish.py --stage report
im jeweiligen Verzeichnis, für die zweite Serie mit --seeds 109200 110200 111200.

| Serie oder Karte | V8 Siege/Niederlagen/Zeitlimits | V9 Siege/Niederlagen/Zeitlimits |
| --- | --- | --- |
| Erste Serie | 18/22/68 | 17/25/66 |
| Zweite Serie | 17/25/66 | 22/23/63 |
| Insgesamt | 35/47/134 | 39/48/129 |
| Eigen2 | 12/26/34 | 13/29/30 |
| Suempfe | 16/4/52 | 18/4/50 |
| WIRLAND | 7/17/48 | 8/15/49 |

Bei 57 V8-Zeitlimits mit Gebiets- und Produktionsführung erreicht V9
sechs Siege und 51 Zeitlimits. Andersherum erreicht V8 bei den 54
entsprechenden V9-Zeitlimits drei Siege, eine Niederlage und 50 Zeitlimits.
Die Teilmengen hängen vom jeweiligen Spielverlauf ab. Es handelt sich
um gleiche Starts, keine Fortsetzungen ab dem Zeitpunkt der Führung.
Bei den 88 Starts mit doppelter Führung beider Varianten bei 50.000 GF
erreicht V8 24/9/55 und V9 27/11/50.

32 Siege sind gemeinsam. Sieben V8-Zeitlimits werden zu V9-Siegen,
sechs zu Niederlagen. Drei V8-Siege und fünf V8-Niederlagen werden mit
V9 zu Zeitlimits. Der Unterschied ist klein und wechselt zwischen den
Serien die Richtung. V9 bleibt ein Kandidat. Zum Ausprobieren die Optionen
--beowulf-unified-construction --beowulf-buildorder-model construction_guided.bin
--beowulf-front-policy front_v9.txt aus extras/beowulf verwenden.

## V10 – Warum Suempfe das Eisen ausgeht

Für die Diagnose wurden die 18 Suempfe-Starts von V9 (Seeds 106300–106302,
107300–107302 und 108300–108302,
beide Seiten, 400.000 GF) mit Produktionsprotokoll wiederholt. Die Zeitreihen
stimmen mit dem ursprünglichen Durchlauf überein. 14 Spiele liefen bis zum
Limit. Darin sank der Median der Kohlevorkommen auf eigenem Gebiet bei
50/100/150/200 Tausend GF auf 65,5/14/4/4 Einheiten, bei Eisenerz auf
36/10/0,5/0. Dieser Zähler schließt unerreichbare Felder ein.

In allen 14 Spielen kamen Bergleute an und es gab am Ende noch Nahrung,
aber keine Kohlemine. In zwölf Spielen meldete mindestens eine Kohlemine
Erschöpfung. Die letzte Kohle kam im Median bei GF 107.291. Beim letzten
protokollierten Warten der Schmelze fehlte elfmal nur Kohle und dreimal nur
Erz. Nach GF 150.000 entstand kein Eisen mehr. In den letzten 50.000 GF
produzierte Beowulf im Median noch 64 Bier und 433,5 Bretter. Die Diagnose
betrifft vor allem die Metallkette. Die Kartenregeln bleiben unverändert.

### Training und erster Vergleich

V10 übernimmt die Frontgewichte von V9 und construction_guided.bin.
Eine Parametersuche über 12 Varianten auf jeweils 18 Starts ergab
36 Budgetperioden, Münzgrenze 1 und Lagersteuerung. Beim ersten Vergleich
(Seeds 113200–113217) sank die Zahl der Siege von 26 auf 25 bei 108 Starts.
Auf Suempfe sank die Eisenmenge in zwölf gemeinsam bis zum Limit laufenden
Partien von 43,67 auf 37,92 pro Partie. Davon entstanden 0 bzw. 4,25
nach 150.000 GF. Diese Serie diente anschließend zur Weiterentwicklung.

Die zweite Suche verglich fünf Varianten auf denselben 18 Trainingsstarts
mit zusätzlicher Belohnung für späte Eisenproduktion auf Suempfe.
Gewählt wurde `36 0 0 1`. Ab GF 40.000 steuert Beowulf die Förderung
bei höchstens 150 Kohle bzw. 80 Erz im eigenen Gebiet. Pro knapper
Rohstoffart arbeitet dann höchstens eine besetzte Mine gleichzeitig,
mit regelmäßigem Wechsel. Die gewählte Variante lässt die Münzprägung
und die Lagersteuerung auf dem Stand von V9.

### Abschlusstest gegen AIJH

Seeds 114200–114217, beide Seiten, TotalDomination, 400.000 GF.
Die Spalten enthalten Siege / Niederlagen / Zeitlimits.

| Karte | V9 | V10 |
| --- | --- | --- |
| Eigen2 | 15 / 9 / 12 | 12 / 9 / 15 |
| Suempfe | 11 / 3 / 22 | 9 / 2 / 25 |
| WIRLAND | 5 / 12 / 19 | 3 / 10 / 23 |
| Gesamt | 31 / 24 / 53 | 24 / 21 / 63 |

Die Produktionsvergleiche beschränken sich auf 51 Starts, die mit beiden
Versionen das Limit erreichten. Nach GF 200.000 produzierten 26 bzw. 36
noch Eisen. Die mittlere späte Eisenmenge stieg von 23,22 auf 26,43.
Auf Eigen2 fiel sie von 41,17 auf 29,92, auf WIRLAND stieg sie von
36,32 auf 48,63. Über die volle Laufzeit sank der Mittelwert über alle
drei Karten von 110,96 auf 107,65.

Auf Suempfe erreichten beide Versionen bei 20 Starts das Limit. Alle
40 Wiederholungen mit Produktionsprotokoll reproduzierten die Zeitreihen.
Die letzte Kohle verschob sich im Median von GF 98.042 auf GF 329.049.
Nach 200.000 GF erzeugten 0 bzw. 9 Partien Eisen, im letzten Fenster
nur 0 bzw. 1. Im Mittel entstanden nach GF 200.000 je 0 bzw. 3,25 Eisen,
über die gesamte Partie 35,75 bzw. 32,30. Beim letzten Warten der
V10-Schmelze fehlte elfmal nur Erz und neunmal nur Kohle. Bei GF 100.000
lagen im Median noch 56,5 Kohle und 7 Erz auf eigenem Gebiet.

V10 bleibt ein Versuchskandidat. Die längere Förderung kostet frühe
Produktion und geht in dieser Stichprobe mit weniger Siegen einher.
Als Nächstes lohnt ein gemeinsames Budget für Erz und Kohle, das
verfügbare Bestände und den Bedarf der Schmelzen berücksichtigt.

## V11 – Gemeinsame Reserve für Kohle und Eisenerz

V11 übernimmt die Frontgewichte und den Spielabschluss von V9 sowie
construction_guided.bin. Der kleinere der beiden Gesamtbestände aus
Inventar und Boden auf eigenem Gebiet bestimmt die Zahl der noch möglichen
Kohle-Erz-Paare. Dabei können unerreichbare Vorkommen mitgezählt werden.
Die Steuerung nutzt die eigene Produktionsstatistik. Bei sichtbarem
militärischem Rückstand steigt die erlaubte Produktion.

### Auswahl

Auf 18 neuen Trainingsstarts (Seeds 115100–115105, 350.000 GF) spielten
V9, V10 und 14 Profile je einmal gegen AIJH, insgesamt 288 Partien.
Siege und Niederlagen erhalten +3 bzw. −3. Bei offenen Partien zählen
40 % frühes Eisen relativ zu V9, 20 % Gesamteisen relativ zu V9 und
40 % Eisen in den letzten drei 50.000-GF-Fenstern relativ zu V10.

Die ersten acht Profile steuerten Schmelzen und Münzprägen. Das beste
Profil erreichte in keinem Suempfe-Trainingsspiel späte Eisenproduktion.
Sechs weitere Profile regelten zusätzlich die Minen. Die zweite Auswahl
bevorzugte mindestens zwei Suempfe-Spiele mit Eisen in einem vollständigen
Fenster nach GF 200.000 (V10 erreichte vier). Über alle 14 Profile gewann
Nr. 12 mit 0,9358 und zwei solchen Spielen. Die Auswahl verwendete nur
Trainingsdaten. Der vorläufige Kandidat wurde separat auf denselben
Teststarts gespielt und ist in der folgenden Tabelle nicht enthalten.

Das gewählte Profil `70000 32 30 1 36` beginnt ab GF 70.000 bei einem
bis 32 Paaren. Es berücksichtigt 30 Statistikwerte, begrenzt bei knapper
Kohle die Prägung und verwendet dann auch V10s Förderregel mit anfangs
36 Budgetperioden. Die Messwerte beider Spieler bei GF 25.000 und 50.000
stimmen, soweit vorhanden, bei allen 108 Starts mit V9 überein.

### Abschlusstest gegen AIJH

Seeds 116200–116217, beide Seiten, TotalDomination, 400.000 GF.
Die Tabelle zeigt Siege / Niederlagen / Zeitlimits.

| Karte | V9 | V10 | V11 |
| --- | --- | --- | --- |
| Eigen2 | 8 / 12 / 16 | 8 / 12 / 16 | 8 / 12 / 16 |
| Suempfe | 14 / 2 / 20 | 11 / 1 / 24 | 12 / 2 / 22 |
| WIRLAND | 6 / 11 / 19 | 5 / 7 / 24 | 6 / 13 / 17 |
| Gesamt | 28 / 25 / 55 | 24 / 20 / 64 | 26 / 27 / 55 |

Die Mittelwerte verwenden jeweils nur Starts, auf denen alle drei
Versionen den genannten Auswertungszeitpunkt erreichten.

| Eisen | Starts | V9 | V10 | V11 |
| --- | ---: | ---: | ---: | ---: |
| Alle bis GF 100.000 | 77 | 53,88 | 50,62 | 53,22 |
| Alle ab GF 200.000 bis 400.000 | 51 | 18,45 | 23,67 | 18,39 |
| Alle mit später Produktion | 51 | 27 | 36 | 33 |
| Suempfe bis GF 100.000 | 23 | 32,09 | 20,13 | 29,87 |
| Suempfe ab GF 200.000 bis 400.000 | 19 | 0,79 | 4,16 | 1,11 |
| Suempfe mit später Produktion | 19 | 3 | 8 | 7 |
| Suempfe insgesamt bis GF 400.000 | 19 | 35,63 | 31,84 | 34,37 |

Auf Suempfe erreichte V11 häufig noch einzelne späte Eisenlieferungen.
Im letzten Fenster von GF 350.000 bis 400.000 produzierte keine der drei
Versionen dort Eisen. Die Anzahl aktiver Partien allein überschätzt die
Versorgung. V11 bleibt experimentell. Für die nächste Auswahl empfehlen
sich Mindestmengen in mehreren aufeinanderfolgenden Zeitfenstern.

## V12 – Expansion und vorausschauende Minenplanung

V12 ergänzt V11 und construction_guided.bin um drei Parameter. Ab GF
20.000 prüft Beowulf alle 2.000 GF die verbleibenden Vorkommen im
Arbeitsradius bestehender Minen. Überschneidungen zählen einmal. Die
Standortwahl für Militärgebäude prüft Alternativen im Umkreis von fünf
Schritten auf sichtbare neutrale Kohle- und Erzfelder. Der Gebietszuwachs
ist eine Schätzung. Das Modell prüft vor der Expansion noch nicht, ob
später eine Straße zum neuen Minenstandort möglich sein wird.

### Auswahl

18 Starts je Profil, zwölf davon auf Suempfe, Seeds 117100–117105.
Die 162 Trainingspartien umfassen drei Kontrollen und sechs kombinierte
Varianten. Siege und Niederlagen zählen +3 bzw. −3. Bei Zeitlimits zählen
frühes Eisen und Gesamtmenge je 30 %, die gemeinsame Produktion von Kohle,
Erz und Eisen in aufeinanderfolgenden Fenstern 40 %. Gewählt wurde
`5 8 4` mit 5 Siegen, 0 Niederlagen und 13 Zeitlimits. Jeder Schritt
Abweichung vom bisherigen Standort kostet fünf Bewertungspunkte. Bei
höchstens acht erreichbaren Einheiten je Rohstoff darf eine neue Mine
mindestens vier bisher nicht erschlossene Einheiten abdecken. Auch ein
Erstbau ist möglich. Der Arbeitsradius beträgt zwei Schritte.

### Gegen AIJH

Seeds 118200–118217, beide Seiten, TotalDomination, 400.000 GF.
Die Tabelle enthält Siege / Niederlagen / Zeitlimits.

| Karte | V9 | V11 | V12 |
| --- | --- | --- | --- |
| Eigen2 | 8 / 12 / 16 | 8 / 11 / 17 | 6 / 13 / 17 |
| Suempfe | 11 / 4 / 21 | 11 / 5 / 20 | 11 / 5 / 20 |
| WIRLAND | 2 / 5 / 29 | 2 / 4 / 30 | 5 / 8 / 23 |
| Gesamt | 21 / 21 / 66 | 21 / 20 / 67 | 22 / 26 / 60 |

49 Starts erreichten mit allen drei Versionen das Limit. Die Tabelle
zeigt Mittelwerte je Partie nach GF 200.000 und die Häufigkeit von
mindestens fünf Eisen in zwei aufeinanderfolgenden 50.000-GF-Fenstern
in dieser zweiten Hälfte.

| Größe | V9 | V11 | V12 |
| --- | ---: | ---: | ---: |
| Kohle | 41,86 | 42,20 | 54,02 |
| Eisenerz | 30,61 | 32,49 | 29,43 |
| Eisen | 15,86 | 16,14 | 16,78 |
| Mindestens zwei starke Eisenfenster in Folge | 11 | 15 | 9 |

Der Kohlezuwachs stammt vor allem von Eigen2 (43,45 auf 98,27 gegenüber
V11). Auf den 16 gemeinsamen langen Suempfe-Starts fiel das späte Eisen
von 1,25 auf 0,50. Die Auswertung erfasst insgesamt 204 angepasste
Expansionsstandorte und 136 fertige Minen an geplanten Standorten,
davon 83 mit einer weiteren bestehenden Mine desselben Typs.

### Suempfe im Detail

Alle 36 V12-Wiederholungen mit Produktionsprotokoll reproduzieren
Sieger, Dauer und Zeitreihen. Von 23 fertigen geplanten Kohleminen
lieferten 21 insgesamt 389 Kohle. Bei Erz lieferten 36 von 39 Minen
371 Erz. Bei je neun produktiven Minen förderte eine andere gleichartige
Mine auf beiden Seiten des Fertigstellungstermins innerhalb von je
10.000 GF. 57 der 62 Minen wurden vor GF 100.000 fertig. Nur eine
Kohlemine und vier Erzminen lieferten ab GF 200.000 noch etwas.
Die Zuordnung erfolgt nach Standort und Typ bis zum nächsten Bauauftrag
am selben Ort. Der Ertrag umfasst auch Produktion, die ansonsten eine
bestehende Mine hätte übernehmen können.

Die beiden zusätzlichen Kontrollserien auf denselben 36 Suempfe-Starts
verwenden die gewählten Parameter. Nur Expansion erreichte 10 / 5 / 21,
nur Minenplanung 12 / 5 / 19. Bei den 17 gemeinsamen Zeitlimits von
V11, Expansion, Minenplanung und V12 lagen die späten Eisenmengen
bei 1,29 / 1,12 / 0,82 / 0,59. Diese Gruppe schließt V9 nicht ein.
Die neuen Standorte liefern früh Ware, sichern aber die langfristige
Versorgung auf Suempfe nicht. V12 bleibt ein Versuchskandidat.

### V12 – Verbleibende Vorkommen auf der gesamten Karte

Alle 60 Zeitlimits aus dem V12-Test gegen AIJH wurden mit erweiterten
Produktionsprotokollen wiederholt. Dauer, Sieger und Zeitreihen stimmten
überein. Reproduzierbar mit `python -m analysis.deposit_audit .tmp/v12`
nach dem V12-Test. Die vollständige Kartensicht dient nur der Auswertung.
Vorkommen in Reichweite liegen höchstens zwei Schritte von einer fertigen
Mine oder einem aktuell zulässigen Minenbauplatz entfernt. Das ist eine
Obergrenze ohne Prüfung von Straßen, Personal und Nahrung.

| Karte | Zeitlimits | Kohle Start / Ende | Erz Start / Ende | Ohne Zugriff auf beide Rohstoffe zusammen | Soldaten in entfernten Gebäuden |
| --- | ---: | ---: | ---: | ---: | ---: |
| Suempfe | 20 | 197 / 7 | 91 / 0 | 20 | 1 |
| Eigen2 | 17 | 3462 / 2636 | 706 / 398 | 4 | 10 |
| WIRLAND | 23 | 1060 / 205 | 632 / 73 | 18 | 6 |

Die Mengen und Besatzungen sind Mediane bei GF 0 bzw. 400.000. Die
Zugriffsspalte zählt Partien, in denen Beowulf mindestens eine Rohstoffart
nicht mehr erreichen konnte. Für Suempfe lag dieser Wert bei GF 100.000
bei 10 von 20, bei GF 200.000 bei 17 und bei GF 300.000 bei 20.
Am Ende fehlte in 13 Spielen mindestens eine Art auf der gesamten Karte,
in vier fehlten beide. In 14 Spielen konnte keine Seite mehr eines der
beiden Vorkommen erreichen.

Auf Suempfe standen bei GF 400.000 in den 20 Partien insgesamt 53
Soldaten in 53 besetzten Militärgebäuden mit FrontierDistance::Far.
17 hatten Rang mindestens 3. In 13 Partien war mindestens einer davon
im Hinterland. Diese Einstufung allein sagt nichts über die Folgen eines
Abrisses für Gebäude, Straßen und Gebiet aus.

Alle 190 Steine aus dem Schlussinventar von Beowulf befanden sich in
Katapulten. In den elf Partien mit Kohle und Erz im Inventar lagen von
139 Kohle 105 in Waffenschmieden und 34 in Münzprägen. Keine lag in
Schmelzen oder Lagern. Eine Prognose sollte frei verteilbare Vorräte,
bereits zugeteilte Eingänge und realistische Neuförderung unterscheiden.
Die Ergebnisse gelten für die Zeitlimits. Änderungen am Spielverhalten
wurden in dieser Diagnose nicht getestet.

## V13 – Soldaten bei Rohstoffknappheit schonen

V13 übernimmt die Gewichte von V12. Eine Parametersuche testet zwölf
Varianten und die Referenz auf jeweils 24 Starts (119100–119103, je
zwei Sitze auf drei Karten, 350.000 GF). Die 312 Trainingspartien
bestimmen die Auswahl. Siege und Niederlagen zählen +3 und −3. Bei
gemeinsamen Zeitlimits zählen weniger verlorene direkte Kämpfe (40 %),
Soldatenbestand (25 %), Soldaten der Ränge 3 und 4 (15 %) und Gebiet
(20 %), jeweils relativ zu V12. Auswertung und Skalierung stehen in
`train_endgame.py`. Die ersten acht Varianten verbieten neutrale
Nachbarfelder bei einem Gebietsverlust. Vier zusätzliche Varianten
lockern diese Bedingung. Die übrigen Schutzprüfungen bleiben aktiv.

Das gewählte Profil `32 2 8 80 0` erreichte wie V12 7 Siege, 6 Niederlagen
und 11 Zeitlimits. Ab GF 40.000 reicht eine geschätzte Reserve von
höchstens 32 Eisen für die Umschaltung. Beowulf zählt erreichbare
Vorkommen in bestehenden Minenradien, tatsächliche Lagerbestände und
Eingänge der Schmelzen. Bei verteidigten Zielen plant es ab Rang 2.
Gezielte Katapultaufträge benötigen mindestens acht Steine in Lagern
und einen Standort mit sichtbarem Ziel. Die Spielmechanik wählt das
konkrete Ziel selbst. Der zusätzliche Abriss darf höchstens 80 Felder
verändern. Auch unbebaute neutrale Nachbarfelder bleiben ausgeschlossen.
Der Rückweg der Besatzung ist nicht garantiert.

### Vergleich mit AIJH

108 neue Starts pro Version, 120200–120217, beide Sitze, 400.000 GF.
Siege / Niederlagen / Zeitlimits.

| Karte | V12 | V13 |
| --- | --- | --- |
| Eigen2 | 11 / 12 / 13 | 10 / 12 / 14 |
| Suempfe | 13 / 1 / 22 | 12 / 2 / 22 |
| WIRLAND | 4 / 10 / 22 | 4 / 8 / 24 |
| Gesamt | 28 / 23 / 57 | 26 / 22 / 60 |

V13 erkannte Knappheit auf 74 Starts. Auf 52 Starts begrenzte der Rang
mindestens eine geprüfte Option. 261 gezielte Katapultaufträge in 51
Partien zählen auch fehlgeschlagene Versuche. In 25 Partien wurden 31
zusätzlich zum Abriss ausgewählte Gebäude entfernt, davon 18 auf Suempfe.
Der erste Vergleich mit dem ursprünglichen Suchraum und der abschließende
Test wählten dasselbe Profil. Die wiederholten 108 V13-Starts lieferten
identische Ergebnisreihen und zählen nur einmal.

In 55 gemeinsamen Zeitlimits sank der Mittelwert der direkten
Kampfverluste von 42,25 auf 39,75. Der Soldatenbestand stieg von
33,31 auf 36,25, der Bestand der Ränge 3 und 4 sank von 13,76 auf
13,60. Gemessen wird die gegnerische Spielstatistik Vanquished.
Sie zählt gewonnene Zweikämpfe und erfasst andere Todesursachen nicht.
Auf den 20 gemeinsamen langen Suempfe-Starts sanken die direkten Verluste
von 38,95 auf 31,50 (18 besser, 1 gleich, 1 schlechter). Es verblieben
30,05 statt 22,65 Soldaten. Die Teilmenge der Zeitlimits kann sich mit
dem Verhalten der KI ändern.

### Drei zusätzliche Suempfe-Vergleiche

Je 36 Starts mit unveränderten übrigen Parametern. Die Mittelwerte hier
beziehen sich auf 15 Starts, auf denen alle fünf Varianten 400.000 GF
erreichten.

| Variante | Siege / Niederlagen / Zeitlimits | Direkte Verluste | Soldaten am Ende |
| --- | --- | ---: | ---: |
| V12 | 13 / 1 / 22 | 38,07 | 22,73 |
| V13 | 12 / 2 / 22 | 31,20 | 29,93 |
| Ohne Rangbeschränkung und zusätzliche Stärkeprüfung | 15 / 2 / 19 | 39,07 | 21,67 |
| Ohne gezielte Katapultregel | 12 / 2 / 22 | 33,47 | 26,40 |
| Ohne zusätzliche Abrisse | 10 / 1 / 25 | 31,80 | 29,60 |

Die Rangregel spart Soldaten und kann Gewinnchancen kosten. Die kleinen
Unterschiede in der Siegzahl sind mit dieser Stichprobe unsicher.
V13 bleibt experimentell. Eine künftige Suche könnte die Ranggrenze bei
einer aussichtsreichen Entscheidung lockern.

## V13 – Holzversorgung auf Suempfe

Im Replay 120201 auf Platz 0 war das Bretterlager bereits bei GF 3.000
leer. Zu diesem Zeitpunkt enthielt das Gesamtinventar noch 24 Stämme.
Bei GF 20.000 standen drei Münzprägen und ein aktiver Förster, die
zwei Holzfäller hatten zusammen einen ausgewachsenen Nutzbaum im Radius.

Zwei optionale Regeln in beowulf-battle ergänzen V13. Mit
--beowulf-early-foresters priorisiert die KI bis GF 35.000 höchstens
drei frühe Förster in der Nähe fertiger oder geplanter Holzfäller.
--beowulf-limit-mints erlaubt die erste Münzpräge ab GF 8.000 mit
fertigem Sägewerk und weitere bei mindestens zwölf Brettern, sechs
Kohle und sechs Gold in Lagern. Standardverhalten und Modellgewichte
bleiben unverändert.

Der Vergleich ist mit python -m analysis.timber_opening .tmp/timber-run
aus extras/beowulf und einem frischen Ausgabeverzeichnis reproduzierbar.
Die Aktivität wird in Schritten von 1.000 GF gemessen. Die Spalten zeigen
produzierte Bretter bis GF 50.000.

| Variante | Replay | Eigen2 | Suempfe | WIRLAND | Alle 24 neuen Starts |
| --- | ---: | ---: | ---: | ---: | ---: |
| V13 | 155 | 270 | 213,12 | 213,50 | 232,21 |
| Frühe Förster | 229 | 257 | 258 | 278 | 264,33 |
| Münzgrenze | 163 | 270,88 | 223,88 | 250,38 | 248,38 |
| Beide Regeln | 266 | 256,88 | 246,25 | 282 | 261,71 |

Im Beispiel waren mit beiden Regeln die ersten beiden Förster bei GF
5.000 und 10.000 aktiv, zuvor bei 16.000 und 37.000. Die Zahl der
Messpunkte mit besetzten Sägewerken ohne Stämme sank von 19 auf 1,
jene mit leerem Bretterlager von 48 auf 45. Beowulf siegte bei GF
64.111 statt 141.627.

Die 36 vollständigen Suempfe-Vergleiche mit AIJH (Seeds 120200–120217,
beide Seiten, 400.000 GF) enthalten das Beispiel. V13 erzielte 12 Siege,
2 Niederlagen und 22 Zeitlimits, beide Regeln zusammen 12/1/23.
Bei den 32 Starts, die beidseitig GF 50.000 erreichten, stiegen die
Bretter von 219,5 auf 261,8 im Mittel. Die Münzen sanken von 16,9
auf 14,6 und offene Baustellen von 11,6 auf 8,7. Die Verbesserung
bei den Brettern rechtfertigt weitere Tests, zeigt aber keinen Sieggewinn.

## V14 – gelernte Försterpriorität und verfügbare Besatzung

Beowulf prüft bei der Planung und unmittelbar vor dem Auftrag, ob die Lager noch mindestens
einen freien Soldaten zusätzlich zu offenen Militärbaustellen, ausstehenden Aufträgen und
neuen Militärgebäuden ohne Besatzung und ohne bestellte Truppen haben. Die Rechnung ist
global und garantiert weder die Erreichbarkeit noch die Besetzung bei Fertigstellung.
Der Spielclient nutzt die Prüfung standardmäßig. Für reproduzierbare frühere Experimente
aktiviert beowulf-battle sie mit `--beowulf-require-garrison`.

Das optionale lineare Modell `--beowulf-timber-model timber_v14.txt` entscheidet bei 1–35k GF
alle 1000 GF, ob Beowulf einen Förster bei Holzfällern priorisiert. Die bisherige Standortsuche,
das Limit von drei priorisierten Förstern und die normale Bauplanung bleiben bestehen.
Eingänge sind Konstante, Holzfäller inklusive Baustellen, fertige Förster, sichtbare ausgewachsene
und junge Nutzbäume im Arbeitsradius, besetzte aktive Sägewerke ohne Eingangsvorrat,
Stämme im Lager und Sägewerk, Lagerbretter und noch fehlende Baustellenbretter.
Die Münzprägereien bleiben frei. Die Gewichtssuche bewertet Bretter nach 25k und 50k GF,
leere Sägewerke, offene Baustellen, Land, Münzen und Waffen. Keine Änderung der bestehenden Modellformate.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary und neuen Ausgabeordnern

```sh
.venv/bin/python train_timber.py .tmp/t14-new/train
cmp .tmp/t14-new/train/timber_v14.txt timber_v14.txt
.venv/bin/python -m analysis.evaluate_timber .tmp/t14-new/eval
```

Training mit 216 Simulationen (18 verschiedene Starts), Auswahl mit 72 Simulationen
(18 weitere Starts). Ergebnisse gegen AIJH in .tmp/t14/eval auf Eigen2, Suempfe und WIRLAND
mit construction_guided.bin und front_v13.txt. Bei den 33 von 36 Starts, die in allen vier Varianten
50k GF erreichen, ergeben sich durchschnittlich 234,06 Bretter für V13, 234,45 mit Besatzungsprüfung,
270,70 zusätzlich mit fester Försterregel und 277,52 mit gelernter Priorität.
Suempfe 120201 Platz 0 steigt von 155 auf 221 Bretter, der Sieg erfolgt nach 64800 statt 141627 GF.
Bei 12 weiteren Paaren bis 400k GF sinken Aufträge bei leerem Soldatenlager von 252 auf 0.
Siege/Niederlagen/Zeitlimits ändern sich von 4/5/3 auf 4/3/5.

Mit dem gebündelten Baumodell ohne Frontpolicy (.tmp/t14/default) steigen auf 23 von 24
vergleichbaren Starts die Bretter von 244,65 auf 265,61, die Waffen fallen von 8,26 auf 5,13.
Daher bleibt die gelernte Försterpriorität im Experiment.

## V15 – Holzversorgung und Rekrutierung

Für V15 bleibt das reguläre construction_model.bin unverändert. Trainiert wird die Entscheidung,
ob ein Förster in den ersten 35000 GF Vorrang vor anderen Bauaufträgen erhält. BWT2 ergänzt
die neun BWT1-Eingänge um Baustellen für Kohle, Erz, Schmelze, Schmiede und Brauerei
(als Summe), fertige Schmelze und Schmiede (je ein Bit), Eisen- und Biervorrat sowie freie
Soldaten. Für BWT1 bleiben die sechs Zusatzgewichte null.

Alle Vergleiche nutzen die Besatzungsprüfung, keine separate Frontpolicy, keine Münzsperre
und dieselbe Bauplanung. AIJH spielt auf Eigen2, Suempfe und WIRLAND jeweils beide Positionen.
Rekruten sind die Summe der tatsächlichen Rekrutierungen bis 50000 GF inklusive der Rekrutierung
aus Startwaren. Leere Sägewerke zählen als Messzeitpunkte mit mindestens einem aktiven Sägewerk
und insgesamt null Stämmen an den Sägewerken. Abtastung alle 1000 GF.

Der erste Lauf mit 480 Trainings- und 120 Validierungspartien reproduzierte in 52 von 54
vergleichbaren Starts die Messwerte ohne Sonderpriorität. Deshalb erhöht der zweite Lauf die
Strafe je Messzeitpunkt ohne Holz von 4 auf 13 und den Brettwert von 0,65 auf 0,95 bis 280
Bretter. Dazu kommen 3 Punkte für Eisen, 7 für Waffen, 16 für Rekruten, 2 für Münzen und
0,045 pro Gebietspunkt. Vorzeitig beendete Partien zählen mit +1000 oder −1000.
Die zweite Suche verwendet 288 Trainingspartien auf 36 Starts und vier Kandidaten auf
36 weiteren Starts zur Validierung. Die anschließenden Teststarts sind neu.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python train_timber_economy.py .tmp/t15-new/train
    cmp .tmp/t15-new/train/timber_v15.txt timber_v15.txt
    .venv/bin/python -m analysis.evaluate_timber_economy .tmp/t15-new/eval

Spieloptionen für beowulf-battle ab extras/beowulf

    --beowulf-unified-construction --beowulf-require-garrison --beowulf-timber-model timber_v15.txt

Ergebnis des zweiten Laufs in .tmp/t15/eval2. Bei 57 von 60 Starts erreichen alle Varianten
50000 GF. Mittelwerte im direkten Vergleich

| Variante | Bretter | Eisen | Waffen | Rekruten | Leere Sägewerke |
| --- | ---: | ---: | ---: | ---: | ---: |
| Basis | 264,67 | 24,81 | 8,96 | 8,81 | 3,07 |
| V14 | 282,70 | 23,67 | 6,04 | 7,65 | 1,21 |
| V15 | 282,07 | 25,04 | 8,16 | 7,67 | 1,81 |

Auf Eigen2 sinkt die Bierproduktion von 11,30 (Basis) auf 2,35 (V15). Zwischen 21000 und
50000 GF liegen bei V15 im Schnitt zu 14,40 von 30 Messzeitpunkten Schwert, Schild und Helfer
gemeinsam in einem Lager, aber kein Bier in irgendeinem Lager. Bei der Basis passiert das
zu 7,35 Zeitpunkten. Das spricht für einen Engpass bei der Bierversorgung.
Bei weiteren 18 Starts bis 400000 GF ergeben sich Siege/Niederlagen/Zeitlimits von 1/4/13
für die Basis, 3/4/11 für V14 und 2/4/12 für V15. Suempfe 120201 Platz 0 gewinnen
alle drei nach 58200, 48600 und 51000 GF. V15 bleibt optional.

## V16 – gemeinsame Bauprioritäten für die Rekrutierung

V16 kombiniert das reguläre Baumodell und die V15-Försterpriorität mit einem kleinen
linearen Modell (BWR1). Es darf alle 1000 GF von 6000 bis 80000 GF einen zusätzlichen
Bauauftrag priorisieren. Die Alternativen sind Farm, Brunnen, Brauerei, Kohlemine,
Eisenerzmine, Schmelze, Waffenschmiede und Abwarten. Die reguläre Bauplanung läuft weiter.
Der Zusatzauftrag erfordert einen möglichen Bauplatz, weniger als drei fertige Betriebe
dieses Typs und keine gleichartige offene Baustelle oder ausstehende Baugenehmigung.

Die sieben Grundgewichte gelten in der oben genannten Reihenfolge. Die übrigen acht
Gewichte bewerten fehlende Erstversorgung, vorhandene Gebäude, leeren Vorrat, Vorrat
bis sechs Einheiten, Differenz zwischen vollständigen Schwert-Schild-Paaren und Bier
(je nach Produktionszweig mit umgekehrtem Vorzeichen), vorhandene Zulieferer und Abnehmer
sowie die frühe Spielphase vor 15000 GF. Lagerzahlen sind global. Verteilung und Transport
werden nicht vom Modell gesteuert.

Ein Rekrut zählt 55 Punkte, eine produzierte Waffe 4, ein Eisen 2. Dazu kommen Bretter,
Gebiet und Münzen sowie Abzüge für leere Sägewerke und fehlendes Bier bei vorhandener
Ausrüstung. Die Rekrutierungsereignisse werden bis 50000 GF gezählt. Frühere Siege und
Niederlagen erhalten +2000 bzw. −2000 Punkte. Drei Generationen mit je acht Kandidaten
und zwölf Starts ergeben 288 Trainingspartien. Vier Finalisten spielen je 36 neue Starts.
Die Modellwahl erfolgt vor dem Vergleich gegen AIJH auf separaten Starts.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python train_recruitment.py .tmp/t16-new/train
    cmp .tmp/t16-new/train/recruitment_v16.txt recruitment_v16.txt
    .venv/bin/python -m analysis.evaluate_timber_economy --v16 .tmp/t16-new/eval

Optionen für beowulf-battle ab extras/beowulf

    --beowulf-unified-construction --beowulf-require-garrison --beowulf-timber-model timber_v15.txt --beowulf-recruitment-model recruitment_v16.txt

Ergebnisse in .tmp/t16/eval. Von 60 Starts erreichen 56 in allen Varianten 50000 GF.
Alle Varianten rekrutieren sechs Soldaten vor der ersten V16-Entscheidung.
Danach rekrutiert V16 auf 39 Starts mehr als V15, auf 14 gleich viele und auf drei weniger.

| Variante | Rekruten ab 6000 GF | Bier | Waffen | Bretter | Eisen |
| --- | ---: | ---: | ---: | ---: | ---: |
| Basis | 2,41 | 12,91 | 9,59 | 255,29 | 23,02 |
| V15 | 1,68 | 10,48 | 8,02 | 278,62 | 24,91 |
| V16 | 5,86 | 22,11 | 15,68 | 260,34 | 21,48 |

Auf Eigen2 steigt die Bierproduktion gegenüber V15 von 2,45 auf 7,10. Zugleich gibt es
mehr Zeitpunkte mit kompletter Ausrüstung und fehlendem Bier (19,25 statt 12 von 30).
Auf Suempfe 120201 Platz 0 gewinnen V15 und V16 nach 51000 GF.

Weitere 18 Starts mit Limit 400000 GF ergeben für Basis, V15 und V16 jeweils
5/3/10, 4/5/9 und 3/7/8 Siege/Niederlagen/Zeitlimits. Der Unterschied zwischen V15
und V16 in den aggregierten Ergebnissen entfällt auf Suempfe (2/0/4 gegen 1/2/3).
Auf den neun Starts, die in allen drei Varianten 100000 GF erreichen, entstehen zwischen
50000 und 100000 GF durchschnittlich 9,67 / 8,33 / 7,78 weitere Rekruten.
Die Stichprobe ist klein. V16 bleibt optional. Künftig sollten auch die Folgen nach
dem Trainingshorizont und der Ausgang der Partie die Auswahl beeinflussen.

## V17 – gemeinsame Auswahl von Rekrutierung und Angriffen

Die Diagnose wiederholt 18 V15- und 18 V16-Partien bis 100000 GF. Die Zeitreihen
für Wirtschaft und Soldatenbestände stimmen mit den früheren Partien überein.
Bei 16 gemeinsamen Starts bis 50000 GF hat V16 gegenüber V15 im Mittel 3,56
zusätzliche Rekruten, aber nur 0,25 zusätzliche Soldaten im Bestand. Im Hinterland
(FrontierDistance::Far) stehen 14,75 statt 10,25 Mann. Gegen Militärgebäude
werden 8,94 statt 5,06 Soldaten vom niedrigsten Rang entsandt. Die Ereignisse
zählen Einsätze und können denselben Soldaten mehrfach erfassen. Verluste sind
Anfangsbestand plus Rekrutierungen minus Endbestand. Daraus lässt sich keine
eindeutige Zuordnung zu Angriffen oder Verteidigung ableiten.

BWR2 enthält 15 Industriegewichte wie BWR1, die Dauer der zusätzlichen
Baupriorität in Tausend GF und vier prozentuale Zuschläge für die erforderliche
Überlegenheit bei Landangriffen auf Militärgebäude. Der Zuschlag setzt sich aus
Grundwert, durchschnittlicher Stärke unter fünf, weniger als drei freien Soldaten
und Spielzeit vor 50000 GF zusammen. Er kann die bisherige Prüfung nur verschärfen.
Die Auswahl ergab 44 Tausend GF und die Zuschläge −2, 112, 58 und 31 Prozentpunkte.
BWR1 behält 80000 GF und die bisherigen Angriffsentscheidungen.

Drei Generationen mit sechs Kandidaten und sechs Starts bis 125000 GF ergeben 108
Trainingspartien. Vier Kandidaten spielen jeweils zwölf weitere Starts bis 175000 GF.
Siege und Niederlagen erhalten ±5 bis ±6 Punkte abhängig vom Zeitpunkt. Bei Zeitablauf
zählen relative Unterschiede bei Gebiet, Militärstärke, Soldatenzahl und Warenbestand
mit höchstens ±2 Punkten. Keine separate Frontpolicy. Der Test umfasst 24 neue Starts
je Variante auf Eigen2, Suempfe und WIRLAND, jeweils beide Plätze bis 400000 GF.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python -m analysis.trace_v16 .tmp/t17-new/trace
    .venv/bin/python train_joint_campaign.py .tmp/t17-new/train
    cmp .tmp/t17-new/train/campaign_v17.txt campaign_v17.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t17-new/eval v16
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t17-new/eval v17
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t17-new/eval combat
    .venv/bin/python -m analysis.campaign_ablation .tmp/t17-new/ablation

Optionen für beowulf-battle ab extras/beowulf

    --beowulf-unified-construction --beowulf-require-garrison --beowulf-timber-model timber_v15.txt --beowulf-recruitment-model campaign_v17.txt

Ergebnis im Test (.tmp/t17/eval). Die letzten drei Spalten sind Mittelwerte der 15
Starts, die in allen drei Varianten mindestens 100000 GF erreichen.

| Variante | Siege | Niederlagen | Zeitlimit | Rekruten | Verluste | Bestand |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| V16 | 1 | 7 | 16 | 21,80 | 33,80 | 34,00 |
| V16 mit V17-Angriffsentscheidung | 2 | 5 | 17 | 21,60 | 32,93 | 34,67 |
| V17 | 4 | 6 | 14 | 17,87 | 27,47 | 36,40 |

Auf Suempfe verbessert sich V17 von 0/2/6 auf 2/1/5, auf WIRLAND bleibt es
bei null Siegen. Die separate Prüfung auf zwölf anderen Starts bis 100000 GF
(.tmp/t17/ablation) ergibt 2/0/10 für V16 und für V16 mit neuer Angriffsentscheidung,
0/2/10 mit alleiniger Wirtschaftsänderung und 0/1/11 für V17.
Der Vorteil ist somit nicht stabil belegt. V17 bleibt optional.

## V18 – Garnisonen und Angriffe

BWR3 übernimmt die ersten 16 Werte von V17 und trainiert vier Angriffszuschläge gemeinsam
mit sieben Gewichten für Garnisonen (Grundwert, Ziele, Nähe, Kapazität, Anzahl der Soldaten
ab Rang 3, Hinterland und Münzbestand). Der bestehende Mechanismus für Besatzungsgrenzen
berücksichtigt nun auch das Hinterland. Das Beförderungsgebäude und angegriffene Standorte
bleiben ausgenommen. Freigewordene Soldaten verteilt die Spielengine. Münzlieferungen und
Beförderungen durch Münzen werden als Ereignisse erfasst. Eine Münze kann mehrere Soldaten
befördern. Die Verteilung der Münzen selbst wurde nicht umgestellt.

108 Trainingspartien, 48 Validierungspartien und 24 neue Starts je Variante gegen AIJH.
Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python train_joint_campaign.py --garrisons .tmp/t18-new/train
    cmp .tmp/t18-new/train/campaign_v18.txt campaign_v18.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t18-new/eval v17 --seed 180200
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t18-new/eval v18 --seed 180200

Für beowulf-battle gelten die Optionen von V17 mit campaign_v18.txt als Modell.

Siege/Niederlagen/Zeitlimits steigen von 3/5/16 auf 8/5/11. Auf Eigen2 steigen die Siege
von 1 auf 4, auf WIRLAND von 0 auf 2. Suempfe bleibt bei 2. Bei 50000 GF (22 gemeinsame
Starts) sinkt die Zahl stationierter Soldaten ab Rang 3 im Hinterland von 3,36 auf 0,86.
Die freien Reserven steigen von 9,77 auf 14,95. Bei 100000 GF (18 gemeinsame Starts)
steigen Beförderungen zum General durch Münzen von 17,83 auf 18,44, aber die Zahl
stationierter hochrangiger Soldaten an der Front sinkt von 2,44 auf 1,78. Die Verluste
steigen von 37,61 auf 38,78. V18 bleibt bis zur Bestätigung auf weiteren Starts optional.

## V19 – Münzverteilung und Beförderungen

BWR4 ergänzt die unveränderten V18-Gewichte um acht Gewichte für zusätzliche
Münzempfänger neben dem zentralen Beförderungsgebäude. Berücksichtigt werden
Grundwert, Frontnähe, Anzahl unterschiedlicher beförderbarer Ränge, Anzahl
beförderbarer Soldaten, Anwesenheit des zweithöchsten Rangs, laufender Angriff,
Münzen im Gebäude und eigener Münzbestand. Der Zusatzauftrag ist nur bei
beförderbaren Soldaten möglich. Die Spielengine führt Beförderungen durch.

216 Trainingspartien und 72 Validierungspartien auf getrennten Starts. Zusätzlich
zur V17-Ergebniswertung zählen bis 100000 GF Beförderungen zum General (bis 0,15),
Beförderungen an der Front auf Rang 3 oder 4 (bis 0,10) und Beförderungen je
gelieferter Münze (bis 0,10). 60 weitere Starts pro Version, je Karte zehn Seeds
und beide Startplätze bis 400000 GF, dienen ausschließlich dem Test gegen AIJH.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python train_joint_campaign.py --coins .tmp/t19-new/train
    cmp .tmp/t19-new/train/campaign_v19.txt campaign_v19.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t19-new/eval v18 --pairs 10 --seed 190200
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t19-new/eval v19 --pairs 10 --seed 190200

Für beowulf-battle gelten die Optionen von V17 mit campaign_v19.txt als Modell.

Ergebnis (.tmp/t19/eval) in Siegen/Niederlagen/Zeitlimits. V18 erreicht 19/9/32,
V19 21/10/29. Auf Eigen2 (5/4/11) und Suempfe (9/3/8) sind die Summen gleich.
WIRLAND wechselt von 5/2/13 auf 7/3/10. Bei 40 gemeinsamen Starts bis 100000 GF
steigen Münzlieferungen an die Front von 1,95 auf 3,42, Beförderungen zum General
von 17,23 auf 19,00 und stationierte hohe Ränge an der Front von 2,60 auf 3,02.
Die rechnerischen Verluste steigen ebenfalls von 27,45 auf 30,30.
Der geringe Sieggewinn ist nicht gesichert. V19 bleibt optional.

## V20 – Angriffsauswahl und Münzverteilung

V19 gegenüber V18 nach 100000 GF auf 40 gemeinsamen Starts. Rechnerische Verluste
(Anfangsbestand plus Rekrutierungen minus Endbestand) steigen bei 17 Starts, bleiben
bei 14 gleich und sinken bei neun. Auf WIRLAND steigen eigene Verluste um 4,76,
gegnerische um 6,65. Auf Suempfe steigen die eigenen um 3,62 und die gegnerischen
sinken um 3,38. Die Angriffsdaten zählen Einsätze gegen Militärgebäude. Sie
unterscheiden keine individuellen Todesursachen.

BWR4 bleibt kompatibel. Die Suche verändert die vier Angriffszuschläge und die acht
Münzgewichte gemeinsam. Wirtschaft und Garnisonen bleiben auf V19. Zusätzlich zur
V19-Wertung gilt bis 100000 GF eine Korrektur von (gegnerische minus eigene Verluste)
geteilt durch 40, abzüglich eigener Verluste geteilt durch 100 und insgesamt begrenzt
auf −1 bis +1. Siege bleiben höher bewertet als jeder erreichte Zeitablauf.

Reproduktion ab extras/beowulf

    .venv/bin/python -m analysis.campaign_losses .tmp/t19/eval v18 v19
    .venv/bin/python train_joint_campaign.py --joint-coins .tmp/t20-new/train
    cmp .tmp/t20-new/train/campaign_v20.txt campaign_v20.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t20-new/eval v19 --seed 200200 --pairs 10
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t20-new/eval v20 --seed 200200 --pairs 10
    .venv/bin/python -m analysis.campaign_losses .tmp/t20-new/eval v19 v20

216 Trainings- und 72 Validierungspartien. 60 neue Starts gegen AIJH je Version
bis 400000 GF. V19 erzielt 17 Siege, 11 Niederlagen und 32 Zeitlimits, V20
16 Siege, 6 Niederlagen und 38 Zeitlimits. Siege auf Eigen2 5 → 5, Suempfe
2 → 4, WIRLAND 10 → 7. Auf 49 gemeinsam bis 100000 GF laufenden Starts
sinken die mittleren Verluste von 31,04 auf 30,24. Der Rückgang entfällt
auf WIRLAND. Kein belegter Vorteil bei der Siegquote, V20 bleibt optional.

## V21 – Führungen in Siege umsetzen

V20 lag in 18 von 38 Zeitlimitpartien auf den bisherigen Teststarts bei Gebiet und
Militärstärke vorn. In 29 von 38 Partien waren die Soldatenlager am Ende leer.
18 frühere Zeitlimitpartien dienen nun als Trainingsstarts. Drei Generationen mit
fünf Kandidaten und je sechs Starts bis 160000 GF ergeben 90 Partien. Weitere
48 Partien auf zwölf neuen Starts bis 225000 GF dienen der Modellauswahl.
Siege erhalten 10 bis 11 Punkte, Niederlagen −11 bis −10. Zeitablauf ergibt
−2,5 bis −1,5, abhängig von den relativen Beständen und der Gebietskontrolle.

BWR5 übernimmt alle V20-Gewichte. Ab 50000 GF bewertet Beowulf alle 5000 GF
den Gebiets- und Militärvorsprung, ausbleibende gegnerische Gebietsverluste
und leere Reserven. Der Modus setzt einen messbaren Vorsprung bei Land oder
Militär und sichtbare Statistiken in einer Zweierpartie voraus. Er verändert die
Gewichtung von Garnisonen mit und ohne erreichbares Ziel, den zusätzlichen
Stärkevorsprung für Angriffe und die Reserveschwelle für neue Militärbaustellen.
Die normale AIJH-Mindestprüfung und die Prüfung auf freie Besatzung bleiben aktiv.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python train_campaign_finish.py .tmp/t21-new/train
    cmp .tmp/t21-new/train/campaign_v21.txt campaign_v21.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t21-new/eval v20 --seed 210200 --pairs 10
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t21-new/eval v21 --seed 210200 --pairs 10

Für beowulf-battle gelten die Optionen von V17 mit campaign_v21.txt als Modell.

60 gepaarte Starts bis 400000 GF pro Version gegen AIJH. Siege/Niederlagen/Zeitlimits
ändern sich von 23/9/28 auf 26/10/24. Von 28 früheren Zeitlimitpartien werden fünf
gewonnen und eine verloren. Von 23 früheren Siegen bleiben 20 erhalten, zwei laufen
ins Limit und einer geht verloren. Eine frühere Niederlage wird zum Sieg. Bei 44
gemeinsamen Starts bis 100000 GF bleiben die rechnerischen Verluste fast gleich
(36,09 gegenüber 36,16). V21 bleibt angesichts der kleinen Differenz optional.

## V22 – festgefahrene Fronten

Bei 19 der 24 V21-Zeitlimits blieb der Gebietswert während der letzten 100000 GF
konstant. In 17 Spielen waren die Lager bei mindestens 90 der letzten 100 Messungen
ohne freie Soldaten. Von 6543 Messungen mit erreichbaren sichtbaren Militärzielen
fehlte bei 4608 eine einsatzbereite Garnison. Nur bei 590 dieser 4608 Messungen
waren Soldaten im Lager. Die Messung belegt keine individuelle Verlustursache.

BWR6 behält V21 bei und lernt sieben zusätzliche Parameter. Ab 50000 GF zählt
Beowulf aufeinanderfolgende Messungen mit sichtbarem Ziel ohne einsatzbereite
Garnison im Abstand von 1000 GF. Die Gewichte bestimmen die nötige Wartezeit,
die Dauer der Konzentration, den Abschlag für Garnisonen ohne Ziel, das Budget
für Gebietsverluste beim Freigeben eines Hinterlandpostens (negativ deaktiviert),
den Mindeststeinvorrat für einen gezielten Katapultauftrag (nicht positiv deaktiviert),
die Schwelle für Besatzungsgrenzen und die Änderung der Angriffsmarge.
Für den Rückbau gelten die Schutzprüfungen für Straßen, Gebäude und Rohstoffe.
Die beste Garnison bleibt von der zusätzlichen Beschränkung ausgenommen.

Training auf den 24 früheren Zeitlimitstarts bis 180000 GF, fünf Varianten je Start.
Vier Kandidaten spielen zwölf neue Starts bis 225000 GF. Die Wiederholung der
24 Trainingsstarts bis 400000 GF ist getrennt vom Test auf 60 neuen Starts.

Reproduktion ab extras/beowulf

    .venv/bin/python -m analysis.retest_stalls --diagnose .tmp/t21/eval/v21
    .venv/bin/python train_campaign_finish.py --breakthrough .tmp/t22-new/train
    cmp .tmp/t22-new/train/campaign_v22.txt campaign_v22.txt
    .venv/bin/python -m analysis.retest_stalls .tmp/t22-new/retest
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t22-new/eval v21 --seed 220200 --pairs 10
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t22-new/eval v22 --seed 220200 --pairs 10

Für beowulf-battle gelten die Optionen von V17 mit campaign_v22.txt als Modell.

Ergebnis auf den 24 Trainingsstarts bis zum vollen Limit (Siege/Niederlagen/Zeitlimits)
2/1/21. Bei 60 neuen Starts gegen AIJH erreicht V21 22/10/28, V22 21/8/31.
Von 28 V21-Zeitlimits werden jeweils eines gewonnen und verloren. Zwei frühere Siege
und drei Niederlagen werden zu Zeitlimits. Bei 20 der 31 V22-Zeitlimits bleibt
das Gebiet während der letzten 100000 GF konstant. V22 bleibt experimentell.

## V23 – langfristiger militärischer Nachschub

Die 24 V21-Zeitlimits wurden bis 400000 GF mit Rohstoffmessungen alle 5000 GF erneut
gespielt. Die letzte Rekrutierung erfolgte im Median bei 152293 GF. In 18 Partien
verschwand die Kohle aus der Reichweite aller bestehenden Kohleminen (Median 185000 GF),
in 19 das Erz aus der Reichweite der Erzminen (Median 170000 GF). Gemessen wird die
erste dauerhaft leere Stichprobe nach einer positiven. Auch der Verlust von Minen
kann dazu führen. Auf der Gesamtkarte waren in 21 Partien am Ende beide Rohstoffe
vorhanden. Bei 200000 GF hatten 20 Spieler keine Kohle im Lager und 19 kein Eisen.
Die Kartenbilanz ist reine Diagnose und kein Eingang der KI.

BWR7 baut auf BWR5 (V21) auf und überspringt die experimentelle V22-Blockadelösung.
Zehn Parameter steuern Ersatzminen, Mindestmenge neuer Vorkommen, Wegkosten der
Expansion, Startzeit, Kohle- und Erzschwellen sowie bei Knappheit die Anteile für
Werkzeugproduktion, Schmelzen, Münzprägung und Nahrung für Goldminen. Die Schwellen
verwenden bekannte Vorkommen im Minenradius und reale Lagerbestände. Die reguläre
Verteilung kehrt bei Erholung mit einem Puffer von 20 Kohle und 10 Erz zurück.

96 Trainingspartien auf den 24 früheren Zeitlimitstarts bis 200000 GF und 48
Validierungspartien auf zwölf anderen Starts bis 225000 GF. Bei Zeitablauf zählen
Rekruten ab 100000 GF in Fenstern von je 25000 GF mit maximal sechs Rekruten pro
Fenster. Frühe Rekruten bleiben geringer gewichtet. Siege und Niederlagen behalten
Vorrang. Der Test umfasst 60 neue Starts pro Variante gegen AIJH bis 400000 GF.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python -m analysis.resource_duration --replay .tmp/t23-new/diagnosis
    .venv/bin/python train_campaign_supply.py .tmp/t23-new/train
    cmp .tmp/t23-new/train/campaign_v23.txt campaign_v23.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t23-new/eval v21 --seed 230200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t23-new/eval v23 --seed 230200 --pairs 10 --supply
    .venv/bin/python -m analysis.resource_duration .tmp/t23-new/eval/v21 .tmp/t23-new/eval/v23

Für beowulf-battle gelten die Optionen von V17 mit campaign_v23.txt als Modell.

Ergebnis auf 60 neuen Starts (Siege/Niederlagen/Zeitlimits). V21 erreicht 25/13/22,
V23 19/15/26. Zehn frühere Siege enden am Zeitlimit. Auf 28 Starts, die beide
Versionen bis 200000 GF spielen, entstehen zwischen 100000 und 200000 GF im Mittel
14,96 bzw. 14,93 Rekruten. Zwischen 150000 und 200000 GF rekrutieren noch 18 bzw.
15 Spieler. Der geplante langfristige Vorteil ist ausgeblieben. V23 bleibt optional.

## V24 – Expansion zu sichtbaren Minenplätzen

In den 24 früheren V21-Zeitlimitpartien lagen am Ende in 18 Fällen keine
Kohlevorkommen und in 19 Fällen keine Erzvorkommen im Radius bestehender Minen.
Nur in vier bzw. zwei dieser Fälle wies die Bauplatzprüfung noch einen passenden
Minenplatz im eigenen Gebiet aus. In neun bzw. elf Fällen gab es noch neutrale
Vorkommen, in zehn bzw. neun Fällen Vorkommen des Gegners (Überschneidungen
möglich). Diese Bilanz kennt die ganze Karte und belegt weder Sichtbarkeit noch
Erreichbarkeit. V23 verschob nur bereits geplante Militärstandorte um bis zu
fünf Felder und bewertete die Vorkommen ohne Prüfung eines neuen Minenplatzes.

BWR8 ergänzt V21 um acht Parameter. Ersatzschwelle, Mindestertrag, Startzeit,
freie Soldaten, Kohle- und Erzgewicht, Abschlag für vorhandene Reichweite und
Abstandskosten. Beowulf sucht nach bekannten Rohstoffen im Radius sichtbarer
neutraler Minenplätze. Bereits abgedeckte Felder zählen nicht erneut. Nutzbare
eigene Minenplätze haben Vorrang. Andernfalls kann Beowulf eine Kaserne so
platzieren, dass ihr Gebiet den Zielplatz einschließt. Ein neuer Versuch ist
frühestens nach 10000 GF möglich. Gegnerisches Gebiet ist ausgeschlossen.

96 Trainingspartien und 48 Validierungspartien. Zusätzlich zur V23-Wertung
werden bei Zeitablauf die Übernahme eines Zielplatzes und die Fertigstellung
des passenden Minentyps genau dort belohnt. Pro Kategorie zählen maximal zwei
Erfolge. Die Zählung misst spätere Übernahme und Bau am Ziel, keine Kausalität.

Reproduktion ab extras/beowulf mit frisch gebautem Release-Binary

    .venv/bin/python -m analysis.deposit_access .tmp/t23/diagnosis
    .venv/bin/python train_campaign_supply.py --expansion .tmp/t24-new/train
    cmp .tmp/t24-new/train/campaign_v24.txt campaign_v24.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t24-new/eval v21 --seed 240200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t24-new/eval v24 --seed 240200 --pairs 10 --supply
    .venv/bin/python -m analysis.deposit_access .tmp/t24-new/eval/v24
    .venv/bin/python -m analysis.resource_duration .tmp/t24-new/eval/v21 .tmp/t24-new/eval/v24

Für beowulf-battle gelten die Optionen von V17 mit campaign_v24.txt als Modell.

60 neue Starts je Version auf Eigen2, Suempfe und WIRLAND. V21 erzielt 21 Siege,
14 Niederlagen und 25 Zeitlimits. V24 erreicht 20/16/24. 19 Expansionsaufträge
in 15 Spielen führen zu 18 später übernommenen Zielplätzen, aber nur drei exakt
dort fertiggestellten passenden Minen. Auf den 23 beidseitig bis 200000 GF
laufenden Starts sinkt die Zahl der Rekruten zwischen 100000 und 200000 GF von
9,91 auf 8,87. V24 bleibt optional.

## V25 – Vom Landgewinn zur Förderung

Die 14 V24-Partien mit Landgewinn aus dem V24-Vergleich wurden mit zusätzlichen
Ereignissen erneut gespielt. Von 18 gewonnenen Zielplätzen waren 12 bei einer
Prüfung bebaubar. Für alle 12 fand die Straßenvorschau mindestens einmal einen
Weg. Drei unterschritten zeitweise die Mindestmenge von 11 neu erschlossenen
Rohstoffeinheiten. Drei Minen wurden am Ziel fertig, zwei förderten dort.
Bei 14 Zielen förderte später eine passende Mine in höchstens zwei Feldern
Abstand, einschließlich der beiden direkten Treffer. Das belegt weder die
Nutzung desselben Rohstofffelds noch einen ursächlichen Effekt der Expansion.
Die Auswertung berücksichtigt keine Abkürzungen über den Kartenrand.

BWR9 optimiert die acht Expansionsparameter gemeinsam mit Mindestmenge,
Suchradius, Priorität, Wiederholungsintervall und Nahrungsverteilung.
Beowulf prüft den Straßenanschluss von Militärgebäude und Mine vorab.
Bei Zeitablauf erhält die V23-Wertung pro produktivem Ziel 0,4 Zusatzpunkte
und pro unproduktivem Ziel 0,1 Punkte Abzug, jeweils für höchstens zwei Ziele.
96 Trainingspartien enthalten die 14 Diagnosestarts. Es folgen 48
Validierungspartien und ein separater Vergleich gegen AIJH.

    .venv/bin/python -m analysis.mine_followup .tmp/t25-new/diagnosis --replay
    .venv/bin/python train_campaign_supply.py --followup .tmp/t25-new/train
    cp .tmp/t25-new/train/campaign_v25.txt campaign_v25.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t25-new/eval v24 --seed 250200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t25-new/eval v25 --seed 250200 --pairs 10 --supply
    .venv/bin/python -m analysis.mine_followup .tmp/t25-new/eval/v25
    .venv/bin/python -m analysis.resource_duration .tmp/t25-new/eval/v24 .tmp/t25-new/eval/v25
    .venv/bin/python -m analysis.mine_followup .tmp/t25-new/paired24 --replay --reference .tmp/t25-new/eval/v24

60 identische Starts je Version auf Eigen2, Suempfe und WIRLAND, beide
Startplätze, maximal 400000 GF. V24 erreicht 16 Siege, 17 Niederlagen und
27 Zeitlimits. V25 erreicht 22/17/21. Von den 27 Zeitlimits werden sechs zu
Siegen und drei zu Niederlagen. Drei V24-Siege laufen ins Zeitlimit, drei
V24-Niederlagen werden Siege. Auf 23 gemeinsamen Langläufern steigt die mittlere
Rekrutierung zwischen 100000 und 200000 GF von 10,48 auf 12,30.

Die 18 V24-Wiederholungen mit Landgewinn stimmen in Sieger und Spielerwerten
überein. V24 und V25 erteilen 29 bzw. 22 Aufträge, übernehmen 27 bzw. 21 Ziele
und stellen dort sieben bzw. acht Minen fertig. Direkt am Ziel fördern drei
bzw. vier Minen. Einschließlich Nachbarschaft sinkt die Quote von 19/27 auf
12/21. Alle 21 bzw. 18 bei einer Prüfung bebaubaren Ziele hatten mindestens
einmal eine mögliche Route. Ein besserer Ertrag der Expansion ist damit trotz
mehr Siegen nicht belegt. V25 bleibt optional.

## V26 – Zusätzliche Förderung und Rekrutierung durch Expansion

Für jeden Start gibt es eine Kontrollpartie gegen AIJH mit der V25-Politik.
Der früheste Auftrag zur gezielten Minenexpansion liegt darin bei 1000000 GF,
also nach dem Spielende. Normale Expansion und Ersatzminen bleiben aktiv.
Die zwei auch für Ersatzminen genutzten Schwellen bleiben bei 125 und 13.
Die anderen elf BWR9-Gewichte werden gemeinsam optimiert.

Pro Start zählt die Differenz zur Kontrolle bis zum früheren Ende beider
Partien. Gezählt werden alle eigenen Produktionseinheiten Kohle, Eisenerz
und Eisen sowie rekrutierte Soldaten. Damit gehen verdrängte Produktion und
Folgewirkungen anderer Spielverläufe ein. Einzelne Soldaten lassen sich
keiner bestimmten Mine zuordnen. Bei Zeitlimit ergänzt eine begrenzte
Belohnung die bisherige Spielwertung. Sie gewichtet zusätzliche Rekruten am
stärksten und honoriert gleichzeitigen Zuwachs bei mindestens einem Rohstoff,
Eisen und Rekruten. Bei einer Entscheidung zählt allein die Ergebniswertung.

24 frühere Starts mit Expansion, vier Kandidaten je Start, drei Runden.
Die vier Finalisten spielen je zwölf neue Validierungsstarts. Die 60 Teststarts
auf Eigen2, Suempfe und WIRLAND nutzen beide Sitzpositionen bis 400000 GF.
Für den Dreiervergleich gilt auf jedem Start die kürzeste der drei Spielzeiten.

    .venv/bin/python train_expansion_return.py .tmp/t26-new controls
    .venv/bin/python train_expansion_return.py .tmp/t26-new train
    cp .tmp/t26-new/campaign_v26.txt campaign_v26.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t26-new/eval v25 --seed 260200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t26-new/eval v26 --seed 260200 --pairs 10 --supply
    .venv/bin/python train_expansion_return.py .tmp/t26-new report

V25 erzielt 20 Siege, 11 Niederlagen und 29 Zeitlimits. V26 erreicht 18/11/31.
Zwei Siege auf WIRLAND laufen ins Zeitlimit. Auf 19 Starts löst mindestens
eine Version einen gezielten Auftrag aus. Gegenüber der Kontrolle produzieren
die 24 Aufträge von V25 in Summe 676 zusätzliche Kohle, 566 Erz, 183 Eisen
und 79 Rekruten. V26 erreicht mit 29 Aufträgen nur 489 zusätzliche Kohle,
451 Erz, 133 Eisen und 43 Rekruten. V25 bleibt die Empfehlung.

## V27 – Wann lohnt sich eine Minenexpansion?

BWR10 ergänzt die unveränderten V25-Gewichte um sechs gemeinsam trainierte
Gewichte. Vor einem Auftrag für ein neutrales Vorkommen wird ein positiver
Wert verlangt. Zur Konstanten kommen folgende Beiträge hinzu.

- Entfernung zum nächstgelegenen Lager als untere Grenze der Transportstrecke, negativ
- Freie Helfer in den Lagern (maximal zehn) abzüglich wartender Waren an der nächsten Lagerflagge
- Gelagertes Brot, Fleisch und Fisch pro Kohle- oder Eisenmine einschließlich der geplanten Mine, maximal zehn
- Bereits erschlossene Restmenge plus Lagerbestand des Zielrohstoffs in Fünfereinheiten, maximal zwanzig, negativ
- Neu erreichbare Menge in Fünfereinheiten, maximal zwanzig

Die Transportgröße schätzt freie Kapazität. Der tatsächliche Durchsatz der
künftigen Straße ist vor dem Landgewinn unbekannt. Die normale Expansion
bleibt möglich. Das Training nutzt die V26-Wertung und die 24 Trainingsstarts
von V26. Zur Validierung dienen zwölf frühere V26-Teststarts mit gezielten
Aufträgen. Ihre Kontrollläufe und die Trainingskontrollen wurden wiederverwendet.
60 neue Teststarts mit je drei Varianten gegen AIJH bleiben separat.

    .venv/bin/python train_expansion_return.py .tmp/t27-new controls --gate
    .venv/bin/python train_expansion_return.py .tmp/t27-new train --gate
    cp .tmp/t27-new/campaign_v27.txt campaign_v27.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t27-new/eval v25 --seed 270200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t27-new/eval v27 --seed 270200 --pairs 10 --supply
    .venv/bin/python train_expansion_return.py .tmp/t27-new report --gate

Die Finalisten 0 und 3 erzielten dieselbe Validierungswertung. Auf allen
24 Trainingsstarts blieb auch ihre Gesamtwertung gleich. Die stabile
Sortierung wählte Kandidat 0 mit den Gewichten 100, 1, 4, 9, 1, 1.
Die hohe Konstante begünstigt Expansion. Die strengeren Kandidaten 1 und 2
erreichten 1,94 und 1,78 statt 2,20 mittlerer Validierungspunkte.

V25 und V27 erreichten jeweils 19 Siege, 9 Niederlagen und 32 Zeitlimits.
Auf jedem Start waren Ausgang, Auftragszahl und Produktionsmengen im
gemeinsamen Zeitfenster identisch. 40 Aufträge in 27 Partien gingen gegenüber
der Kontrolle mit 200 zusätzlichen Kohle-, 384 Erz- und 108 Eiseneinheiten
sowie drei zusätzlichen Rekruten einher. Auf Eigen2 betrug die Differenz
−52 Rekruten, auf Suempfe +15 und auf WIRLAND +40. Die Unterschiede zwischen
Karten und Starts sprechen gegen die Übertragung eines einzigen mittleren
Effekts auf einzelne Aufträge. V27 bleibt experimentell.

## V28 – Einzelne Expansionsaufträge auslassen

Aus den V25-Läufen der V26- und V27-Vergleiche stammen 46 Starts mit 64
Aufträgen. Pro Start wird einmal mit allen Aufträgen gespielt. Pro Auftrag
gibt es eine weitere Partie mit identischem Seed und Platz gegen AIJH.
Nur der ausgewählte Auftrag entfällt. Beide Varianten haben danach dieselbe
Sperrfrist von 10000 GF. Eine spätere Expansion zum selben Ziel bleibt möglich.
Der Vergleich misst also den Wert sofortigen Handelns gegenüber Abwarten.

BWR11 setzt auf den unveränderten V25-Gewichten auf. Nach der Standortwahl
bewertet es den konkreten Auftrag mit acht linearen Gewichten für Konstante,
negative Entfernung, Transportkapazität, Nahrung, negative Reserven, neu
erschließbare Menge, Erzindikator und Spielphase in 25000-GF-Schritten.
Die letzte Zahl der Modelldatei ist der einmalig zu überspringende Auftrag
(ab eins). Im trainierten Modell steht dort null.

Der Trainer prüft die Auftragshistorie, Position und Merkmale am Eingriff
sowie die vorherigen Produktions- und Rekrutierungsereignisse beider Seiten.
Ein besseres Ergebnis zählt +4, ein schlechteres −4. Bei zwei Zeitlimits
zählen die Differenz der Spielwertungen und der Produktionsbonus aus V26 bis
zum gemeinsamen Zeithorizont, begrenzt auf ±3. Bei gleichem Sieger zählt der
Zeitunterschied. Eine Ridge-Regression schätzt diesen Vorteil. Die Wahl der
Regularisierung erfolgt mit jeweils einem ausgelassenen Seed über alle Karten,
Startpositionen und Aufträge. Ein positiver Wert löst den Auftrag aus.

    .venv/bin/python train_expansion_decision.py .tmp/t28-new/branches collect
    .venv/bin/python train_expansion_decision.py .tmp/t28-new/branches train
    cp .tmp/t28-new/branches/campaign_v28.txt campaign_v28.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t28-new/eval v25 --seed 280200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t28-new/eval v28 --seed 280200 --pairs 10 --supply
    .venv/bin/python -m analysis.expansion_decisions .tmp/t28-new/eval

Die Startauswahl für collect stammt aus den V25-Läufen von V26 und V27 und ist in campaign_starts.json hinterlegt.

Alle 64 Paare bestanden die Prüfungen. Sofortige Expansion verbesserte die
Ergebniskategorie sechsmal, verschlechterte sie neunmal und ließ sie 49-mal
gleich. Auch die beste Regularisierung (64) erreichte in der Kreuzvalidierung
mit −16,51 weniger summierten Vorteil als immer zu expandieren (+0,18).

60 neue Starts je Version auf Eigen2, Suempfe und WIRLAND bis 400000 GF.
V25 und V28 erreichten je 16 Siege, 17 Niederlagen und 27 Zeitlimits. Zwei
Siege wurden Zeitlimits und zwei Zeitlimits Siege. V28 wartete 14-mal in
elf Partien. Die Auftragszahl sank von 24 auf 13. Bis zum jeweils früheren
Spielende betrug die Differenz zu V25 in Summe −42 Kohle, +19 Erz, −32 Eisen
und −30 Rekruten. V28 bleibt experimentell, V25 bleibt die Empfehlung.

## V29 – Bedrohung und Auslastung vor der Minenexpansion

BWR12 übernimmt die V25-Standortwahl und lernt die Entscheidung zwischen
Auftrag und Abwarten aus 14 Eingängen. Zu den acht V28-Merkmalen kommen die
Anzahl sichtbarer gegnerischer Militärgebäude in Angriffsreichweite des
geplanten Postens, die Nähe des nächsten Gegners innerhalb dieser Reichweite,
die eigenen dort stationierten Soldaten sowie drei Transportmerkmale.

An eigenen Flaggen bis zehn Felder um Posten oder Mine zählt jeder vorhandene
Straßenabschnitt länger als ein Feld einmal. Die Spiellogik misst für jeden
Träger den Arbeitszeitanteil im letzten Messintervall. Beowulf verwendet
Mittelwert und Maximum aller dort eingeteilten Träger sowie die Anzahl der
Abschnitte ohne ersten Träger. Ohne Träger beträgt der Mittelwert −1.
Das ist eine lokale Stichprobe. Welche Straßen nach dem Anschluss tatsächlich
genutzt werden, steht zu diesem Zeitpunkt noch nicht fest.

Ein Paar vergleicht den sofortigen Auftrag mit dem Auslassen genau dieser
Gelegenheit. Nach 10000 GF gilt in beiden Varianten wieder die V25-Politik.
Die Variante mit Aufschub dient bei erneuter Gelegenheit als Ausgangspunkt
für das nächste Paar. Pro Start zählen bis zu zehn Entscheidungen. Das
geplante Spielende liegt jeweils mindestens 40000 GF nach der Entscheidung.
Ein früherer Sieg oder eine Niederlage beendet die Partie regulär.
Die letzten zwei Zahlen im Modell steuern die anfänglichen Aufschübe und
den einmaligen Eingriff. Im Test sind beide null.

Die Starts stammen zunächst aus V28 und früheren Versorgungstests, dann
aus neuen Seeds. Die Reihenfolge ist fest. Sobald mindestens 500 geprüfte
Paare vorliegen, endet die Aufnahme nach dem letzten vollständigen Start.
Die Kreuzvalidierung gruppiert alle Varianten, Karten und Plätze desselben
Seeds. Die 60 Teststarts ab 290200 bleiben ausgeschlossen.

    .venv/bin/python train_local_expansion.py .tmp/t29-new/branches
    cp .tmp/t29-new/branches/campaign_v29.txt campaign_v29.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t29-new/eval v25 --seed 290200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t29-new/eval v28 --seed 290200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t29-new/eval v29 --seed 290200 --pairs 10 --supply
    .venv/bin/python -m analysis.expansion_decisions .tmp/t29-new/eval v29

Aus 1569 untersuchten Starts lieferten 389 Starts mit 230 Seeds genau 500
verschiedene Paare (281 WIRLAND, 184 Suempfe, 35 Eigen2). Sofortige Expansion
verbesserte die Ergebniskategorie 47-mal und verschlechterte sie 51-mal.
Bei 27 Entscheidungen in Reichweite eines sichtbaren Gegners waren es zwei
Verbesserungen und zwei Verschlechterungen. 455 Entscheidungen hatten einen
positiven Spitzenwert der Trägerauslastung. Unbesetzte Straßenabschnitte
kamen in diesen Trainingsdaten nicht vor. Die beste Kreuzvalidierungswertung
betrug 27,60 bei Regularisierung 16, gegenüber 72,23 für immer annehmen.

60 neue Starts pro Variante gegen AIJH bis 400000 GF, in der Reihenfolge
Siege, Niederlagen und Zeitlimits. V25 erreichte 22/11/27, V28 23/11/26
und V29 21/11/28. V29 wartete bei acht von 23 Gelegenheiten in fünf Partien
und erteilte 15 Aufträge gegenüber 18 bei V25. Bis zum jeweils früheren Ende
entstanden gegenüber V25 insgesamt 19 Kohle, 18 Erz, 21 Eisen und 26 Rekruten
weniger. Keine der 23 Entscheidungen lag in direkter gegnerischer Reichweite.
Ohne die Transportmerkmale würde die lineare Entscheidung in sieben der 23
beobachteten Situationen anders ausfallen. Das ist eine Nachrechnung, keine
erneute Simulation. V29 bleibt experimentell.

## V30 – Front bei stagnierendem Vorsprung verstärken

Die Diagnose verwendet die 26 V28-Zeitlimits der Serie 290200–290209.
Acht Partien endeten mit mehr Land und höherem Warenwert als AIJH. In den
letzten 100000 GF hatten 21 der 26 Partien bei mindestens 90 von 100 Messungen
keine Soldaten in den Lagern. In 20 kam kein Rekrut mehr hinzu, bei 18 blieb
die Landesfläche konstant. Unter den acht Partien mit doppeltem Vorsprung
trafen diese Kriterien auf fünf, vier bzw. drei zu.

In den acht Partien verzeichnete Beowulf über das ganze Spiel 1346 Messungen
mit Feindkontakt ohne angriffsbereite Truppen. Nur bei 363 waren Soldaten im
Lager und bei 335 mehr als ein Soldat in mindestens einer entfernten Garnison.
Diese Kategorien können sich überschneiden. Der Befund erklärt, warum zusätzliche
Angriffsbefehle allein die Blockade oft nicht lösen. Die Messungen weisen
auf Personalengpässe hin, belegen aber keine eindeutige Kausalität.

BWR13 verwendet V28 und trainiert acht zusätzliche Parameter. Ab 80000 GF
prüft Beowulf bei sichtbaren Statistiken in Zweierpartien, ob der Gegner
zuletzt kein Land verloren hat, ein eigener Landvorsprung besteht und
Militärstärke oder Warenwert ausreichen. Bei anhaltendem Kontakt ohne
Angriffsbereitschaft priorisiert Beowulf Garnisonen nahe einem aussichtsreichen
Angriffspunkt. Der Suchlauf bewertet Wartezeit, Dauer, Konzentration der
Garnisonen, erlaubten Landverlust beim Rückbau, Steinreserve für Katapulte,
Garnisonsgrenze, Angriffsmarge und Radius. V30 wählte 6, 20, 117, 8, 6, 118,
92 und 2. Die ersten beiden Werte sind in Tausend GF angegeben.

Trainiert wurde auf 15 älteren V28-Zeitlimits mit Landvorsprung aus Serie
280200, vier Kandidaten pro Start bis 300000 GF. Vier Finalisten spielten
auf neun anderen V28-Zeitlimits der Serie 290200 bis 400000 GF. Die
abschließende Serie ab 300200 blieb von der Auswahl getrennt.

    .venv/bin/python -m analysis.late_focus .tmp/t29/eval/v28
    .venv/bin/python train_late_focus.py .tmp/t30-new/train
    cp .tmp/t30-new/train/campaign_v30.txt campaign_v30.txt
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t30-new/eval v28 --seed 300200 --pairs 10 --supply
    .venv/bin/python -m analysis.evaluate_campaign .tmp/t30-new/eval v30 --seed 300200 --pairs 10 --supply

Auf 60 identischen Starts ab 300200 erreichte V28 18 Siege, 15 Niederlagen und
27 Zeitlimits. V30 erreichte 21/15/24. Drei Zeitlimits auf WIRLAND wurden Siege,
alle übrigen Ergebniskategorien blieben gleich. V21 erzielte 24/9/27, V25
19/16/25 und die frühere Client-Konfiguration 13/20/27. Die angekündigte
Wiederholung mit anderen Seeds sowie die Modellauswahl stehen im
[Abschlussbericht](HANDOFF_V30.md).

Auf den 60 weiteren Starts ab 300300 gewann V30 23 Partien, verlor 15 und
erreichte 22 Zeitlimits. V28 kam auf 21/15/24 und V21 auf 22/10/28. Für den
Transfer der V30-Parameter auf V21 (BWR14) ergab sich 22/9/29 auf der ersten
und 21/10/29 auf der zweiten Serie. V21 bleibt Standard.
