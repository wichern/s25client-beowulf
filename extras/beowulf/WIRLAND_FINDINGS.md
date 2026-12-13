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
