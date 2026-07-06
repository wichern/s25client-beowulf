                              RETURN TO THE ROOTS
--------------------------------------------------------------------------------

A. Nota referencyjna
B. Instalacja
  1. Windows
  2. Linux
  3. Mac OSX
  4. Katalog ustawień
C. Gra
  1. Stwórz grę
  2. Gra wieloosobowa
  3. Powtórki
  4. Opcje
D. Awaria i błędy
E. Podsumowanie: Aktualizacje i dziennik zmian
F. Licencje

--------------------------------------------------------------------------------

A. Nota referencyjna

  Gra wymaga karty graficznej kompatybilnej z OpenGL2.0 z co najmniej
  64 MB pamięci graficznej. Wystarczy procesor z taktowaniem 800 MHz.
  
  Dodatkowo potrzebna będzie zainstalowana wersja "The Settlers 2
  Gold-Edition" lub oryginalna wersja + Mission-CD.

--------------------------------------------------------------------------------

B. Instalacja

  1. Windows
  
    Obsługiwane są Windows 7 i 10. Windows Vista lub starsze mogą działać,
    ale nie są oficjalnie wspierane.
    
    Aby zagrać w grę, wyszukaj katalogi "DATA" i "GFX" w oryginalnej grze
    S2 Gold-Edition (lub S2 + Mission CD) (z pełnej instalacji lub bezpośrednio 
    z CD) i skopiuj je do folderu RttR w wersji official luub nightly 
    (gdzie znajdziesz plik "Put your S2-Files in here").
    
    Alternatywnie możesz jako Administrator utworzyć symboliczne linki NTFS:
    mklink /D DATA "C:\S2\DATA"
    mklink /D GFX "C:\S2\GFX"
    
    Aby zagrać w RTTR, wystarczy uruchomić s25client.exe.
    
    (W wersjach nightly możesz zaktualizować za pomocą pliku RTTR.BAT)
    
    Uwaga: RTTR nie zmienia żadnych plików z oryginalnej gry.
    Działa jako mod do gry.

   -----------------------------------------------------------------------------

  2. Linux
  
    Będziesz potrzebować następujących pakietów:
    (Użyj swojego menedżera pakietów lub zainstaluj je ręcznie)
    
    libsdl2 libsdl-mixer2 gettext
    
    Upewnij się, że DirectRendering działa:
    
    glxinfo | grep direct
    
    Jeśli pojawi się wynik "direct rendering: Yes", jest ok.
    Jeśli nie, wydajność będzie niska. Sprawdź akcelerację graficzną.
    
    Instalacja:
    
    wyodrębnij archiwum RTTR, np. do /opt/s25rttr
    
    mkdir -p /opt/s25rttr
    cd /opt/s25rttr
    tar -jxvf s25rttr_*.tar.bz2
    
    Teraz wystarczy skopiować oryginalne pliki do:
    
    /opt/s25rttr/share/s25rttr/S2
    
    Alternatywnie możesz utworzyć symboliczny link do oryginalnego folderu.
    
    /opt/s25rttr/bin/rttr.sh uruchomi grę.
    
    (Wersje nightly automatycznie aktualizują się po uruchomieniu rttr.sh.
     Użyj "sh rttr.sh noupdate", aby utrzymać obecną wersję.)

  ------------------------------------------------------------------------------

  3. Mac OSX
    
    Uruchom grę bezpośrednio z pobranego pakietu aplikacji.
  
  ------------------------------------------------------------------------------
  
  4. Katalog ustawień
    
    Katalog ustawień znajduje się w:
    
    Windows: <UserDir>/Saved Games/Return To The Roots
    Linux:   ~/.s25rttr
    Mac OSX: ~/Library/Application Support/Return To The Roots
    
    Ten folder jest tworzony przy pierwszym uruchomieniu, jeśli nie istnieje.
    Wszystkie logi, ustawienia, zapisy i powtórki znajdują się w podkatalogach 
    tego folderu.

--------------------------------------------------------------------------------

C. Gra

  1. Stwórz grę

    Istnieje tryb dla jednego gracza i tryb wieloosobowy, które można znaleźć 
    w głównym menu. Możesz również grać samodzielnie w trybie wieloosobowym:

    1. Wybierz "Gra wieloosobowa"
    2. "TCP/IP"
    3. "Stwórz grę"
    4. W następnym oknie wybierz nazwę gry, hasło nie jest wymagane.
    5. Na ekranie mapy możesz wybrać jedną z kategorii po lewej stronie 
       (podobnie jak w oryginale) i następnie mapę lub załadować 
       grę (przycisk "Wczytaj grę").
    6. Po wybraniu mapy kliknij "Kontynuuj", co przeniesie Cię do menu hosta. 
        Górna część tego menu pokazuje graczy i ich konfigurację. 
        Uwaga: Aby rozpocząć grę, musisz wypełnić wszystkie sloty graczami 
        komputerowymi lub ludźmi. 
        Alternatywnie możesz zamknąć sloty, klikając na nie.

    Aby szybko rozpocząć grę dla jednego gracza, kliknij "Nieograniczona gra" 
    w menu dla jednego gracza i wykonaj kroki 5 i 6 powyżej.

  2. Gra wieloosobowa

    a) Bezpośrednia gra: Procedura jest taka sama jak w punkcie 1. 
       Inni gracze muszą wybrać "Direct IP", "Dołącz do gry" i następnie 
       wprowadzić adres IP lub nazwę hosta. 
       "Połącz" przeniesie ich do menu hosta.

    b) Dostęp do lobby: Lobby służy do tworzenia własnych gier lub dołączania 
       do gier innych graczy. Zintegrowana jest również funkcja czatu. 
       Potrzebujesz konta na forum na stronie http://www.siedler25.org 
       i użyć go do zalogowania się do lobby gry.

    c) Gry sieciowe (LAN): Obszar LAN jest podobny do lobby, ale pokazuje 
      tylko mapy utworzone w bieżącej sieci LAN i nie wymaga logowania do 
       dołączenia. Możesz również użyć Hamachi lub podobnego programu do 
       tworzenia wirtualnych sieci LAN przez Internet.

    RTTR używa portu 3665 (TCP). Ten port musi być otwarty, aby utworzyć grę 
    i umożliwić innym osobom dołączenie. Jeśli używasz routera, musisz 
    przekierować ten port do swojej stacji roboczej. Poszukaj "Wirtualny serwer" 
    lub "Przekierowanie portów" w menu routera. Jeśli używasz osobistego zapory 
    na swojej stacji roboczej, port TCP 3665 również musi być tam dozwolony. 
    Ta metoda działa w Internecie i w sieci LAN. W trybie LAN używane są porty 
    3666 i 3667 (UDP) do wyszukiwania gier.

    Nie jest konieczne posiadanie mapy gry na każdym komputerze. Zostanie ona 
    automatycznie przesłana z hosta do każdego gracza.

    Kolorowy symbol ślimaka w prawym górnym rogu ekranu wskazuje na 
    złe połączenie z graczem o tym samym kolorze.

    Gra zostanie zatrzymana, gdy host opuści i nie można jej kontynuować.

    Aby wstrzymać grę, naciśnij "P" (tylko host) i ponownie naciśnij "P", 
    aby wznowić. 
    Aby porozmawiać z innymi graczami, naciśnij "Enter".

  3. Powtórki

    Powtórki rejestrują każde działanie w grze. Możesz je oglądać, wybierając 
    "Gra dla jednego gracza" - "Odtwórz powtórkę".

    Klawisze "+" i "-" zwiększą lub zmniejszą prędkość odtwarzania. 
    "J" pozwoli ci przejść do określonej klatki gry.

    Wszystkie powtórki można znaleźć w podfolderze "REPLAYS" w katalogu 
    ustawień gry.

  4. Zapisywanie

    Zapisywanie gry działa tak samo jak w oryginalnej grze. Działa również 
    w dowolnym miejscu powtórki. Aby załadować zapis gry wieloosobowej, 
    wybierz "Załaduj grę" w menu mapy. Dla trybu dla jednego gracza znajduje się 
    przycisk w menu dla jednego gracza. Wystarczy, aby tylko jeden gracz miał 
    plik zapisu gry.

  5. Opcje

    Opcje w głównym menu powinny być jasne i zrozumiałe.

  D. Awarie i błędy

  Mogą nadal występować awarie, asynchroniczności, błędy zapisu i inne błędy 
  w grze. Obecnie bardzo ciężko nad tym pracujemy.

  Możemy lepiej odtworzyć błędy, jeśli dostępna jest powtórka. 
  Możesz nam pomóc, wysyłając swoje powtórki (podfolder "REPLAYS" w folderze 
  ustawień) z opisem błędu. Upewnij się, że używasz najnowszej wersji nightly.

  Jeśli wystąpi błąd asynchroniczny, znajdziesz dodatkowe logi w 
  folderze "LOGS" w folderze ustawień. Wyślij nam logi KAŻDEGO gracza 
  i wszystkie powtórki. Ważne jest, aby podać, której wersji RTTR używałeś. 
  Na przykład: "20170630-49c9bb8 (nightly) lub 0.8.2".
  Upewnij się również, że nie spowodowałeś asynchroniczności celowo poprzez 
  oszukiwanie lub używanie różnych wersji.

  Jeśli znajdziesz błędy, zgłoś je na:

      https://github.com/Return-To-The-Roots/s25client

  Korzystając z Githuba, możemy uporządkować raporty o błędach. 
  Ułatwia to również sprawdzenie, czy twój błąd został już naprawiony. 
  Pozwala również na dalszą komunikację między tobą a nami, 
  np. gdy potrzebujemy od ciebie więcej informacji.

  Alternatywnie możesz zamieścić błąd na forum lub odwiedzić nas 
  na Discordzie: https://discord.gg/kyTQsSx Możesz również dołączyć 
  do kanału IRC i Discorda, odwiedzając naszą stronę główną.

  Dzięki!

  Settlers Freaks
  7 lipca 2017

--------------------------------------------------------------------------------

E. Podsumowanie: Aktualizacje i dziennik zmian

  * **0.9.4 - 06.01.2022**
  ------------------------------------------------------------------------------
  - Różne poprawki błędów prowadzących do niemożliwości wczytania zapisów gry 
    i awarii.
  - Naprawiono problemy z rysowaniem związane z wysokim terenem.
  - Naciśnięcie ESC nie powoduje już odrzucenia oczekujących zmian 
    w oknach ustawień.
  - Naprawiono okno akcji, które nie dało się zamknąć.
  - Po uruchomieniu gry ponownie otwierane są okna otwarte w poprzedniej sesji 
    i przywracane są ich pozycje.
  - Naprawiono wadliwą obsługę wersji (problemy wizualne i niemożność dołączenia 
    do innych graczy).

  * **0.9.1 - 24.07.2021**
  ------------------------------------------------------------------------------
  - Tryb pełnoekranowy na wszystkich sterownikach i systemach operacyjnych.
  - Generator losowych map.
  - Wsparcie znaków specjalnych w nazwie użytkownika.
  - Naprawiono niektóre błędy, awarie i problemy z asynchronicznością.
  - Dołączony edytor map.
  - Ulepszono wydajność.

  * **0.8.2 - 22.08.2017**
  ------------------------------------------------------------------------------
  - Wiele poprawek asynchroniczności.
  - Wprowadzono kodowanie UTF8 dla obsługi większej liczby języków.
  - Dołączono wiele dodatków.
  - Obsługa wszystkich typów terenu S2.
  - Funkcja przybliżenia.
  - Skryptowanie Lua.
  - Lobby sieciowe (LAN).
  - Poprawa jakości kodu.

  * **0.8.1**
  ------------------------------------------------------------------------------
  - Poprawki błędów.
  - Ulepszenia sztucznej inteligencji.
  - Pełna funkcjonalność żeglugi.

  * **0.8.0**
  ------------------------------------------------------------------------------
  - Znacznie ulepszona sztuczna inteligencja gracza.
  - Naprawiono wiele błędów.
  - Poprawa szybkości działania.
  - Okna obserwacyjne.

  * **0.7.2 - 17.01.2011**
  ------------------------------------------------------------------------------
  - Krytyczne poprawki błędów.

  * **0.7 - Siódma wersja - 24.12.2010**
  ------------------------------------------------------------------------------
  - OpenSource!
  - Tłumaczenie: Holenderskie
  - Tłumaczenie: Rosyjskie (brakuje czcionki)
  - Tłumaczenie: Czeskie
  - Tłumaczenie: Estońskie
  - Tłumaczenie: Włoskie
  - Tłumaczenie: Norweskie
  - Tłumaczenie: Polskie
  - Tłumaczenie: Słoweńskie
  - Tłumaczenie: Słowackie
  - Statystyki
  - Poczta
  - Dyplomacja - niedokończona
  - Pierwsza sztuczna inteligencja (jh)
  - Żegluga (jeszcze niedokończona)
  - Menu dodatków

  * **0.6 - Szósta wersja - 25.01.2009**
  ------------------------------------------------------------------------------
  - Naprawiono wiele błędów.
  - Mgła wojny (z opcją widoku drużynowego).
  - Dodano wieżę obserwacyjną.
  - Minimapa.
  - Minimapa w menu gry hosta.
  - Planer.
  - Balans gry.
  - Dodano animacje pomocników.
  - Wsparcie dla wielu języków.
  - Tłumaczenie: Hiszpańskie
  - Tłumaczenie: Węgierskie
  - Tłumaczenie: Szwedzkie
  - Tłumaczenie: Fińskie (niedokończone)
  - Tłumaczenie: Francuskie (niedokończone)
  - Komunikaty zwycięstwa.
  - Klawisze skrótów + plik CzytajTo.
  - Opcja w menu hosta: zakaz rozbiórki.
  - Informacje o budynkach.
  - Dodano kilka animacji budynków.

  * **0.5 - Piąta wersja - 27.01.2008**
  ------------------------------------------------------------------------------
  - Naprawiono wiele błędów.
  - Drogi dla osłów, hodowla osłów.
  - Drogi wodne z łodziami i stocznią (stocznia buduje tylko łodzie).
  - Droga górska.
  - Katapulty.
  - Zmienione zachowanie żołnierzy (kolejka).
  - Podpalenie składu powoduje ucieczkę wszystkich ludzi.
  - Log asynchroniczny.
  - Zmieniono niektóre okna akcji i podpowiedzi.
  - Włączanie/wyłączanie dźwięku w grze.

  * **0.4 - Czwarta wersja - 09.10.2007**
  ------------------------------------------------------------------------------
  - Zapisywanie i wczytywanie gier, automatyczne zapisywanie.
  - Naprawiono bardzo poważne błędy.

  * **0.3 - Trzecia wersja - 12.09.2007**
  ------------------------------------------------------------------------------
  - Naprawiono krytyczne błędy powodujące awarię gry.
  - Osadnicy ustawiają się w kolejce, gdy miejsce przed nimi jest zajęte.
  - Plik konfiguracyjny znajduje się odtąd w ~/.s25rttr (Linux).
  - Nowy format plików konfiguracyjnych (GER-File).
  - System budowania oparty na CMake (Linux).
  - Bot CIA dla kanału IRC.
  - Lobby.
  - Przygotowania do zapisywania i wczytywania gry.

  * **0.2 - Druga wersja - 15.07.2007**
------------------------------------------------------------------------------
  - Naprawiono wiele błędów.
  - Nowe rozdzielczości ekranu.
  - Możliwość wyrzucania asynchronicznych graczy.
  - Okno inwentarza.
  - Funkcja "Wyjmij/zatrzymaj magazynowanie" działa poprawnie.
  - Przycisk "Gotowy" w menu hosta.
  - Działa rozdzielanie towarów.
  - Dodano obiekty dekoracyjne (ruiny, ...).
  - Możliwość przejścia do każdego domu działa poprawnie.
  - Niektóre obiekty dekoracyjne są niszczone podczas układania drogi.
  - Widoczny status domów (C, S).
  - Potwierdzenie przed rozbiórką.
  - Okno drogi zamyka się po kliknięciu w innym miejscu.

  * 0.1 - Pierwsze Wydanie - 01.07.2007 *
  ------------------------------------------------------------------------------
  - Wszystko! ;-)

--------------------------------------------------------------------------------

F. Licencje

  1. S2.5 RTTR

                        GNU GENERAL PUBLIC LICENSE
                         Version 2, June 1991

   Copyright (C) 1989, 1991 Free Software Foundation, Inc.,
   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
   Everyone is permitted to copy and distribute verbatim copies
   of this license document, but changing it is not allowed.

                              Preamble

    The licenses for most software are designed to take away your
  freedom to share and change it.  By contrast, the GNU General Public
  License is intended to guarantee your freedom to share and change free
  software--to make sure the software is free for all its users.  This
  General Public License applies to most of the Free Software
  Foundation's software and to any other program whose authors commit to
  using it.  (Some other Free Software Foundation software is covered by
  the GNU Lesser General Public License instead.)  You can apply it to
  your programs, too.

    When we speak of free software, we are referring to freedom, not
  price.  Our General Public Licenses are designed to make sure that you
  have the freedom to distribute copies of free software (and charge for
  this service if you wish), that you receive source code or can get it
  if you want it, that you can change the software or use pieces of it
  in new free programs; and that you know you can do these things.

    To protect your rights, we need to make restrictions that forbid
  anyone to deny you these rights or to ask you to surrender the rights.
  These restrictions translate to certain responsibilities for you if you
  distribute copies of the software, or if you modify it.

    For example, if you distribute copies of such a program, whether
  gratis or for a fee, you must give the recipients all the rights that
  you have.  You must make sure that they, too, receive or can get the
  source code.  And you must show them these terms so they know their
  rights.

    We protect your rights with two steps: (1) copyright the software, and
  (2) offer you this license which gives you legal permission to copy,
  distribute and/or modify the software.

    Also, for each author's protection and ours, we want to make certain
  that everyone understands that there is no warranty for this free
  software.  If the software is modified by someone else and passed on, we
  want its recipients to know that what they have is not the original, so
  that any problems introduced by others will not reflect on the original
  authors' reputations.

    Finally, any free program is threatened constantly by software
  patents.  We wish to avoid the danger that redistributors of a free
  program will individually obtain patent licenses, in effect making the
  program proprietary.  To prevent this, we have made it clear that any
  patent must be licensed for everyone's free use or not licensed at all.

    The precise terms and conditions for copying, distribution and
  modification follow.

                      GNU GENERAL PUBLIC LICENSE
     TERMS AND CONDITIONS FOR COPYING, DISTRIBUTION AND MODIFICATION

    0. This License applies to any program or other work which contains
  a notice placed by the copyright holder saying it may be distributed
  under the terms of this General Public License.  The "Program", below,
  refers to any such program or work, and a "work based on the Program"
  means either the Program or any derivative work under copyright law:
  that is to say, a work containing the Program or a portion of it,
  either verbatim or with modifications and/or translated into another
  language.  (Hereinafter, translation is included without limitation in
  the term "modification".)  Each licensee is addressed as "you".

  Activities other than copying, distribution and modification are not
  covered by this License; they are outside its scope.  The act of
  running the Program is not restricted, and the output from the Program
  is covered only if its contents constitute a work based on the
  Program (independent of having been made by running the Program).
  Whether that is true depends on what the Program does.

    1. You may copy and distribute verbatim copies of the Program's
  source code as you receive it, in any medium, provided that you
  conspicuously and appropriately publish on each copy an appropriate
  copyright notice and disclaimer of warranty; keep intact all the
  notices that refer to this License and to the absence of any warranty;
  and give any other recipients of the Program a copy of this License
  along with the Program.

  You may charge a fee for the physical act of transferring a copy, and
  you may at your option offer warranty protection in exchange for a fee.

    2. You may modify your copy or copies of the Program or any portion
  of it, thus forming a work based on the Program, and copy and
  distribute such modifications or work under the terms of Section 1
  above, provided that you also meet all of these conditions:

      a) You must cause the modified files to carry prominent notices
      stating that you changed the files and the date of any change.

      b) You must cause any work that you distribute or publish, that in
      whole or in part contains or is derived from the Program or any
      part thereof, to be licensed as a whole at no charge to all third
      parties under the terms of this License.

      c) If the modified program normally reads commands interactively
      when run, you must cause it, when started running for such
      interactive use in the most ordinary way, to print or display an
      announcement including an appropriate copyright notice and a
      notice that there is no warranty (or else, saying that you provide
      a warranty) and that users may redistribute the program under
      these conditions, and telling the user how to view a copy of this
      License.  (Exception: if the Program itself is interactive but
      does not normally print such an announcement, your work based on
      the Program is not required to print an announcement.)

  These requirements apply to the modified work as a whole.  If
  identifiable sections of that work are not derived from the Program,
  and can be reasonably considered independent and separate works in
  themselves, then this License, and its terms, do not apply to those
  sections when you distribute them as separate works.  But when you
  distribute the same sections as part of a whole which is a work based
  on the Program, the distribution of the whole must be on the terms of
  this License, whose permissions for other licensees extend to the
  entire whole, and thus to each and every part regardless of who wrote it.

  Thus, it is not the intent of this section to claim rights or contest
  your rights to work written entirely by you; rather, the intent is to
  exercise the right to control the distribution of derivative or
  collective works based on the Program.

  In addition, mere aggregation of another work not based on the Program
  with the Program (or with a work based on the Program) on a volume of
  a storage or distribution medium does not bring the other work under
  the scope of this License.

    3. You may copy and distribute the Program (or a work based on it,
  under Section 2) in object code or executable form under the terms of
  Sections 1 and 2 above provided that you also do one of the following:

      a) Accompany it with the complete corresponding machine-readable
      source code, which must be distributed under the terms of Sections
      1 and 2 above on a medium customarily used for software interchange; or,

      b) Accompany it with a written offer, valid for at least three
      years, to give any third party, for a charge no more than your
      cost of physically performing source distribution, a complete
      machine-readable copy of the corresponding source code, to be
      distributed under the terms of Sections 1 and 2 above on a medium
      customarily used for software interchange; or,

      c) Accompany it with the information you received as to the offer
      to distribute corresponding source code.  (This alternative is
      allowed only for noncommercial distribution and only if you
      received the program in object code or executable form with such
      an offer, in accord with Subsection b above.)

  The source code for a work means the preferred form of the work for
  making modifications to it.  For an executable work, complete source
  code means all the source code for all modules it contains, plus any
  associated interface definition files, plus the scripts used to
  control compilation and installation of the executable.  However, as a
  special exception, the source code distributed need not include
  anything that is normally distributed (in either source or binary
  form) with the major components (compiler, kernel, and so on) of the
  operating system on which the executable runs, unless that component
  itself accompanies the executable.

  If distribution of executable or object code is made by offering
  access to copy from a designated place, then offering equivalent
  access to copy the source code from the same place counts as
  distribution of the source code, even though third parties are not
  compelled to copy the source along with the object code.

    4. You may not copy, modify, sublicense, or distribute the Program
  except as expressly provided under this License.  Any attempt
  otherwise to copy, modify, sublicense or distribute the Program is
  void, and will automatically terminate your rights under this License.
  However, parties who have received copies, or rights, from you under
  this License will not have their licenses terminated so long as such
  parties remain in full compliance.

    5. You are not required to accept this License, since you have not
  signed it.  However, nothing else grants you permission to modify or
  distribute the Program or its derivative works.  These actions are
  prohibited by law if you do not accept this License.  Therefore, by
  modifying or distributing the Program (or any work based on the
  Program), you indicate your acceptance of this License to do so, and
  all its terms and conditions for copying, distributing or modifying
  the Program or works based on it.

    6. Each time you redistribute the Program (or any work based on the
  Program), the recipient automatically receives a license from the
  original licensor to copy, distribute or modify the Program subject to
  these terms and conditions.  You may not impose any further
  restrictions on the recipients' exercise of the rights granted herein.
  You are not responsible for enforcing compliance by third parties to
  this License.

    7. If, as a consequence of a court judgment or allegation of patent
  infringement or for any other reason (not limited to patent issues),
  conditions are imposed on you (whether by court order, agreement or
  otherwise) that contradict the conditions of this License, they do not
  excuse you from the conditions of this License.  If you cannot
  distribute so as to satisfy simultaneously your obligations under this
  License and any other pertinent obligations, then as a consequence you
  may not distribute the Program at all.  For example, if a patent
  license would not permit royalty-free redistribution of the Program by
  all those who receive copies directly or indirectly through you, then
  the only way you could satisfy both it and this License would be to
  refrain entirely from distribution of the Program.

  If any portion of this section is held invalid or unenforceable under
  any particular circumstance, the balance of the section is intended to
  apply and the section as a whole is intended to apply in other
  circumstances.

  It is not the purpose of this section to induce you to infringe any
  patents or other property right claims or to contest validity of any
  such claims; this section has the sole purpose of protecting the
  integrity of the free software distribution system, which is
  implemented by public license practices.  Many people have made
  generous contributions to the wide range of software distributed
  through that system in reliance on consistent application of that
  system; it is up to the author/donor to decide if he or she is willing
  to distribute software through any other system and a licensee cannot
  impose that choice.

  This section is intended to make thoroughly clear what is believed to
  be a consequence of the rest of this License.

    8. If the distribution and/or use of the Program is restricted in
  certain countries either by patents or by copyrighted interfaces, the
  original copyright holder who places the Program under this License
  may add an explicit geographical distribution limitation excluding
  those countries, so that distribution is permitted only in or among
  countries not thus excluded.  In such case, this License incorporates
  the limitation as if written in the body of this License.

    9. The Free Software Foundation may publish revised and/or new versions
  of the General Public License from time to time.  Such new versions will
  be similar in spirit to the present version, but may differ in detail to
  address new problems or concerns.

  Each version is given a distinguishing version number.  If the Program
  specifies a version number of this License which applies to it and "any
  later version", you have the option of following the terms and conditions
  either of that version or of any later version published by the Free
  Software Foundation.  If the Program does not specify a version number of
  this License, you may choose any version ever published by the Free Software
  Foundation.

    10. If you wish to incorporate parts of the Program into other free
  programs whose distribution conditions are different, write to the author
  to ask for permission.  For software which is copyrighted by the Free
  Software Foundation, write to the Free Software Foundation; we sometimes
  make exceptions for this.  Our decision will be guided by the two goals
  of preserving the free status of all derivatives of our free software and
  of promoting the sharing and reuse of software generally.

                              NO WARRANTY

    11. BECAUSE THE PROGRAM IS LICENSED FREE OF CHARGE, THERE IS NO WARRANTY
  FOR THE PROGRAM, TO THE EXTENT PERMITTED BY APPLICABLE LAW.  EXCEPT WHEN
  OTHERWISE STATED IN WRITING THE COPYRIGHT HOLDERS AND/OR OTHER PARTIES
  PROVIDE THE PROGRAM "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER EXPRESSED
  OR IMPLIED, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
  MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE.  THE ENTIRE RISK AS
  TO THE QUALITY AND PERFORMANCE OF THE PROGRAM IS WITH YOU.  SHOULD THE
  PROGRAM PROVE DEFECTIVE, YOU ASSUME THE COST OF ALL NECESSARY SERVICING,
  REPAIR OR CORRECTION.

    12. IN NO EVENT UNLESS REQUIRED BY APPLICABLE LAW OR AGREED TO IN WRITING
  WILL ANY COPYRIGHT HOLDER, OR ANY OTHER PARTY WHO MAY MODIFY AND/OR
  REDISTRIBUTE THE PROGRAM AS PERMITTED ABOVE, BE LIABLE TO YOU FOR DAMAGES,
  INCLUDING ANY GENERAL, SPECIAL, INCIDENTAL OR CONSEQUENTIAL DAMAGES ARISING
  OUT OF THE USE OR INABILITY TO USE THE PROGRAM (INCLUDING BUT NOT LIMITED
  TO LOSS OF DATA OR DATA BEING RENDERED INACCURATE OR LOSSES SUSTAINED BY
  YOU OR THIRD PARTIES OR A FAILURE OF THE PROGRAM TO OPERATE WITH ANY OTHER
  PROGRAMS), EVEN IF SUCH HOLDER OR OTHER PARTY HAS BEEN ADVISED OF THE
  POSSIBILITY OF SUCH DAMAGES.

                       END OF TERMS AND CONDITIONS

              How to Apply These Terms to Your New Programs

    If you develop a new program, and you want it to be of the greatest
  possible use to the public, the best way to achieve this is to make it
  free software which everyone can redistribute and change under these terms.

    To do so, attach the following notices to the program.  It is safest
  to attach them to the start of each source file to most effectively
  convey the exclusion of warranty; and each file should have at least
  the "copyright" line and a pointer to where the full notice is found.

      <one line to give the program's name and a brief idea of what it does.>
      Copyright (C) <year>  <name of author>

      This program is free software; you can redistribute it and/or modify
      it under the terms of the GNU General Public License as published by
      the Free Software Foundation; either version 2 of the License, or
      (at your option) any later version.

      This program is distributed in the hope that it will be useful,
      but WITHOUT ANY WARRANTY; without even the implied warranty of
      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
      GNU General Public License for more details.

      You should have received a copy of the GNU General Public License along
      with this program; if not, write to the Free Software Foundation, Inc.,
      51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

  Also add information on how to contact you by electronic and paper mail.

  If the program is interactive, make it output a short notice like this
  when it starts in an interactive mode:

      Gnomovision version 69, Copyright (C) year name of author
      Gnomovision comes with ABSOLUTELY NO WARRANTY; for details type `show w'.
      This is free software, and you are welcome to redistribute it
      under certain conditions; type `show c' for details.

  The hypothetical commands `show w' and `show c' should show the appropriate
  parts of the General Public License.  Of course, the commands you use may
  be called something other than `show w' and `show c'; they could even be
  mouse-clicks or menu items--whatever suits your program.

  You should also get your employer (if you work as a programmer) or your
  school, if any, to sign a "copyright disclaimer" for the program, if
  necessary.  Here is a sample; alter the names:

    Yoyodyne, Inc., hereby disclaims all copyright interest in the program
    `Gnomovision' (which makes passes at compilers) written by James Hacker.

    <signature of Ty Coon>, 1 April 1989
    Ty Coon, President of Vice

  This General Public License does not permit incorporating your program into
  proprietary programs.  If your program is a subroutine library, you may
  consider it more useful to permit linking proprietary applications with the
  library.  If this is what you want to do, use the GNU Lesser General
  Public License instead of this License.


  2. pybind11

  Copyright (c) 2016 Wenzel Jakob <wenzel.jakob@epfl.ch>, All rights reserved.

  Redistribution and use in source and binary forms, with or without
  modification, are permitted provided that the following conditions are met:

  1. Redistributions of source code must retain the above copyright notice, this
     list of conditions and the following disclaimer.

  2. Redistributions in binary form must reproduce the above copyright notice,
     this list of conditions and the following disclaimer in the documentation
     and/or other materials provided with the distribution.

  3. Neither the name of the copyright holder nor the names of its contributors
     may be used to endorse or promote products derived from this software
     without specific prior written permission.

  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
  ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
  WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
  DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
  FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
  DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
  SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
  CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
  OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
  OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

  Please also refer to the file .github/CONTRIBUTING.md, which clarifies licensing of
  external contributions to this project including patches, pull requests, etc.

--------------------------------------------------------------------------------
https://www.siedler25.org                Copyright (C) 2005-2025 Settlers Freaks
--------------------------------------------------------------------------------
