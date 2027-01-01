# Was diesen Fork ausmacht

Dieses Dokument ist für Menschen und KI-Agenten, die auf einer beliebigen Maschine
an diesem Fork weiterarbeiten oder ihn auf einen neuen Upstream-Stand rebasen.
Es beschreibt **Struktur und Intent** — die Detailhistorie steht in den Commits
(`git log upstream/2.6..eta-notes`).

Feature-Spezifikation: [KONZEPT.md](KONZEPT.md). §-Verweise hier und in
Commit-Messages („§7", „§10") meinen dessen Abschnitte.

## 1. Überblick

**ETA Notes** = frei platzierbare, an Timecodes gebundene Text-Notizen pro Track,
angezeigt auf der Waveform. Bei stehendem Deck an ihrem Timecode (§6, dort auch
Anlegen/Editieren/Verschieben per Maus), bei laufendem Deck als gestapelte
Vorausschau am Playhead mit Takt-Countdown und Kontrastfarb-Füllindikator (§7 —
das Kernfeature). Notes können einen anderen Track referenzieren und erscheinen
dann nur, wenn dieser auf einem anderen Deck liegt, in dessen Deck-Farbschema (§8).

Stand 2026-07-05: Konzept-Kernumfang **komplett umgesetzt** (§6–§10 inkl.
Settings-Seite §9, Inter-Deck-Anzeige §8, mehrzeilige Notes mit Inline-Markdown).
Offen: QML-Waveform-Pfad (Abschnitt 9 unten) und Rebase auf 2.6.0 stable.

## 2. Repo-Topologie

| Remote | URL | Zweck |
|---|---|---|
| `origin` | `RaikCC/mixxx` (public) | Arbeits-Remote: Backup-Push, CI, Releases |
| `upstream` | `mixxxdj/mixxx` | nur `fetch` — Basis für Rebase |

- `RaikCC/mixxx` ist ein **eigenständiges Repo, kein GitHub-Fork** (Forks
  öffentlicher Repos wären zwangsläufig public gewesen, als das Repo noch privat
  war; es taucht daher nicht in Upstreams Fork-Liste auf). Default-Branch dort:
  `eta-notes`.
- Branch **`eta-notes`**, abgezweigt von Upstream-`2.6` (Merge-Base `002e0e9a4a`).
  Raik nutzt 2.6 wegen der **Stems-Unterstützung**.
- Sichern: `git push origin <branch>`. Löst **nichts** aus — `develop.yml` ist im
  Repo auf `disabled_manually` gestellt (`gh workflow list -R RaikCC/mixxx --all`).
  CI-Läufe müssen seitdem von Hand angestoßen werden, siehe Abschnitt 7.
- Diese Namen gelten für Raiks Linux-Checkout (`~/mixxx-drag-crash/mixxx-src`).
  Ein älterer Checkout auf der Windows-/WSL-Maschine benutzt sie **vertauscht**
  (`origin` = Upstream, `mirror` = RaikCC). Im Zweifel `git remote -v` fragen,
  bevor man pusht oder rebast — sonst zeigt `origin/2.6` ins Leere.

## 3. Fork-Änderungen nach Bereich

### Neue Dateien (rebasen konfliktfrei)

| Bereich | Dateien |
|---|---|
| Datenmodell | `src/track/note.{h,cpp}` (`Note`/`NotePointer`, Vorbild `Cue`) |
| Persistenz | `src/library/dao/notesdao.{h,cpp}` (Vorbild `CueDAO`) |
| Rendering | `src/waveform/renderers/allshader/waveformrendernotes.{h,cpp}` |
| Farbmodell | `src/waveform/etanotecolors.h` (Schemata, Defaults, Helfer) |
| Editing | `src/widget/wnotemenupopup.{h,cpp}` (Popup-Editor, Vorbild `WCueMenuPopup`) |
| Settings-UI | `src/preferences/dialog/dlgprefetanotes.{h,cpp}` (programmatisch, kein `.ui`) |
| Icon | `res/images/preferences/{dark,light}/ic_preferences_etanotes.svg` |
| CI | `.github/workflows/deb-only.yml` |
| Doku | `CLAUDE.md`, `fork-docs/` |

### Modifizierte Upstream-Dateien (= Konflikt-Hotspots beim Rebase)

| Datei | Was der Fork dort tut |
|---|---|
| `res/schema.xml` | Migration **v40**: Tabelle `track_notes` (`min_compatible="3"`) |
| `src/database/mixxxdb.cpp` | `kRequiredSchemaVersion` 39 → 40 |
| `src/track/track.{h,cpp}` | `getNotes()`/`setNotes()`/`notesUpdated()` exakt nach dem Cue-Muster; zusätzlich `setReplayGainOffset()`/`getPlaybackReplayGain()` (s. ReplayGain-Abschnitt unten) |
| `src/library/basetracktablemodel.cpp`, `basesqltablemodel.cpp`, `basetrackcache.cpp`, `mixxxlibraryfeature.cpp`, `src/widget/wtracktableview.{h,cpp}` | Spalte „ReplayGain" zeigt und bearbeitet die Abweichung nach Gehör (s. ReplayGain-Abschnitt unten) |
| `src/library/dao/trackdao.{h,cpp}` | ctor nimmt `NotesDAO&`; Load/Save der Notes an beiden Save-Pfaden |
| `src/library/trackcollection.{h,cpp}` | besitzt `NotesDAO`, `initialize()`, Purge-Hook |
| `src/library/scanner/libraryscanner.cpp` | **eigene** DAO-Instanzen — eigener `NotesDAO`, inkl. `initialize()` |
| `src/waveform/widgets/allshader/waveformwidget.cpp` | Renderer eingehängt (zwischen Beat und Mark); ruft `update()` aus `paintGL()` |
| `src/waveform/renderers/allshader/digitsrenderer.{h,cpp}` | erweitert: `measure()`, `updateClipped()` (Glyph-genaues Clipping), parametrisiertes `updateTexture()` (Farbe/Outline/Font; Defaults = alter Look, `waveformrendermark` unberührt) |
| `src/waveform/waveformwidgetfactory.{h,cpp}` | alle ETA-Settings (Member + Getter/Setter, Config-Gruppe `[EtaNotes]`); **zusätzlich** in `getSurfaceFormat()` `format.setSamples(4)` — 4x MSAA gegen Waveform-Kanten-Flimmern (Standalone-Fix, s.u.) |
| `src/widget/wwaveformviewer.{h,cpp}` | Maus-Gesten (Doppelklick anlegen, Rechtsklick Menü, Klick/Drag auf Label), Pixel→Sample-Mapping, ctor-Param `PlayerManager*` |
| `src/skin/legacy/legacyskinparser.cpp` | reicht `PlayerManager*` an `WWaveformViewer` durch |
| `src/preferences/dialog/dlgpreferences.cpp` | ETA-Notes-Seite als letzte Pref-Seite (nach „Modplug Decoder") |
| `res/mixxx.qrc` | Icon registriert (Pref-Icons kommen aus Qt-Resources, nicht Dateisystem) |
| `CMakeLists.txt` | neue `.cpp`s im `mixxx-lib`-Block; **WSL-Guard** deaktiviert (dev-only, s.u.) |
| `.github/workflows/build.yml` | `StemControlTest` auf beiden Windows-Matrix-Einträgen ausgeschlossen (ALAC-Stem-Load-Timeout → SegFault). Ursache seit 2026-12-28 behoben, siehe Abschnitt 6; der Ausschluss könnte also weg, auf Windows aber noch nicht geprüft |
| `src/widget/wlibrarysidebar.cpp` | ctor: `setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff)` — bricht eine Endlos-Relayout-Schleife (Standalone-Fix, s.u.) |

### Standalone-Fixes (nicht Teil des ETA-Notes-Features)

Fixes für **latente Upstream-Bugs**, unabhängig vom Feature — je ein isoliertes
Commit, saubere Kandidaten für einen Upstream-PR. Nicht in `upstream/main` oder
`upstream/2.6` enthalten (Relayout/MSAA geprüft 2026-07-05, RB-Pool geprüft
2026-07-26), lösen sich also beim 2.6.0-Rebase **nicht** von selbst — nach dem
Rebase erneut anwenden (trivialer Cherry-Pick).

| Fix | Datei | Kern | Warum |
|---|---|---|---|
| Relayout-Hang | `src/widget/wlibrarysidebar.cpp` | H-Scrollbar der Sidebar deaktiviert | `QHeaderView::ResizeToContents` macht die Spaltenbreite von den sichtbaren Zeilen abhängig; Ein-/Ausblenden der H-Scrollbar ändert die Viewporthöhe → sichtbare Zeilen → Breite → Scrollbar-Bedarf. Bei bestimmten Größen endlose `setVisible ⇄ postEvent(LayoutRequest)`-Schleife (100 % CPU, Freeze/SIGABRT). Alle drei bekannten Trigger (Waveform-Grip-Drag, degeneriertes `stackedWaveforms_splitSize` beim Start, Panel-Toggle zur Laufzeit) münden hier. Live im hängenden Prozess per gdb bewiesen. |
| Waveform-Flimmern | `src/waveform/waveformwidgetfactory.cpp` | 4x MSAA auf der Waveform-GL-Fläche (`getSurfaceFormat`) | Ohne Multisampling haben die 1–2 px schmalen, hart-kantigen Waveform-Zacken keine partielle Pixel-Deckung; beim Sub-Pixel-Scrollen kippen sie zwischen 1- und 2-Pixel-Deckung → sichtbares Kanten-Flimmern (unabhängig vom PLL-VSync-Timing). Der allshader-Renderer zeichnet in den Default-Framebuffer des Fensters, MSAA wird beim Swap aufgelöst. Betrifft nur den Legacy-Skin-Pfad; der QML-UI-Pfad hat separat MSAA (Issue #12536). |
| RB-Pool seriell | `src/engine/bufferscalers/rubberbandworkerpool.cpp` | `reserveThread()`-Schleife im ctor entfernt | `QThreadPool` zählt Reservierungen zum `activeThreadCount()`; mit `maxThreadCount()` Reservierungen gelingt pro Buffer genau **ein** `tryStart()` (Recycling des wartenden Threads), alle weiteren Stretch-Tasks laufen still seriell im RT-Engine-Thread. Stem-Deck: 1 Task im Worker + 3 inline statt 3+1 parallel. Gegen die Qt-6.10-Quelle (`areAllThreadsActive()`) verifiziert. |
| Keylock-Worker ohne RT-Prio | `src/engine/bufferscalers/rubberbandtask.cpp`, `rubberbandworkerpool.{h,cpp}` | Pool-Threads heißen `RBWorker` und heben sich beim ersten Task auf SCHED_FIFO 78 (unter dem Audio-Callback, geclampt auf `RLIMIT_RTPRIO`) | `QThread::HighPriority` ist auf Linux unter SCHED_OTHER wirkungslos → der RT-Callback wartet in `RubberBandWrapper::process()` an der Semaphore auf verdrängbare Worker = Prioritätsinversion = sporadische Skips, v. a. bei Stems + Keylock (R3 läuft bei Keylock **immer**, auch bei 0.00 %). Engine-Thread (Inline-Tasks) wird per objectName-Guard nicht angefasst. Live-Diagnose 2026-07-26 auf dem G9: Mixxx-Node `ERR=3`, genau ein Pool-Worker als `TS` neben `data-loop.0` `FF 83`. |
| Stretcher-Priming im Callback | `src/engine/bufferscalers/enginebufferscale.h`, `enginebufferscalerubberband.{h,cpp}`, `src/engine/enginebuffer.cpp` | `clearAsync()`: beim Deck-Stopp läuft Reset+Start-Padding des R3-Stretchers (~10 ms bei Stems) auf einem `QThreadPool::globalInstance()`-Worker statt im RT-Callback; Zustandsmaschine `Primed/InFlight` + Semaphore, jeder andere Stretcher-Zugriff synchronisiert via `ensurePrimed()` | Jeder Stopp riss die Callback-Frist (gemessen: `RubberBand::process` bis 11 ms allein fürs Pad); der nächste Start findet den Stretcher fertig vorgewärmt. In-Play-Pfade (Seeks, Richtungswechsel, Scaler-Switch) bleiben synchron und bit-identisch. Achtung Reihenfolge im Stop-Callback: `clearAsync()` erst NACH `setScaleParameters()` (sonst blockiert dessen `ensurePrimed()` sofort auf dem frisch gestarteten Worker). |
| Stem-Renderer rundet NaN | `src/waveform/renderers/allshader/waveformrendererstem.cpp` | `preprocessInner()` bricht ab, wenn `visualIncrementPerPixel == 0` ist (derselbe Guard wie in `waveformrendererrgb.cpp`) | Beim Paint, den ein Resize vor dem ersten Positions-Update auslöst, ist der sichtbare Bereich leer; `qRound(0/0)` bekommt NaN. Im Debug-Build ist das mit Qt 6.10 ein fataler Assert (`qnumeric.h`, `qCheckedFPConversionToInteger`) — reproduzierbar, wenn Mixxx mit einem Stem-Track als Argument startet. Im Release-Build undefiniertes Verhalten ohne sichtbare Folge. Gefunden 2026-12-08 per Coredump. |
| Beenden während des Ladens | `src/engine/enginebuffer.cpp` | `~EngineBuffer()` löscht den `CachingReader` (und beendet damit dessen Thread) **vor** den Controls | Der Thread ruft nach dem Laden direkt `EngineBuffer::slotTrackLoaded()` auf, das alle Controls anspricht. Mixxx stürzte beim Beenden ab, wenn gerade ein Deck lud. **Aus Upstream vorgezogen** (`70d11024cd`, 2026-08-17, nach unserer Basis): entfällt beim nächsten Rebase von selbst. Gefunden 2026-12-28 über den Absturz von `StemControlTest`; `EngineBufferTeardownTest.DestroyWhileLoadingTrack` stellt es nach (vorher 20 von 20 Läufen SEGFAULT). |

### Engine: Parallele Deck-Verarbeitung („Patch B", 2026-07-26)

Fork-Feature über ETA Notes hinaus, Branch-Historie `feat/parallel-decks`.
`EngineMixer::processChannels()` verarbeitet aktive Kanäle **gleichzeitig**
(Pool `DeckWorker`, SCHED_FIFO 80, verfallen nie; ein Kanal läuft im
Callback-Thread selbst; Join vorm Mischen) statt seriell — Callback-Kosten =
Maximum statt Summe der Decks. Gemessen auf dem G9 (2 Stem-Decks, R3):
Dauerbetrieb 17–21 ms → ~9–11 ms, Loop-/Hotcue-Sprung 45–65 ms (= Xrun bei
jedem Sprung) → unter Budget.

- Dateien: `src/engine/enginemixer.{h,cpp}` (ChannelProcessTask, Pool,
  paralleler Zweig), `src/engine/sync/enginesync.h` (`syncDeckExists()`
  public), `rubberbandworkerpool.cpp` (Pool auf 2 gleichzeitige Stem-Decks
  dimensioniert: `2*(n-1)`, gekappt auf Kerne−2).
- **Schalter:** `[App] parallel_decks 0` in `mixxx.cfg` stellt das serielle
  Upstream-Verhalten wieder her (Default: an).
- **Automatisch seriell** bei aktivem Sync-Lock (`syncDeckExists()`-Guard —
  Sync-Code ist nicht nebenläufigkeitsfest; Verarbeitungsreihenfolge
  Leader-zuerst muss dort gelten) und bei nur einem aktiven Kanal.
- **Sync-Anforderungen (2026-12-28):** Seriell läuft auch der Callback, in dem
  eine Sync-Anforderung in der Schlange steht (`isSyncRequestQueued()`). Vorher
  galt für ihn noch „kein Sync-Deck, also parallel", und zwei Deck-Threads
  wählten gleichzeitig den Leader und stellten einander die Tempi. Trifft eine
  Anforderung erst nach dieser Prüfung ein, bleibt sie bis zum nächsten
  Callback liegen (`setSyncRequestsDeferred()`).
- Bekannte Restfälle: Sync drücken ⇒ seriell ⇒ alte Lastsummen (gewollt);
  Cue-Spamming kann vereinzelt grenzwertig sein (Kandidat „A3":
  vorgewärmter Tausch-Stretcher); Stem-Laden auf ein Deck kann einen Burst
  werfen (Stretcher-Neuallokation in `onSignalChanged()` läuft noch im
  Callback — offener Fix-Kandidat).
- **Offene Race, gefunden 2026-12-08 per Coredump (Debug-Build):** Zwei
  Stem-Decks, die beim Start gleichzeitig geladen werden, laufen parallel
  durch `EngineDeck::processStem()` in dieselbe `EngineEffectChain`. Deren
  `ChannelHandleMap` wächst beim ersten Zugriff eines Kanals
  (`maybeExpand()` → `QVarLengthArray::resize`), und das ist nicht für zwei
  Threads gemacht: fataler Assert `data()` in `qvarlengtharray.h`. Im
  Release-Build ohne Assert, dort schreiben dann zwei Threads ungeschützt in
  dieselbe Liste. Trat in einem von vier Starts der Test-Instanz auf. Nicht
  behoben; naheliegend wäre, die Maps beim Registrieren der Kanäle auf volle
  Größe zu bringen statt im Callback.
- **Verdacht aus derselben Ursache, nur aus dem Code gelesen (2026-12-08):**
  Jede `EngineEffectChain` hat einen einzigen Satz Zwischenpuffer
  (`m_buffer1`, `m_buffer2`, `m_effectsDelay`). Ist dieselbe Effekt-Unit auf
  einem Stem von Deck 1 und einem Stem von Deck 2 aktiv, schreiben beide
  Deck-Threads gleichzeitig hinein — zu erwarten wären Knackser oder
  Übersprechen. Nicht gehört, nicht gemessen; Raik stellt es bewusst zurück.
  Diagnose: `parallel_decks 0`. Besprochener Fix: Stem-Effekte pro Deck
  nacheinander rechnen, das Stretching parallel lassen.

### Engine: Kohärentes Stem-Stretching (2026-08-11)

Fork-Feature über ETA Notes hinaus, Branch-Historie `feat/coherent-stem-keylock`.
Stem-Decks werden von **einer** RubberBand-Instanz über alle 8 Kanäle gestretcht
(mit `OptionChannelsTogether`, auch für R2 erzwungen) statt vom Upstream-Split in
4 unabhängige Stereo-Instanzen.

- **Warum:** Die 4 getrennten Instanzen treffen bei **Ratio-Änderungen**
  (Keylock-Pitch-Bend) eigene, inhaltsabhängige Transienten-/Phasen-
  Entscheidungen → die Stems driften Millisekunden gegeneinander → Kammfilter
  in der Summe. In Mixxx-Aufnahme gemessen (gleicher Loop, ohne/mit Bend):
  **−2,5…−3,2 dB @ 1–8 kHz** („dumpf"). Gegen librubberband-C-API reproduziert
  (blockweise `setTimeRatio`, realtime, R3): eine kohärente 8-Kanal-Instanz
  halbiert den Präsenzverlust auf das Niveau einer vorgemischten Stereo-Datei.
  Bei konstanter Ratio sind beide Varianten identisch — deshalb fiel es nur
  beim Bend auf. Diagnose-Historie: `~/mixxx-fork-r3-project/project.md`.
- **Wirkung nachgemessen** (2026-08-11, Aufnahmepaare mit identischer Bend-Tiefe
  −2,98 %, per Onset-Autokorrelation verifiziert): Präsenzband **2–4 kHz von
  −3,2 auf −1,5 dB**, 4–8 kHz von −3,0 auf −1,8 dB, 1–2 kHz von −2,5 auf
  −1,4 dB. Der Rest ist der Eigenpreis dynamischen Stretchings (eine normale
  Stereo-Datei zahlt ~1 dB) — ein hörbarer Restunterschied bleibt also
  bauartbedingt.
- **Kosten (gemessen, G9 / i5-12400, `pw-top`):** 1 Stem-Deck 11,3 ms, zwei
  Stem-Decks + Bend 12,2 ms median / 14,3 ms max von 46,4 ms (26 / 31 %),
  ERR 0. Zwei Decks kosten nur ~1 ms mehr als eines — Parallel-Decks zahlt
  das Maximum statt der Summe (seriell wären es ~22 ms). Läuft inline im
  jeweiligen `DeckWorker`; der RB-Pool bleibt für den
  `keylock_multithreading`-Stereo-Split bestehen, läuft bei Stems aber leer
  (keine `RBWorker`-Threads mehr sichtbar).
- **Achtung Latenz: die Kosten skalieren NICHT mit der Puffergröße.** Bei
  1024/44100 bleibt BUSY bei ~12 ms (identischer Absolutwert wie bei 2048) ⇒
  52 % Auslastung statt 26 %, und die ohnehin nicht mitskalierenden Spitzen
  reißen die 23-ms-Frist: 7 Xruns in ~15 s Spielzeit, Skips hörbar (Mixxx'
  eigener Node, Interface-Node ERR 0). Ursache: fixer Aufwand pro Callback
  (R3-interne Festfenster, Worker-Wakeup/Semaphore) dominiert gegenüber der
  Sample-Zahl. **2048 ist für Stems + R3 gesetzt.**
- **Dateien:** `rubberbandwrapper.cpp` (Single-Instance-Zweig in `setup()`),
  `rubberbandworkerpool.{h,cpp}` (Config-Flag + Accessor).
- **Schalter:** `[App] keylock_coherent_stems 0` stellt den Upstream-Split
  wieder her (Default: an). Verify im Log: `coherent stem stretching, one 8
  channel instance` statt `using 2 channel(s) per task`.

### Library: Lautheit nach Gehör in der Spalte „ReplayGain" (2026-12-29)

Fork-Feature über ETA Notes hinaus, Branch-Historie `feat/replaygain-column`.
Ersetzt das Untermenü „Adjust ReplayGain" mit festen dB-Stufen (2026-08-05,
`feat/replaygain-live-edit`), das es nicht mehr gibt.

Die Spalte **ReplayGain** der Trackliste zeigt nicht mehr den gemessenen Wert,
sondern **Raiks Abweichung davon in dB**: `0.0 dB` = unverändert, also die
normalisierte Lautheit (bei Tracks mit Phrasen -14 LUFS in der lautesten Phrase).
Der Boost aus den Einstellungen kommt im Player obendrauf und ändert die Spalte
nicht. Ein Doppelklick in die Zelle (oder ein Klick, wenn der Track schon ausgewählt
ist) öffnet ein freies Textfeld. Die Korrektur wirkt **sofort, auch auf laufende Decks**.

- **Eingabe:** `1.5`, `1,5`, `+1,5 dB`, `-0.25`; leer = 0. Gerundet auf 0,01 dB.
  Mehr als ±12 dB und alles, was keine Zahl ist, wird verworfen und der alte Wert
  bleibt (`ReplayGain::offsetFromString()`). Die Grenze fängt den Tippfehler
  „15" statt „1.5" ab, der sonst direkt auf der Anlage landet.
- **Zwei getrennte Werte:** `library.replaygain` bleibt der gemessene Wert (Faktor),
  die Abweichung liegt in `library.replaygain_offset` (dB, Migration **v44**,
  `min_compatible="3"`). Neue Messungen und Normalisierungs-Skripte schreiben nur
  den ersten und lassen Raiks Handwerte damit in Ruhe. Ältere Builds ignorieren die
  Spalte: sie spielen den Track in der gemessenen Lautheit und löschen nichts.
- **Was wo gilt:** `Track::getReplayGain()` = gemessen, `getReplayGainOffset()` =
  Abweichung, `getPlaybackReplayGain()` = beides zusammen. **Player nehmen immer
  den letzten**; auch die Signale `replayGainUpdated`/`replayGainAdjusted` tragen ihn.
- **Warum es im laufenden Deck wirkt:** `replayGainUpdated` verwirft
  `BaseTrackPlayerImpl::slotSetReplayGain()` bei laufendem Deck bis zum Stopp,
  bewusst gegen ungewollte Sprünge (z. B. nach einer Analyse).
  `setReplayGainOffset()` emittiert deshalb `replayGainAdjusted` mit **leerer**
  `requestingPlayerGroup`: gilt sofort auf jedem Deck, und keins gleicht die Änderung
  über sein Pregain aus. `EnginePregain` zieht den Pegel innerhalb eines Audiopuffers
  nach, es knackst nicht.
- **„Update ReplayGain from Deck Gain"** (Upstream, Deck-Menü und CO
  `update_replaygain_from_pregain`) schreibt jetzt in die Abweichung.
- **Ohne ReplayGain** ist die Zelle leer und nicht bearbeitbar: es gibt nichts, wovon
  man abweichen könnte. „Clear metadata → ReplayGain" löscht beide Werte.
- **Persistenz:** `BaseSqlTableModel::setTrackValueForColumn()` speichert sofort,
  sonst hinge die Korrektur bis zum Auswerfen nur im RAM.
- **Spaltenname:** Die View `library_cache_view` liefert die Abweichung unter dem
  alten Namen `replaygain`, weil die gespeicherten Spaltenansichten (Breite,
  Reihenfolge, sichtbar) am Namen hängen. `BaseTrackCache::getTrackValueForColumn()`
  muss dasselbe liefern wie die View.
- **Maus:** `WTrackTableView::edit()` lässt den Klick in dieser Spalte zu, auch wenn
  „Edit metadata after clicking selected track" aus ist, und
  `mouseDoubleClickEvent()` öffnet hier das Feld, statt den Track zu laden. F2
  (Qts Bearbeiten-Taste) gehört bei eingeschalteten Tastenkürzeln `rate_perm_up` und
  öffnet in **keiner** Spalte ein Feld. Leere Zellen verhalten sich wie jede andere.

### Waveform/Skin: Downbeat-Indikator (2026-09-06)

Fork-Feature über ETA Notes hinaus, Branch-Historie `feat/downbeat-indicator`.
Markiert **einen Beat des Beatgrids als Taktanfang** (Downbeat) und zeigt
daraus zwei Dinge: dickere, hellblaue Downbeat-Linien im Beatgrid der Waveform
und – für jedes Deck mit Downbeat – eine Reihe aus **4 liegenden Rechtecken in
der Toolbar** über den Waveforms, in der das gerade gespielte Taktviertel
leuchtet. Untereinander gestapelt zeigen die Reihen auf einen Blick, ob zwei
Decks taktsynchron laufen oder um wie viele Schläge sie versetzt sind.

- **Bedienung:** Knopf **Downbeat** in den Beatgrid-Controls rechts neben der
  Waveform (direkt hinter „Adjust Beatgrid"/CurPos). Ein Druck macht den Beat,
  der dem Abspielmarker am nächsten liegt, zum Downbeat — und damit jeden
  4. Beat davor und danach. Trifft der nächste Druck einen Beat, der bereits
  Downbeat ist, wird die Markierung **komplett entfernt**; trifft er einen
  anderen Beat, ersetzt dieser die alte Markierung.
- **Ohne Downbeat sieht alles aus wie vorher:** Der Renderer und die
  Indikatorreihe zeichnen dann gar nichts. Das ist bewusst die einzige
  Fallunterscheidung — kein „leerer" Zustand mit dunklen Rechtecken.
- **Datenmodell:** *eine* Zahl pro Track, `Track::getDownbeatPosition()` /
  `setDownbeatPosition()` (Engine-Sample-Position wie bei Cues, invalid = kein
  Downbeat). Die Taktphase wird **nicht gespeichert**, sondern in
  `src/track/downbeat.h` aus dem Beat-Index-Abstand zum Anker gerechnet
  (`Beats::ConstIterator::operator-`, Modulo 4). Der Anker wird beim Rechnen
  per `findClosestBeat()` aufs Grid gesnappt — verschiebt man das Beatgrid
  nachträglich, wandert der Downbeat mit, statt ungültig zu werden.
- **Persistenz:** Migration **v41**, neue Spalte `library.downbeat_position`
  (`min_compatible="3"`, siehe Entscheidung 1 oben — die offizielle 2.6.0-beta
  spricht die `library`-Tabelle über explizite Spaltennamen an und ignoriert
  die Zusatzspalte).
- **Engine:** alles in `ClockControl` (dort sitzt schon `beat_active`, und es
  bekommt pro Callback `updateIndicators(rate, position, sampleRate)`).
  Drei neue COs pro Deck:
  `downbeat_set` (ControlPushButton, Setzen/Aufheben),
  `downbeat_active` (0/1, read-only) und
  `downbeat_phase` (−1 oder 0..3, read-only).
  `downbeat_phase` wird **vor** dem Standstill-Early-Return von
  `updateIndicators()` aktualisiert, damit die Anzeige auch beim stehenden oder
  gescrubbten Deck stimmt (ein Deck mit geladenem Track wird laut
  `EngineDeck::updateActiveState()` in jedem Callback verarbeitet).
- **Rendering:** eigener Knoten `WaveformRenderDownbeat` **nach**
  `WaveformRenderBeat` (Play- und Slip-Pfad), damit `waveformrenderbeat.cpp`
  unangetastet bleibt und die Downbeat-Linie ihre eigene Farbe/Breite bekommt
  (2 px, auf dem Beat zentriert; bis 2026-12-09 waren es 3 px, das war Raik
  zu dick). Die Taktphase wird einmal für den ersten
  sichtbaren Beat berechnet und dann nur noch hochgezählt.
- **Skin (nur LateNight):** `<DownbeatColor>` im `<Visual>`-Knoten (Default im
  Renderer `#4dd2ff`, falls ein Skin die Farbe nicht setzt),
  `downbeat_indicators.xml` + `downbeat_indicator_row.xml` für die Toolbar,
  Icons `btn__downbeat[_active].svg` in beiden Schemes. Die Indikator-Zeile
  jedes Decks liegt in einem **fest dimensionierten Slot**, damit die Zeilen
  beim Ein-/Ausblenden nicht verrutschen — sonst wäre der Vergleich zweier
  Decks wertlos.
- **Farbe ändern:** Rechteck-Farbe in `style.qss` (`#DownbeatSegment[highlight="1"]`),
  Gridlinien-Farbe in `skin.xml` (`<SetVariable name="DownbeatColor">`, je Scheme).
- **Dateien:** neu `src/track/downbeat.{h,cpp}`,
  `src/waveform/renderers/allshader/waveformrenderdownbeat.{h,cpp}`,
  `res/skins/LateNight/downbeat_indicator{s,_row}.xml`,
  `res/skins/LateNight/{classic,palemoon}/buttons/btn__downbeat[_active].svg`;
  geändert `res/schema.xml`, `src/database/mixxxdb.cpp`,
  `src/track/track.{h,cpp}`, `src/track/trackrecord.h`,
  `src/library/dao/trackdao.cpp`, `src/engine/controls/clockcontrol.{h,cpp}`,
  `src/engine/enginebuffer.{h,cpp}`,
  `src/waveform/widgets/allshader/waveformwidget.cpp`,
  `src/skin/legacy/tooltips.cpp`, `CMakeLists.txt` und die LateNight-Skin-Dateien.

### Waveform/Skin: Phrasen (2026-12-08)

Fork-Feature über ETA Notes hinaus, Branch-Historie `feat/phrase-sections`.
Eine **Phrase** ist ein von Hand gesetzter Abschnitt eines Tracks mit einem von
14 Typen (Intro, Buildup, Drop …). Typen, Namen und Farben sind von djay Pro 6
(„TrackSense") übernommen. Auf der scrollenden Waveform und in der Mini-Waveform
erscheint jede Phrase als leicht getönte Fläche mit Rahmen in der Typfarbe und
einem kleinen Label aus Typ und Beat-Anzahl („Drop · 32").

Das ist die Variante, die Entscheidung 9 als einzig tragfähige nennt: Jede
Phrase hat ihren eigenen Anfang und ihre eigene Länge, es gibt kein Raster.

- **Zwei globale Schalter**, beide in der Toolbar über den Waveforms und beide
  für alle Decks zugleich: **PHRASES** blendet die Phrasen ein und aus
  (`[Skin],show_phrases`, wird gespeichert), **EDIT** schaltet den Editiermodus
  (`[Skin],edit_phrases`, startet immer aus). Editieren schaltet die Anzeige
  mit ein, Ausblenden beendet das Editieren (`SkinControls`).
- **Bedienung im Editiermodus**, auch bei laufendem Deck:
  - Doppelklick auf freie Waveform legt eine Phrase von 32 Beats an, **ohne
    Menü**. Den Typ bestimmt eine Regel (`phraseTypeForNewPhrase`): der zuletzt
    gewählte Typ, nach einem Drop ein Groove, nach einem Start von Mixxx ein
    Intro. „Zuletzt gewählt" ist der Typ der zuletzt angelegten oder der im
    Menü zuletzt umgestellten Phrase, deckübergreifend. Die erste Fassung
    öffnete beim Anlegen das Typ-Menü; das hat Raik beim Durchmarkieren
    genervt (2026-12-09). Reicht der Platz bis zur nächsten Phrase oder zum
    Track-Ende nicht für 32 Beats, wird die Phrase entsprechend kürzer.
  - Ziehen an einer Phrase **verschiebt sie, auf ihrer ganzen Höhe**; die
    beiden Enden (6 px) ändern die Länge. Der Links-rechts-Doppelpfeil
    erscheint **nur an den beiden Enden**: Er zeigt den Rand an, den man
    greifen kann. Über der Fläche bleibt der normale Zeiger, obwohl sie
    verschiebt — ein Doppelpfeil über jeder ganzen Phrase war Raik zu viel.
    **Falle: `QWidget::setCursor()` wirkt über der Waveform nicht.** Die
    Waveform wird in ein eigenes, eingebettetes Fenster gezeichnet
    (`OpenGLWindow` per `createWindowContainer`); der Zeiger steht über diesem
    Fenster, und das hat seinen eigenen Cursor. Was man auf `WWaveformViewer`
    setzt, erscheint dort nie — zwei Anläufe sind daran gescheitert, bevor es
    auffiel. `WWaveformViewer::setPhraseCursor()` setzt ihn deshalb
    zusätzlich per `getGLWidget()->getOpenGLWindow()->setCursor()`. Die
    Upstream-Zeiger dort (Hand beim Scratchen, Hand über Notes) dürften aus
    demselben Grund nicht sichtbar sein; das ist unangetastet.
    Die erste Fassung verschob nur über die getönte Leiste am oberen Rand;
    die Leiste ist seit 2026-12-09 nur noch das Kennzeichen des Editiermodus.
  - **Die Maus bewegt den Track im Editiermodus nicht**: kein Scratchen mit
    der linken, kein Pitch-Bend mit der rechten Taste. In der ersten Fassung
    scratchte der Rest der Fläche weiter, damit man mit der Maus scrollen
    kann; Raik bewegt Decks aber mit dem Controller und wollte beim Editieren
    kein versehentliches Verschieben (2026-12-09).
  - **Phrasen dürfen vor dem Track-Anfang beginnen** (anlegen, verschieben,
    Anfang ziehen): Ein Track fängt oft mitten in einer Phrase an, und die ist
    nur vollständig, wenn sie vor dem Audio beginnt. Das Beatgrid läuft dort
    weiter, Quantize und Beat-Zählung funktionieren also. Grenze ist
    `PhraseLayout::earliestStart()`: so weit vor dem Anfang, wie der Track
    lang ist. In der DB stehen dann negative Positionen; `PhrasesDAO` liest
    sie deshalb nicht über `fromEngineSamplePosMaybeInvalid()`, das −1 als
    „keine Position" deutet.
  - **Hinter dem Track-Ende ist Schluss — bewusst.** Am 2026-12-12 durften
    Phrasen für ein paar Stunden auch hinter dem Track-Ende enden (Raiks
    Wunsch: das Outro von „Rave The Planet" hat nur 31 Beats, weil die Datei
    vorher aufhört), samt Phrase-Loop über das Ende hinaus und
    Programmschritten, die an einem Ende hinter dem Track-Ende feuern. Raik
    hat es am selben Abend zurücknehmen lassen: „mit einer vollständigen
    Aufnahme gibt es das Problem nie, es ist ein Problem des Tracks, nicht
    von Mixxx." Nicht wieder vorschlagen; die Abhilfe ist eine vollständige
    Aufnahme. (Bei seiner Probe hielt das Deck im Phrase-Loop trotzdem am
    Track-Ende an, obwohl der Test auf der echten Engine durchlief — nicht
    mehr untersucht.)
  - Doppelklick oder Rechtsklick auf eine Phrase öffnet das Menü (Typ ändern,
    löschen).
  - **Anfang und Ende liegen immer auf Beats**, sobald der Track ein
    Beatgrid hat — egal ob Quantize an ist (seit 2026-12-13, vorher nur mit
    Quantize). Einzelheiten unter „Ganze Beats" weiter unten.
  - Den Typ einer Phrase ändert man nachträglich über ihr Menü.
  - Bei ausgeschaltetem Editiermodus verhält sich die Waveform wie vorher, der
    Doppelklick legt dann wieder eine ETA Note an.
- **Phrase loopen:** Control `phrase_loop` pro Deck (`LoopingControl`). Ein
  Druck setzt die Phrase unter dem Abspielmarker als Loop, exakt in ihren
  gespeicherten Grenzen und egal wie lang sie ist; ein zweiter Druck verlässt
  den Loop — wie bei `beatloop_activate` jeden gerade aktiven, nicht nur einen
  Phrasen-Loop. In einer Lücke oder ohne Phrasen passiert nichts. Vorbild ist
  djays Loop-Länge „Phrase". Gedacht für Shift + Loop-Encoder-Druck am
  Inpulse 500 (dort lag bisher `beatloop_4_activate`).
  **Vor dem Setzen muss `emit loopReset()` stehen.** `CueControl` hält den
  zuletzt gespielten gespeicherten Loop (Loop auf einem Hotcue) an den aktiven
  Loop gebunden, damit Anpassen des Loops den Hotcue anpasst. Ohne das Lösen
  dieser Bindung galt der Phrasen-Loop als geänderter Hotcue-Loop: Am
  2026-12-09 hat das Raiks Loop auf Hotcue 8 in „Jojee – Wünsch dir was"
  zerstört (aus dem DB-Backup wiederhergestellt). Abgesichert durch
  `LoopingControlTest.PhraseLoop_DoesNotRewriteASavedLoop`. Jede künftige
  Funktion, die einen *neuen* Loop setzt, braucht dasselbe.
  **Loops, deren Länge keine Zweierpotenz ist** (Phrase von 24 Beats, von
  Hand gesetzter gespeicherter Loop): `findBeatloopSizeForLoop()` lieferte
  dafür upstream −1. Das Größenfeld im Deck (`WBeatSpinBox`) kann −1 nicht
  zeigen, fällt auf sein Minimum 1/32 zurück und **schreibt das zurück**.
  Die Anzeige stand dann bei jedem solchen Loop auf 1/32, und weil die Größe
  nicht mehr zum Loop passte, änderte Drehen am Encoder (`loop_halve`,
  `loop_double`) nur noch die Zahl, nicht den Loop. Jetzt liefert die
  Funktion die **echte Länge in Beats**: Das Feld zeigt 24, Halbieren macht
  12, 6, 3 daraus. `beatloop_size` nimmt ohnehin jeden Wert zwischen 1/32
  und 512 an. Ein erster Versuch (2026-12-09), bei Größe −1 den Loop direkt
  zu skalieren, griff in der echten Oberfläche nie, weil das Feld die −1
  sofort überschreibt — im Unit-Test ohne Widget fiel das nicht auf. Solche
  Rückkopplungen über Skin-Widgets nur mit laufender Oberfläche prüfen.
- **Loop von vorne kürzen und verlängern (2026-12-12):** Controls
  `loop_halve_front` und `loop_double_front` (`LoopingControl`). Wie
  `loop_halve`/`loop_double`, aber das **Ende** des Loops bleibt und der
  Anfang wandert — man behält den Teil, der in das führt, was danach kommt.
  Am Inpulse 500: Shift + Loop-Encoder drehen, solange ein Loop aktiv ist.
  **Der Anfang wandert in Drehrichtung:** nach rechts in den Loop hinein
  (halbieren), nach links hinaus (verdoppeln) — also umgekehrt zum Drehen
  ohne Shift, bei dem das Ende wandert und links halbiert. Raik denkt beim
  Drehen an den Rand, den er bewegt, nicht an „kürzer" oder „länger"; die
  erste Fassung (links = halbieren wie ohne Shift) hat er am 2026-12-12
  gleich umdrehen lassen.
  - **Upstream kann das im Prinzip schon:** der Umschalter `loop_anchor`
    (Knopf in den Loop-Controls von LateNight) lässt `loop_halve` den Anfang
    statt des Endes bewegen. Zwei Gründe für eigene Controls: Der Umschalter
    gilt auch für das *Anlegen* von Loops, und ein Deck, das gerade in der
    abgeschnittenen Hälfte spielt, wird dort **nicht versetzt** — es spielt
    weiter, bis es den neuen Anfang erreicht (bei 32 Beats also bis zu 16
    Beats lang). Beim Kürzen von hinten versetzt Mixxx das Deck dagegen
    sofort; genau das wollte Raik auch von vorne.
  - **Was die eigenen Controls anders machen:** Sie setzen
    `LoopSeekMode::Changed`. Damit entscheidet `nextTrigger()` beim Lesen des
    Audios, und `adjustedPositionInsideAdjustedLoop()` — schon für das Kürzen
    von hinten da — schiebt das Deck in ganzen Längen des neuen Loops nach
    vorn: gleiche Stelle im Takt, im Rest des Loops. Das ist ein Loop-Umbruch
    an der Lesestelle, kein Seek: Der Stretcher läuft durch.
  - **Die Landestelle liegt voraus und muss im Lese-Cache sein.** Beim Kürzen
    von hinten landet das Deck auf etwas, das es gerade gespielt hat; von
    vorne auf etwas, das bei einem langen Loop noch nie gelesen wurde.
    `LoopingControl::hintReader()` meldet deshalb bei aktivem Loop laufend
    die Landestellen für die nächsten drei Halbierungen an (wie bei den
    Programmschritten: ohne Anmeldung Stille). Gegenprobe ohne die Anmeldung:
    die Audio-Tests scheitern.
  - **Rundungsfall in `adjustedPositionInsideAdjustedLoop()` behoben**
    (Upstream-Funktion). Steht das Deck eine *ganze* Zahl neuer Loop-Längen
    vor dem neuen Anfang — der Normalfall direkt nach dem Setzen eines
    Loops: es steht auf dessen Anfang —, hing das Ergebnis davon ab, in
    welche Richtung die Division rundet. Lag sie ein Haar über der ganzen
    Zahl, machte `ceil()` einen Schritt zu viel, und das Deck landete auf
    oder knapp vor dem Loop-**Ende** (bei 133 BPM reproduzierbar; im
    Debug-Build schlug stattdessen das Assert „SHOULDN'T HAPPEN" an, auch im
    Upstream-Test `LoopResizeUsingAnchor`, sobald die Funktion pro Callback
    für die Lese-Anmeldung lief). Jetzt gilt innerhalb von 0,01 Frames einer
    ganzen Zahl: Das Deck gehört auf den neuen Anfang. Test
    `ADeckOnTheStartOfTheLoopLandsOnTheNewStartAtAnyTempo`.
  - **Mit Keylock schwankt der Pegel an der Schnittstelle** für ein paar
    tausend Samples um 10–15 %. Das ist der Stretcher am Phasensprung der
    Testspur und beim eingebauten Kürzen von hinten genauso groß (gemessen
    1,11/0,90 des Pegels davor, von vorne 0,87/1,16). Ein Pegelkriterium
    kann eine Cache-Lücke deshalb nicht sicher von dieser Schwankung
    trennen; die Tests fragen stattdessen die Engine, ob sie Stille für
    nicht gelesenes Audio spielen musste (`EngineBuffer::cacheMissTotal()`,
    Zähler in `ReadAheadManager`, nur für Tests).
  - **Tests:** `src/test/loopfrontcut_test.cpp`, auf der echten Engine mit
    der Sägezahn-Spur. Das Gerüst dafür (`SawtoothEngineTest`) liegt seit
    diesem Tag in `src/test/sawtoothenginetest.h` und wird mit den
    Programmschritt-Tests geteilt.
  - **Controller:** Die Belegung steht in Raiks Mapping-Repo
    (`~/mixxx-controllers`, nicht in diesem Repo): Der Loop-Encoder sendet
    mit Shift auf dem Shift-Kanal (Status 0xB4/0xB5, Nr. 0x0E); dafür gab es
    bis dahin keinen Eintrag, Shift + Drehen tat nichts. Das Skript prüft
    per `DJCi500.hasControl()`, ob das laufende Mixxx die Controls kennt,
    und tut sonst wie bisher nichts.
- **Von Section zu Section springen (2026-12-12):** Controls `phrase_next` und
  `phrase_previous` (`PhraseControl`), derselbe Seek wie `phrase_goto`. Am
  Inpulse 500: Shift + Loop-Encoder drehen, solange **kein** Loop aktiv ist.
  „Zurück" geht an den Anfang der Phrase, in der das Deck ist; steht es genau
  darauf, zur Phrase davor. **Schritte kurz hintereinander (1,5 s) zählen ab
  der Phrase, zu der der letzte ging**, nicht ab der Abspielstelle: Mehrere
  Rasten des Encoders kommen an, bevor die Engine den ersten Sprung
  ausgeführt hat, und ein spielendes Deck ist nach dem Sprung schon wieder
  ein Stück weiter — „zurück, zurück" landete sonst zweimal auf demselben
  Anfang.
- **Pre-Align:** Control `phrase_prealign` pro Deck (`PhraseControl`), Vorbild
  djays gleichnamige Funktion. Man setzt es auf eine Engine-Sample-Position
  innerhalb einer Phrase; das Deck springt dann so, dass diese Phrase in dem
  Moment beginnt, in dem auf dem anderen Deck die Phrase wechselt (Ende der
  laufenden oder Anfang der nächsten). **Die Oberfläche benutzt seit
  2026-12-12 die allgemeinere Form `phrase_align`** (nächster Punkt);
  `phrase_prealign` gibt es als Control weiter, es hängt an keinem Knopf
  mehr. Alles Folgende zur Rechnung gilt für beide, sie teilen sich
  `PhraseControl::alignTo()`.
  - Gemessen wird **in Zeit**, nicht in Beats: Das andere Deck braucht bei
    seinem aktuellen Tempo eine bestimmte Zahl Sekunden bis zum Wechsel, und
    dieses Deck steht danach so viele Sekunden vor seiner Phrase, bei seinem
    eigenen Tempo (`phrasePreAlignPosition` in `src/track/phrase.h`, Tempo =
    Samplerate × `rate_ratio`). Damit treffen die beiden Stellen auch bei
    **unterschiedlichem Tempo** zusammen — das ist der Zweck: in einen Drop
    wechseln, ohne die Tracks anzugleichen. Die erste Fassung zählte Beats;
    das trifft nur bei gleichem Tempo und liefert dort dasselbe Ergebnis wie
    die Zeitrechnung, hat also keinen eigenen Vorteil. Raik hat das am
    2026-12-08 zu Recht beanstandet. Ändert man nach dem Pre-Align das Tempo
    eines Decks, stimmt die Ausrichtung nicht mehr; dann noch einmal auslösen.
  - „Das andere Deck" ist das, dem auch ein Druck auf Sync folgen würde
    (`pickSyncTarget()`): Sync-Leader, sonst das erste spielende Deck, sonst
    das erste stehende mit BPM.
  - **Spielt das andere Deck und dieses nicht, startet dieses mit.** Gegen
    ein laufendes Deck ausrichten hält nur, solange beide laufen. Stehen beide,
    wird nur gesprungen.
  - Die Rechnung läuft im Thread, der das Control setzt, nicht im Callback.
    Das ist trotzdem samplegenau: `getExactPlayPos()` des anderen Decks ist
    die Position, mit der dessen nächster Puffer beginnt, und der eigene Seek
    greift am Anfang desselben Puffers. Nur wenn zwischen Lesen und Seek ein
    Callback fällt, ist man einen Puffer daneben.
  - Der Sprung ist ein **exakter** Seek (`seekExact`). Die erste Fassung nahm
    den gewöhnlichen (`seekAbs`); der wird bei Quantize und laufendem Deck
    nachträglich um bis zu einen halben Beat verschoben, damit die Beats in
    Phase mit dem anderen Deck liegen. Bei unterschiedlichem Tempo machte das
    die Ausrichtung kaputt (im Test 0,2 s daneben). Bei gleichem Tempo und
    Phrasen auf dem Grid liegen die Beats an der exakten Stelle ohnehin in
    Phase.
  - **Auch der Start darf nicht über den Play-Knopf laufen** (gefunden
    2026-12-10). `EngineBuffer::slotControlPlayRequest()` hängt bei Quantize
    an jeden Start einen Phasen-Seek (`requestSyncPhase()`), und der macht aus
    dem exakten Seek wieder einen verschobenen: Startete Pre-Align ein
    stehendes Deck, lag es bei Quantize um bis zu einen halben Beat daneben
    (gemessen 0,2 s) — genau Raiks Hauptfall. Der vorhandene Test hatte nur
    zwei laufende Decks. Abhilfe ist `EngineBuffer::seekExactAndPlay()`: der
    exakte Seek plus ein Start an `requestSyncPhase()` vorbei. Pre-Align und
    die Programmschritte benutzen es; Test
    `PreAlign_IsExactWithQuantizeOnWhenItStartsTheDeck`.
  - **Gerechnet wird in der Engine, zu Beginn eines Puffers**
    (`PhraseControl::processAlignRequest()`, aufgerufen aus
    `EngineMixer::process()`, bevor die Decks an der Reihe sind; seit
    2026-12-29, gilt für Pre-Align, beide Aligns und den Snap). Vorher las der
    Oberflächen-Thread die Position des anderen Decks und stellte danach den
    Sprung ein. Lief dazwischen ein Audio-Durchlauf, lag das Deck einen Puffer
    daneben (46 ms, in der Messung bei etwa jedem zweiten Align). Bei Sync
    fiel das kaum auf, weil Sync es wegzog. Test
    `HotcueAlignTest.IsExactWhateverTheEngineIsDoing` (Engine in eigenem
    Thread; ohne die Änderung 44 von 60 daneben).
  - **Sync übernimmt die neue Lage** (`BpmControl::keepAlignment()`, beide
    Decks). Mixxx merkt sich bei Sync + Quantize, wie weit ein Deck am Jogwheel
    verschoben wurde (`m_dUserOffset`), und zieht es nach jedem Sprung dorthin
    zurück. Nach einem exakten Align hieß das: bis zu einen halben Beat
    daneben, davor oder danach, und beim nächsten Align wieder. Raik hat genau
    das gemeldet. Jetzt wird der Abstand, den der Align hergestellt hat, zum
    neuen gemerkten Versatz, als hätte man das Deck von Hand dorthin
    geschoben. Folge: Auch Hotcues, die nicht auf einem Beat liegen, bleiben
    unter Sync aufeinander. Tests `SyncKeeps…`.
    Dazu beendet ein Align einen ausklingenden Schubs am Jogwheel
    (`RateControl::endNudge()`; der Filter läuft sonst über 25 Puffer, gut eine
    Sekunde, nach), der Snap nicht.
  - **Grenze: Sync erst nach dem Align einschalten** ändert das Tempo und
    verschiebt die Hotcues wieder gegeneinander (gemessen 0,2–0,45 s bei 132
    gegen 140 BPM, Hotcue 3–11 s vorbei). So gewollt (Raik, 2026-12-29).
  - Liegt die Phrase näher am Track-Anfang als der Abstand, landet das Deck
    vor dem Track-Anfang und läuft von dort hinein. Hat das andere Deck keinen
    Wechsel mehr vor sich (keine Phrasen, oder hinter der letzten), passiert
    nichts.
- **Align zwischen zwei Hotcues (2026-12-29):** Strg + Klick auf einen Hotcue
  im Streifen, dann Strg + Klick auf einen Hotcue eines anderen Decks: Das
  zweite Deck wird so gesetzt, dass beide Hotcues genau übereinanderliegen
  (bei Loops zählt der Anfang). Sonst wie der Align zwischen Phrasen im
  nächsten Punkt: Control `hotcue_align` statt `phrase_align`, dieselben zwei
  Controls davor, Mitstarten, Programmschritte unterwegs werden gelöscht.
  - **Auch wenn der erste Hotcue schon vorbei ist** — dann steht das zweite
    Deck gleich weit hinter seinem. Von Raik ausdrücklich gewollt, um einen
    verpennten Übergang nachträglich auszurichten. Wäre der zweite Track dort
    schon zu Ende, passiert nichts.
  - **Hotcue und Phrase lassen sich nicht kombinieren.** Der erste Klick
    entscheidet; Klicks auf die andere Art tun nichts, bis Strg losgelassen
    wird, und leuchten auch nicht unter dem Zeiger. Der gewählte Hotcue
    blinkt mit weißem Rahmen, der zweite wird nicht markiert.
- **Align zwischen zwei gewählten Phrasen (2026-12-12):** Raiks Umbau des
  Pre-Align. **Strg + Klick auf einen Block im Streifen, dann Strg + Klick
  auf einen Block eines anderen Decks:** Das Deck des zweiten Klicks wird
  sofort so gesetzt, dass seine Phrase in dem Moment beginnt, in dem die
  zuerst geklickte endet. Vorher nahm Pre-Align immer den *nächsten*
  Phrasenwechsel des Decks, dem Sync folgen würde; jetzt wählt man beide
  Enden. Kein Sync, Rechnung in Zeit, exakter Seek — wie oben.
  - **Controls** auf dem Deck, das bewegt wird: erst `phrase_align_deck`
    (Nummer des anderen Decks, ab 1) und `phrase_align_end` (dessen Position
    in Engine-Samples), dann `phrase_align` auf die eigene Zielposition; das
    letzte löst aus. Drei Controls, weil ein Control nur eine Zahl trägt.
  - **Start:** Spielt das zuerst geklickte Deck und das zweite nicht,
    startet das zweite mit (wie bisher). Stehen beide, wird nur gesetzt.
  - **Ist das erste Deck schon hinter dem Ende seiner Phrase, passiert
    nichts.** Ein zweiter Klick auf dasselbe Deck wählt neu.
  - **Programmschritte, die unterwegs feuern würden, werden gelöscht**
    (`PhraseProgramSteps::removeForAlign()`), sonst landen die Decks nicht
    wie ausgerichtet: jeder Schritt, dessen Auslöser auf einem der beiden
    Decks zwischen dessen Position und dem Übergang liegt. Ein Auslöser
    **genau auf dem Übergang** geht nur, wenn sein Ziel auf dem Deck des
    zweiten Klicks liegt — das soll jetzt seine Phrase spielen. Raik hat das
    für das Ende der zuerst geklickten Phrase so festgelegt; für das Ende
    der Phrase direkt *vor* der zweiten (dieselbe Stelle, vom anderen Deck
    aus gesehen) habe ich dieselbe Regel genommen. Ein Schritt, der an
    dieser Stelle ein anderes Deck woandershin schickt, bleibt.
    Die Positionen dafür nimmt die Oberfläche aus dem letzten Callback
    (`PhraseAlignmentSnapshot`), also auf einen Puffer genau; die
    Ausrichtung selbst rechnet die Engine.
  - **Anzeige:** Solange Strg gehalten wird, leuchtet der Block unter dem
    Zeiger wie bei Shift. Der zuerst gewählte Block blinkt am rechten Ende
    (weiße Kante). Strg loslassen verwirft die Wahl. Nach dem Ausrichten
    leuchtet die Phrase von selbst mit glühendem Rand, weil ihr Ende jetzt
    auf einen Anfang fällt.
- **Phrasen-Snap (2026-12-08):** dritter globaler Schalter **SNAP**
  (`[Skin],snap_phrases`, wird gespeichert). Solange er an ist, zieht das
  Bewegen eines **spielenden** Decks den Anfang einer seiner Phrasen auf das
  Ende einer Phrase eines anderen spielenden Decks, sobald beide näher als das
  Fangfenster zusammenkommen (Vorgabe ±250 ms, einstellbar auf der Seite
  „Phrases", `SnapWindowMs` unter `[Phrases]` in `mixxx.cfg`). Pre-Align von Hand, mit Magnet. Das Fenster
  ist ein fester Zeitwert und hängt nicht vom Zoom der Waveform ab; die
  ersten ±150 ms waren Raik beim Probieren am Jogwheel zu eng.
  - **Sitzt in der Engine** (`PhraseControl::updateSnap`, alle 20 ms per
    Timer), nicht in der Maus-Behandlung: Raik bewegt Decks mit dem Jogwheel.
    Es wirkt damit für jede Eingabe, die das Deck schneller oder langsamer
    laufen lässt oder scratcht.
  - **„Wird bewegt" heißt:** Das Deck scratcht, oder seine Geschwindigkeit
    weicht von der ab, die sein Tempo verlangt (Jog-Nudge, auslaufender
    Scratch). Nur ein solches Deck springt je. Ein Deck, das einfach spielt,
    behält seinen Zeitabstand zu jedem anderen und kommt nie von selbst in
    ein Fangfenster — deshalb springt das laufende, hörbare Deck nicht, wenn
    man das andere bewegt.
  - **Ablauf:** Ins Fenster geschoben rastet es sofort (hör- und sichtbar)
    und ein zweites Mal exakt, sobald die Geschwindigkeit 80 ms lang wieder
    normal ist. Beim Scratchen rastet es erst beim Loslassen. Innerhalb des
    Fensters endet jede Bewegung also eingerastet; wer einen kleinen Versatz
    will, schaltet SNAP aus.
  - **Verglichen wird der ganze Track**, nicht der sichtbare Ausschnitt: alle
    Phrasenanfänge des bewegten Decks gegen alle Phrasenenden der anderen,
    die diese **noch vor sich** haben (`PhraseAlignment::closestStartToEnd`).
    Gerechnet wird wie bei Pre-Align in Echtzeit, der Sprung ist ein exakter
    Seek.
  - **Bekannte Grenzen:** Sprünge per Beatjump oder Hotcue zählen nicht als
    Bewegung und rasten nicht. (Dass Sync nach dem Einrasten nachregelt, gibt
    es seit 2026-12-29 nicht mehr, siehe `keepAlignment()` oben.)
- **Hervorhebung zusammenfallender Phrasen:** Fällt das Ende einer Phrase auf
  den Anfang einer Phrase eines anderen Decks (Toleranz 15 ms,
  `PhraseStyle::kCoincideToleranceSeconds`), pulsiert **die Phrase, die
  endet,** mit glühendem Rand in ihrer Farbe — in der scrollenden Waveform
  (`WaveformRenderPhrases`, Verlaufsflächen nach innen) und im
  Phrasen-Streifen. Die Phrase, deren Anfang getroffen wird, leuchtet dafür
  **nicht**; sie leuchtet nur, wenn sie selbst wieder einen Nachfolger auf
  einem anderen Deck hat. Leuchten heißt also „wenn ich ende, beginnt auf
  einem anderen Deck eine Phrase", nicht „ich bin der Nachfolger" (Raiks
  Präzisierung vom 2026-12-10; vorher leuchteten beide,
  `PhraseAlignment::collectCoinciding()`). Hier zählen alle Paare
  über den ganzen Track, auch bereits gespielte. Die Menge kommt für alle
  Anzeigen aus `PhraseAlignmentSnapshot` (`src/waveform/`), damit sie dasselbe
  hervorheben und im Takt pulsieren. Die Decks werden dort mit der Position
  des letzten Callbacks gelesen (`VisualPlayPosition::getEnginePlayPos`), die
  für alle Decks zum selben Moment gehört.
- **Phrasen-Streifen:** neues Skin-Widget `<PhraseTimeline>`
  (`WPhraseTimeline`), in LateNight direkt unter den Waveforms, sichtbar mit
  PHRASES. Eine Zeile pro Deck mit geladenem Track, die Phrasen als Blöcke in
  Typfarbe mit Label.
  - **Der Abspielmarker steht fest**, die Blöcke laufen daran vorbei, wie in
    den scrollenden Waveforms — und zwar **genau unter dem Marker der
    Waveforms** (seit 2026-12-14, `referenceNowX()`). Vorher saß er in der
    Mitte des Streifens. Der ist aber breiter als die Waveforms: Links sitzen
    der Schalter und der aufklappbare Bereich der Stem-Steuerung (240 px),
    rechts der Schalter und die Beatgrid-Steuerung. Bei Raik (beide
    aufgeklappt, 1920 px) lag der Marker des Streifens deshalb links von dem
    der Waveforms. Jetzt sucht der Streifen die `WWaveformViewer` seines
    Fensters (`findChildren`, als `QPointer` gemerkt), nimmt den obersten
    sichtbaren, der seitwärts scrollt, und rechnet dessen Marker
    (`width × PlayMarkerPosition`, gerundet wie
    `drawPlayPosmarker()`) per `mapTo(window())` in die eigenen Koordinaten um
    — nicht über globale Koordinaten, die unter Wayland nicht taugen. Das
    geschieht bei jedem Zeichnen, folgt also dem Auf- und Zuklappen sofort.
    Gibt es keine passende Waveform, bleibt es bei der Mitte. Geprüft in der
    Test-Instanz (X11): Marker beider Seiten in derselben Pixelspalte, mit
    und ohne Stem-Steuerung (1013 bzw. 893).
  - **Zoomen mit dem Mausrad** (2026-12-14): um den Marker, nach oben wird
    es größer (wie in den Waveforms), je Rastung Faktor 1,15, feinere Räder
    und Touchpads anteilig. Der Zoom **ist** die Einstellung „Breite"
    (px pro Sekunde) und wird wie die gezogene Höhe sofort gespeichert. Das Rad
    geht nicht über 60 s bis 16 min sichtbare Zeit über die Breite des
    Streifens hinaus (bei 1904 px Zeichenfläche: 31,7 bis 1,98 px/s): Weniger
    als eine Minute zeigt nur noch wenige Phrasen, mehr als eine
    Viertelstunde zeigt jeden Track auf beiden Seiten des Markers schon ganz.
    Ein Wert, der über die Einstellungsseite außerhalb davon gesetzt wurde,
    wird vom Rad nicht zurückgeholt, nur nicht weiter getrieben. Raiks
    Wunsch: „sinnvolle Zoomstufe begrenzen, damit man nicht die Übersicht
    verliert". In der Test-Instanz (X11) geht nach dem Hineinfahren die erste
    Rastung verloren (XInput2 braucht erst ein Scroll-Ereignis, um den
    Ausgangswert der Scroll-Achse zu kennen); das ist eine Eigenheit des
    Testaufbaus.
  - **Den Marker verschieben** (2026-12-14), um mehr von dem zu sehen, was
    kommt oder was war: an der **Leiste unten im Streifen** ziehen (7 px hoch,
    Griff mit Rillen unter dem Marker, Zeiger waagrechter Doppelpfeil; die
    Markerlinie endet direkt über dem Griff, auf Raiks Wunsch) oder
    irgendwo im Streifen **mit gedrücktem Mausrad** ziehen. Die Blöcke hängen
    am Marker und wandern mit. Er bleibt 24 px von den Enden der Zeichenfläche
    weg. Ist er verschoben, zeigt eine **Kerbe in der Leiste**, wohin er
    gehört. **Doppelklick auf die Leiste oder mit dem Mausrad** stellt ihn
    zurück unter den Marker der Waveforms. Der Versatz wird nicht gespeichert.
    Das Ziehen läuft über denselben Event-Filter an der ganzen Anwendung wie
    Höhe und Zeilen-Zug (der Zeiger darf auf die Waveforms wandern). Ein
    Doppelklick links auf einen Block bleibt zwei Klicks (zwei Sprünge), wie
    vorher. Wegen der Leiste ist die Mindesthöhe des Streifens jetzt 24 px
    (vorher 12), damit zwei Zeilen darüber Platz haben.
  - **Maßstab in Echtzeit:** Jede Sekunde Abspielzeit ist gleich breit
    (Einstellung, Vorgabe 8 px), und zwar beim **aktuellen Tempo** des
    jeweiligen Decks: Ein Block ist so breit, wie seine Phrase jetzt gerade
    zu spielen dauert. Wie viel vom Track in den Streifen passt, folgt
    daraus — er zeigt bewusst nicht immer alles. Kanten, die übereinander
    liegen, werden im selben Moment erreicht, bei jedem Tempo; das passt zu
    Pre-Align und zur Hervorhebung, die genauso rechnen.
    Vorgeschichte, damit es nicht wieder passiert: Die erste Fassung zeigte
    immer den ganzen Track mit wanderndem Marker. Raik wollte Marker in der
    Mitte und eine „beatabhängig feste Breite". Das habe ich als Pixel pro
    Beat gebaut — gemeint war eine feste Skala in echter Abspielzeit
    („nach Beats ergibt ja keinen Sinn", 2026-12-10).
  - **Die Maus im Streifen** (alles in `WPhraseTimeline`):
    Klick = Sprung an den Phrasenanfang; Ziehen = Deck bewegen; Strg + Klick
    auf zwei Blöcke oder zwei Hotcues = Align (oben); Shift + Klick auf zwei Blöcke =
    Programmschritt anlegen; Rechtsklick = Phrase für Empfehlungen
    wählen; Shift + Rechtsklick = einen Schritt löschen, Strg + Shift +
    Rechtsklick = alle. Einzelheiten folgen.
  - **Hotcues im Streifen (2026-12-29):** Die Hotcues, mit denen das Deck
    gerade arbeitet — eigene oder REF (`ReferenceHotcues::currentBank()`) —,
    als Quadrate in ihrer Farbe mit der Nummer, am oberen Rand der Zeile, die
    linke Kante genau an der Stelle des Hotcues. Gespeicherte Loops sind ein
    Ring mit Pfeil auf dunklem Grund. Kantenlänge = ein Drittel der Zeile, aber
    mindestens die Einstellung (14 px) und nie höher als die Zeile.
    - **Platzmangel** (`phrasetimelinemarkers`, ohne Qt-Widgets testbar): Was
      sich überdeckt, wird gestapelt, soweit ganze Quadrate in die Zeile
      passen; was dann noch übrig ist, hängt direkt rechts daran. Gerechnet
      wird relativ zum Track-Anfang, damit beim Abspielen nichts umspringt.
    - **Namen** weichen nach rechts aus, werden dafür notfalls kürzer
      („Groove · 32" → „GRV 32" → „GRV"); passt gar nichts, bleibt der Name,
      wo er war, und der Hotcue deckt ihn zu.
    - **Ebenen:** Blöcke, Rahmen der Empfehlungen, Hotcues, Fähnchen der
      Programmschritte, Spiellinie.
    - **Für die Maus sind sie nicht da** — Klick, Ziehen, Rechtsklick und
      Shift meinen den Block darunter, sonst wären kurze Phrasen kaum zu
      treffen (Raik) —, außer mit Strg (Align, oben). Ein Fähnchen über einem
      Hotcue zählt auch dann als Phrase.
  - **Ziehen bewegt das Deck** (2026-12-10): Mit gedrückter Taste seitwärts
    gezogen folgt das Deck der Zeile dem Zeiger — die Blöcke bleiben unter der
    Maus. Ob ein Druck Klick oder Zug wird, entscheidet sich erst bei 4 px
    Bewegung oder beim Loslassen; deshalb springt der Klick jetzt beim
    **Loslassen**, nicht mehr beim Drücken. Bewegt wird wie in den scrollenden
    Waveforms über `scratch_position_enable`/`scratch_position`, also mit dem
    billigen linearen Scaler und ohne Seeks (jeder Seek setzt bei Keylock den
    Stretcher zurück — im Mausbewegungstakt wäre das eine Last für den
    Callback, den sich das Deck mit dem laufenden teilt). Zwei Dinge sind
    anders als in der Waveform, weil der Streifen Minuten zeigt (125 ms pro
    Pixel bei 8 px/s) und Fehler dort 20-mal größer ausfallen:
    - **Die erste Bewegung wird zurückgehalten** (`passOnScrubValue()`, 2,5
      Audiopuffer, 30–250 ms). Die Engine nimmt den Wert von
      `scratch_position`, den sie beim ersten Callback nach dem Einschalten
      vorfindet, als Startpunkt. Hier wird erst nach 4 px eingeschaltet, die
      Maus ist also schon in Bewegung, und was sie bis zu diesem Callback
      zurücklegt, ginge verloren: gemessen 0,6 s zu kurz bei langsamem Zug,
      3,75 s bei einem schnellen Ruck. Die Waveform hat das Problem nicht,
      sie schaltet beim Drücken ein, wenn die Maus noch steht.
    - **Nach dem Loslassen wird weiter gesteuert, bis das Deck angekommen
      ist** (`settleScrub()`). Der Regler folgt dem Zeiger mit Verzögerung
      (bei 46 ms Puffer rund 150 ms). Sofort abschalten ließe das Deck kurz
      vor dem Ziel stehen oder — oberhalb von 2,5-facher Geschwindigkeit —
      wie eine angeschobene Platte weit darüber hinaus laufen. Abgegeben
      wird, wenn es sich zwei Refreshs lang kaum noch bewegt, spätestens nach
      3 s. Ein spielendes Deck spielt danach weiter.
    Wandert der Zeiger dabei auf die Waveforms, greift derselbe
    Anwendungs-Event-Filter wie beim Höhe-Ziehen (siehe unten).
  - **Ein Linksklick auf einen Block** lässt das Deck an den Anfang dieser
    Phrase springen, über das Control `phrase_goto`
    (`PhraseControl::slotGoto`). Das ist bewusst derselbe Seek wie bei einem
    Hotcue-Sprung (`CueControl::hotcueGoto` → `seekAbs`): Er gilt für
    spielende und stehende Decks, und mit Quantize hält Mixxx dabei wie immer
    die Beat-Phase. `phrase_goto`, `phrase_prealign` und `phrase_align`
    nehmen jede endliche Position an, auch negative — eine Phrase darf vor dem Track-Anfang
    beginnen. Kein eigener Mauszeiger über den Blöcken (eine Hand wollte Raik
    dort nicht).
  - **Höhe und Breite sind Einstellungen** und werden im Betrieb übernommen;
    die Höhe aus dem Skin gilt nicht. Die Höhe lässt sich zusätzlich durch
    **Ziehen an der Oberkante** des Streifens ändern (4 px, Zeiger: senkrechter
    Doppelpfeil); der gezogene Wert wird sofort als Einstellung gespeichert.
    Während des Ziehens hängt ein **Event-Filter an der ganzen Anwendung**
    (`beginResize()`/`eventFilter()`): Beim Hochziehen gerät der Zeiger über
    die Waveforms, und deren eingebettete `OpenGLWindow`s reichen die
    Maus-Events an die Waveform weiter, nicht an den Streifen. Ohne Filter
    folgte der Streifen dort nicht mehr und bekam das Loslassen nie mit — er
    zog dann bei jeder späteren Mausbewegung weiter (Raiks Befund unter
    Wayland, 2026-12-10). Der Filter beendet das Ziehen auch, wenn eine
    Bewegung ohne gedrückte Taste ankommt. Nicht reproduzierbar in der
    Test-Instanz: Die läuft über X11 (`QT_QPA_PLATFORM=xcb`), wo der
    Tastendruck die Events ohnehin beim Hauptfenster hält; Raiks Mixxx läuft
    nativ unter Wayland.
- **Programmschritte (2026-12-10):** vorprogrammierte Sprünge zwischen
  Phrasen, auch von Deck zu Deck. Ein Schritt hat einen **Auslöser** (das
  Ende einer Phrase) und ein **Ziel** (den Anfang einer Phrase, auf demselben
  oder einem anderen Deck, auch derselben Phrase — das spielt sie einmal
  mehr). Überspielt das Auslöser-Deck das Ende, springt das Ziel-Deck an den
  Anfang und startet, falls es steht. Gegenstück bei djay ist „Pre-Trigger";
  dort wählt man nur das Ziel, der Auslöser ist immer das Ende der laufenden
  Section desselben Decks. Raiks Entwurf ist allgemeiner, deshalb die eigene
  Darstellung mit zwei Marken.
  - **Bedienung, nur im Phrasen-Streifen:** Shift + Klick auf die
    Auslöser-Phrase, dann Shift + Klick auf die Ziel-Phrase. Solange Shift
    gehalten wird, leuchtet der Block unter dem Zeiger (ruhig, nicht
    pulsierend). Nach dem ersten Klick blinkt der künftige Wimpel; wird Shift
    vor dem zweiten Klick losgelassen, ist der halbe Schritt verworfen.
    Programmieren ändert weder Position noch Spielzustand eines Decks.
  - **Reihenfolge:** Die Schritte bilden eine Schlange, nummeriert ab 1 in der
    Reihenfolge des Anlegens. **Nur Schritt 1 ist scharf**; spätere lösen
    nicht aus, auch wenn ihr Ende überspielt wird. Ein ausgelöster Schritt
    verschwindet, die übrigen rücken auf. Höchstens 16 Schritte, nie
    gespeichert.
  - **Darstellung:** schwarzer Wimpel mit weißer Nummer am rechten Ende der
    Auslöser-Phrase (zeigt aus dem Block hinaus), weißer Wimpel mit schwarzer
    Nummer am linken Ende der Ziel-Phrase (zeigt hinein); gleiche Nummer,
    gleicher Schritt. Die beiden Phrasen des Schritts, der als nächster
    feuert, **pulsieren in ihrer Füllfarbe** — der glühende Rand bleibt der
    Hervorhebung zusammenfallender Phrasen vorbehalten. Kann gerade nichts
    feuern (ein Loop hält das Auslöser-Deck), pulsiert nichts. Wimpel und
    Pulsieren gibt es nur im Streifen, nicht in den Waveforms (Raiks
    Entscheidung).
  - **Löschen:** Shift + Rechtsklick auf einen Block löscht **einen** Schritt: zuerst
    den, den sein Ende auslösen würde (bei mehreren den mit der kleinsten
    Nummer), komplett mit dem Ziel beim Partner; gibt es keinen solchen, den
    ersten, der zu diesem Block springt. Sonst passiert nichts. In Bewegung
    ist genaues Klicken schwer, deshalb diese feste Reihenfolge statt
    Treffen einzelner Wimpel. Strg + Shift + Rechtsklick irgendwo im
    Streifen löscht alle. (Bis 2026-12-28 ohne Shift bzw. nur mit Shift; der
    einfache Rechtsklick wählt seitdem die Phrase für die Empfehlungen.)
  - **Was als „überspielt" zählt** (`PhraseProgram::process()`):
    - Nur Vorwärts-Abspielen, auch mit gebogenem Tempo (Jogwheel-Rand).
      Scratchen, Ziehen mit der Maus, Rückwärtslauf und Sprünge über das Ende
      hinweg lösen nicht aus — und löschen nichts (bei djay löscht ein
      Sprung alles Anstehende).
    - **Solange das Auslöser-Deck in einem aktiven Loop läuft, feuert nichts**,
      auch wenn der Loop über die Phrasengrenze reicht (Raik, 2026-12-10). Ein
      aktiver Loop, der noch vor dem Deck oder schon hinter ihm liegt, stört
      seit 2026-12-30 nicht mehr (vorher sperrte jeder aktive Loop alles).
      Beginnt der Loop genau am Phrasenende, springt das Deck, bevor der Loop
      es hat. Regeln in `engine/programjumploop.h`, entschieden wird in
      `LoopingControl::nextTrigger()`, also dort, wo gelesen wird.
    - **Was aus dem Loop wird, entscheidet das Ziel, wie bei einem Hotcue**
      (`LoopingControl::notifySeek()`): Ziel vor oder im Loop → er bleibt an
      und fängt das Deck; Ziel dahinter, auch genau am Loop-Ende → Mixxx
      schaltet ihn aus. Ein Deck hinter einem gerade eingeschalteten Loop holt
      Mixxx dagegen an den Loop-Anfang zurück, das betrifft das Einschalten,
      nicht den Sprung.
    - **Ein Deck, das ein Sprung kurz vor das Ende gesetzt hat, hat die
      Phrase nicht gespielt.** Das ist Raiks Sonderfall: Ein Sprung auf den
      Anfang einer Phrase landet (mit dem Vorlauf unten oder der
      Quantize-Verschiebung) einen Moment davor, also in der Vorgänger-Phrase,
      und überspielt deren Ende — ein Schritt, den dieses Ende auslöst, darf
      davon nicht feuern. (Mit dem Vorlauf ist der stumme Start eines
      stehenden Decks gemeint; der nahtlose Sprung landet genau.) Umgesetzt
      als „Ruhezone": Nach einem Sprung feuert
      kein Ende, das weniger als 0,5 s hinter der Landestelle liegt
      (`kQuietZoneSeconds`), bis das Deck weiter ist.
      **Kein Sprung in diesem Sinn** sind Seeks unter 0,3 s
      (`kNudgeSeconds`: die Phasenkorrektur beim Einschalten von Sync oder
      beim Start mit Quantize) und die Rückkehr aus dem Slip-Modus (Loop-Roll
      kurz vor dem Drop losgelassen): Danach hat das Deck bis dorthin
      „gespielt" und das Ende feuert. Folge der Ruhezone: Ein Hotcue, der
      weniger als eine halbe Sekunde vor einem Phrasenende liegt, löst dieses
      Ende nach dem Sprung nicht aus.
    - **Ein Überspielen feuert genau einen Schritt.** Haben Schritt 1 und 2
      denselben Auslöser, braucht Schritt 2 ein zweites Überspielen (so gibt
      zweimal „X → X" zwei Wiederholungen).
  - **Wie gesprungen wird** — drei Wege, je nachdem, was das Ziel-Deck tut.
    In allen dreien ist der Ziel-Anfang in dem Moment zu hören, in dem das
    Auslöser-Deck sein Ende erreicht, bei beliebigen Tempi; Sync und Quantize
    werden weder benutzt noch verändert.
    - **Ziel-Deck spielt** (dazu gehört das Auslöser-Deck selbst, also
      „Groove → Groove"): Das Deck bekommt einen **einmaligen Sprung nach Art
      eines Loops** (`LoopingControl::setProgramJump()`, ausgeführt vom
      `ReadAheadManager` wie ein Loop-Umbruch). Es spielt bis zum letzten
      Sample, was es spielt, und liest dann am Ziel weiter; der Time-Stretcher
      läuft durch, nichts wird zurückgesetzt. Auf dem Auslöser-Deck ist die
      Sprungstelle das Phrasenende, auf einem anderen Deck die Stelle, an der
      dieses Deck dann sein wird (ab 2 s vorher mit jedem Puffer neu
      berechnet, bis der Sprung genommen ist). Ein Loop, in dem das Deck
      läuft, hat Vorrang; `nextTrigger()` bietet den Sprung dann nicht an.
    - **Ziel-Deck steht:** Es wird ein bis zwei Puffer früher gestartet, ein
      Stück vor dem Ziel, und bleibt **bis zum Ziel stumm**
      (`EngineBuffer::seekExactAndPlayMutedUntil()`, 3 ms Blende direkt davor
      gegen Knackser). Die Einblendung, die Mixxx jedem startenden Deck
      mitgibt (`EnginePregain`), und das Anlaufen des Stretchers fallen in die
      Stille; der Ziel-Anfang kommt mit vollem Pegel.
    - **Rest:** Ist auf dem spielenden Ziel-Deck ein Loop aktiv, gibt es einen
      gewöhnlichen exakten Seek im letzten Puffer. Dasselbe, wenn ein Ende erst
      im Nachhinein bemerkt wird; das Ziel-Deck landet dann entsprechend hinter
      dem Anfang. Ein Sprung von einem anderen Deck holt das Ziel-Deck also
      auch aus einem Loop heraus (so gewollt, Raik, 2026-12-30). Weil es einen Moment vor dem Ziel landet,
      sagt `setProgramSeek()` dem `LoopingControl`, um welches Ziel es geht:
      Sonst bliebe der Loop an, wenn das Ziel genau an seinem Ende liegt (das
      Deck sprang dann zurück), und ginge aus, wenn es sein Anfang ist.
  - **Die Ziele müssen im Lese-Cache liegen** (`PhraseControl::hintReader()`,
    gesetzt über `programSetTargets()`, die nächsten vier Ziele je Deck, von
    0,19 s davor bis 0,37 s dahinter). Mixxx liest Audio in einem eigenen
    Thread und spielt Stille, solange eine Stelle noch nicht gelesen ist. Für
    Hotcues und Loop-Anfänge meldet Mixxx die Stellen deshalb dauernd an —
    für beliebige Sprungziele nicht. **Das war Raiks „hörbare Pause" am
    2026-12-10** („ob Hotcues und Loops den Buffer warm machen" — genau das).
    Gegenprobe: ohne die Anmeldung scheitern alle drei Audio-Tests. Dieselbe
    kurze Lücke hat jeder Sprung an eine nicht angemeldete Stelle, also auch
    Pre-Align und der Klick auf einen Block im Streifen; dort ist sie nicht
    behoben.
  - **Vorgeschichte, damit es nicht wieder passiert:** Die erste Fassung
    (2026-12-10) sprang immer per Seek, ein bis zwei Puffer **vor** dem Ende
    und entsprechend weit **vor** das Ziel, damit die Seek-Blende vorbei ist,
    wenn das Ziel kommt. Unit-Tests und die Zeitanzeige in der Test-Instanz
    stimmten auf den Frame — aber zu hören war bei „Groove → Groove" in den
    letzten 50–90 ms nicht mehr das Ende des Grooves, sondern das Material
    vor seinem Anfang, dazu die Cache-Lücke und bei Keylock ein
    zurückgesetzter Stretcher. Raik: „hörbarer Lag, beim Loop nicht".
    Positionen prüfen reicht für so etwas nicht; seitdem prüfen Tests das
    **Audio** (siehe unten).
  - **Vorlauf beim Entscheiden:** Der nahtlose Sprung wird genommen, wenn das
    Audio *gelesen* wird, also um den Vorlauf des Stretchers früher, als er
    zu hören ist; der stumme Start fällt ein bis zwei Puffer vorher. Greift
    man in dieser Zeit noch ein (Stopp, Scratch, Tempo), ist der Schritt
    trotzdem schon gefeuert.
  - **Aufbau:** Engine-Seite `PhraseProgram` (`src/engine/phraseprogram.h`,
    ein Objekt für alle Decks, aufgerufen von `EngineMixer::process()` **vor**
    den Decks und nur dort — die Decks laufen danach womöglich parallel).
    Sie kennt nur Positionen. Die Schritte gehören dem Engine-Thread; die GUI
    schickt Befehle durch eine lockfreie Queue (`FIFO`) und erfährt durch eine
    zweite, was gefeuert hat oder verworfen wurde. Was ein Deck dafür liefert
    (Position, Geschwindigkeit, Loop, Ruhezone), steht in
    `PhraseControl::programTransport()`. GUI-Seite `PhraseProgramSteps`
    (`src/waveform/`): hält die Phrasen hinter den Schritten, folgt
    verschobenen Phrasen, verwirft Schritte, deren Phrase gelöscht wurde oder
    deren Track das Deck verlassen hat (die Engine verwirft bei Track-Wechsel
    zusätzlich selbst). Sie hält Tracks nur schwach und gehört dem
    Application-Objekt, damit beim Beenden nichts an Tracks hängen bleibt.
  - **Tests:** `src/test/phraseprogram_test.cpp` (Engine, 27 Fälle),
    `src/test/phraseprogramsteps_test.cpp` (GUI-Seite, 12 Fälle). Die
    Engine-Tests laufen auf der **echten Engine mit echter Datei**
    (`BaseSignalPathTest`), nicht auf der gemockten: Die gemockte liest kein
    Audio, kennt also weder Loop-Umbruch noch nahtlosen Sprung noch Cache.
    Die Testspur ist ein Sägezahn (Periode 4999 Frames), der beim Start
    erzeugt wird; jedes Sample der Ausgabe lässt sich damit gegen die Stelle
    der Spur prüfen, von der es stammen muss. Die drei `Audio_…`-Tests weisen
    so nach: bis kurz vor dem Ende das alte Material, **ab genau dem Sample
    des Endes das Ziel mit vollem Pegel**, dazwischen keine Stille, und beim
    stehenden Deck vorher nichts. Mit Keylock (Rubberband R3) gibt der
    Stretcher die Samples nicht wieder; die beiden `AudioWithKeylock_…`-Tests
    messen deshalb, wo die Flanke des Sägezahns in der Ausgabe liegt: vor und
    nach dem Sprung auf 40 Frames (unter 1 ms) an der Sollstelle. Der
    Lese-Thread braucht echte Zeit; die Tests geben sie ihm mit `settle()`
    und `record()` (kurze Pausen).
  - **Unter Wayland nicht von mir prüfbar:** Das Leuchten unter dem Zeiger und
    das Verwerfen des halben Schritts fragen den Zustand von Shift ab
    (`QGuiApplication::queryKeyboardModifiers()`, der Streifen nimmt keinen
    Tastaturfokus). In der X11-Test-Instanz funktioniert das.
- **Einstellungsseite „Phrases"** (`DlgPrefPhrases`, programmatisch wie die
  ETA-Notes-Seite, eigenes Icon in `res/mixxx.qrc`): Höhe des Streifens,
  Breite pro Sekunde, Hotcues im Streifen (an/aus, Mindestgröße), Fangfenster
  des Snaps. Die Werte stehen in der Gruppe `[Phrases]` der `mixxx.cfg`;
  Schlüssel, Vorgaben und Grenzen in `src/waveform/phrasesettings.h`. Gelesen
  wird dort, wo der Wert gebraucht wird, jedes Mal neu — kein
  Zwischenspeicher, „Anwenden" wirkt sofort.
- **Ganze Beats (2026-12-13):** Eine Phrase ist immer eine ganze Zahl Beats
  lang. Raik: „Die Phrases sollten sowieso nur ganzzahlige Beatlängen
  haben." Krumme Längen waren auf zwei Wegen entstanden (5 von 470 Phrases
  in seiner Bibliothek):
  - **Abschneiden am Track-Ende.** Das Track-Ende liegt fast nie auf einem
    Beat; eine Phrase, die dort endete, wurde mittendrin abgeschnitten
    (3,73 Beats) und behielt die krumme Länge beim Verschieben („Be Gone":
    30,9 Beats, einen Beat vor dem Ende).
  - **Raster nach dem Setzen verschoben.** Phrasen sind Frame-Positionen.
    Wird das Beatgrid korrigiert, blieben sie liegen; zog man danach eine
    Kante, rastete sie aufs neue Raster, die andere stand auf dem alten
    („Nero": 24,02 Beats).

  Dagegen zwei Dinge:
  - **Der Editor rechnet in Beats** (`PhraseLayout::placeNewOnBeats`,
    `moveOnBeats`, `resizeStartOnBeats`, `resizeEndOnBeats`; die Fassungen
    ohne `OnBeats` gelten nur noch für Tracks ohne Beatgrid). Jede Kante geht
    auf den nächsten Beat, und **jede Grenze gilt in ganzen Beats**: Vor der
    nächsten Phrase oder dem Track-Ende endet eine Phrase auf dem letzten
    Beat, der noch passt. Hinter der letzten Phrase eines Tracks bleibt
    deshalb weniger als ein Beat Audio ohne Phrase — von Raik so gewollt.
    Verschieben behält die Beat-Zahl, nicht die Frame-Länge.
  - **Phrasen folgen dem Raster** (`Track::followBeatsChange()` →
    `PhraseLayout::snapAllToBeats`): Bei *jeder* Änderung des Beatgrids geht
    jede Kante auf den nächsten Beat des neuen Rasters. Eine Phrase von 32
    Beats bleibt eine von 32 Beats auf dem korrigierten Raster; Phrasen, die
    neben dem Raster lagen, liegen danach darauf.

  **Variables Tempo:** Alles zählt in den Beats, die der Track hat
  (`Beats`-Iteratoren), nicht in einer festen Beatlänge. Eine Phrase über
  einen Tempowechsel ist in Frames kürzer oder länger, aber 32 Beats (Test
  `WithAChangingTempoAPhraseIsStillAWholeNumberOfBeats`). Ohne Beatgrid gibt
  es nichts zu zählen, dort bleibt es bei freien Positionen.
  **Altbestand:** Eine Phrase, deren *andere* Kante neben dem Raster liegt,
  behält diese Kante, bis man sie anfasst oder das Raster sich ändert —
  beim Laden wird nichts stillschweigend verschoben, weil dann nicht klar
  ist, ob Raster oder Phrase stimmt.
- **Marken folgen dem Raster (2026-12-13):** Wird das Beatgrid eines Tracks
  korrigiert, bleiben Hotcues, Loops (gespeicherte und der aktive), ETA
  Notes, Hauptcue, Intro-/Outro-Marken und der Downbeat **auf ihrem Beat**.
  Upstream lässt sie liegen; Raik hat das zweimal von Hand nachziehen lassen
  („Rave The Planet", „Be Gone") und dann so bestellt. Regel in
  `src/track/beatfollow.h`:
  - Nur was **auf einem Beat des alten Rasters** lag (±0,5 Frames), wandert.
    Ein Hauptcue am ersten Ton oder ein nach Gehör gesetzter Hotcue gehört
    zum Audio und bleibt.
  - Es wandert auf den **nächsten Beat des neuen Rasters, wenn der weniger
    als einen Viertelbeat entfernt ist.** Das deckt Korrekturen ab:
    Verschieben, kleine Tempoänderung, jeder einzelne Schritt beim
    Gedrückthalten. Ist er weiter weg, wurde das Raster nicht korrigiert,
    sondern ersetzt (halbes Tempo, andere BPM eingetippt, Neuanalyse) —
    dann ist nicht zu entscheiden, welche neue Linie die alte ist, und die
    Marke bleibt im Audio. Der Viertelbeat ist bewusst vorsichtig gewählt:
    lieber eine Marke liegen lassen als einen Hotcue um einen halben Beat
    versetzen. (Beatgrid um genau einen halben Beat schieben nimmt die
    Marken deshalb nicht mit.)
  - Loops: beide Enden zusammen oder keins.
  - **Die Engine muss mitziehen** (`LoopingControl::trackBeatsUpdated()`):
    Sie hält ihre eigene Kopie des aktiven Loops und schreibt sie bei jeder
    Loop-Änderung in den Hotcue zurück, auf dem der Loop gespeichert ist.
    Zöge nur der Track die Cue nach, käme mit dem nächsten Halbieren die
    Stelle auf dem alten Raster zurück (dieselbe Bindung, die am 2026-12-09
    den Loop auf Hotcue 8 gekostet hat). Test
    `TheActiveLoopFollowsAndSoDoesTheLoopSavedOnAHotcue`.
  - **Rückgängig** (`beats_undo_adjustment`) stellt das alte Raster her, und
    die Marken gehen nach derselben Regel zurück. Ein **gesperrtes** Raster
    ändert sich nicht, also wandert nichts.
  - Wo: `Track::setBeatsWhileLocked()` merkt sich das Raster vor der ersten
    Änderung, `Track::emitBeatsAndBpmUpdated()` zieht nach, bevor die
    Änderung gemeldet wird — gilt damit für jeden Weg, auf dem ein Track ein
    neues Raster bekommt.
- **Keine Überlappung, Lücken erlaubt.** Die Regeln stehen als reine Funktionen
  in `mixxx::PhraseLayout` (`src/track/phrase.h`) und sind in
  `src/test/phrase_test.cpp` getestet: Eine Phrase stoppt beim Verschieben und
  beim Ziehen an ihren Nachbarn und an den Track-Enden, sie springt nie über
  eine andere hinweg. Mindestlänge ein Beat.
- **Datenmodell:** `Phrase` nach dem Muster von `Note`/`Cue`: Typ, Anfang und
  Ende als Frame-Position, dazu die Herkunft (`PhraseSource`: von Hand oder aus
  einer Analyse — die Analyse gibt es noch nicht, das Feld hält ihr den Platz
  frei). Die Beat-Anzahl wird **nicht gespeichert**, sondern beim Zeichnen aus
  dem Beatgrid gerechnet (`phraseLengthInBeats`). Ohne Beatgrid zeigt das Label
  nur den Typ, und eine neue Phrase ist 16 s lang.
- **Die Zahlenwerte von `PhraseType` stehen in der DB** und dürfen nie
  umnummeriert werden. Neue Typen nur hinten anhängen.
- **Persistenz:** Migration **v42**, neue Tabelle `track_phrases`
  (`min_compatible="3"`, siehe Entscheidung 1). `PhrasesDAO` nach dem Muster von
  `NotesDAO`, inklusive der eigenen Instanz im `LibraryScanner`.
- **Rendering scrollende Waveform:** `WaveformRenderPhrases` hängt **zweimal**
  im Baum, weil die beiden Hälften in verschiedene Tiefen gehören. Die Tönung
  (`Layer::Tint`) liegt unter dem Loop-Bereich und der Waveform, Rahmen und
  Label (`Layer::Frame`) liegen über Waveform und Beatgrid, aber unter Notes
  und Marks. Das Label klebt am linken Rand, solange die Phrase sichtbar ist.
- **Loops und ETA Notes weichen aus**, solange ein Track sichtbare Phrasen hat:
  Loop-Markierungen beginnen unter der Titelleiste und enden genau vor der
  unteren Rahmenlinie, ohne Abstand und ohne sie zu überdecken
  (`PhraseStyle::kLoopBottomInset` = Rahmenstärke), die Note-Stapel beginnen
  unter der Titelleiste (`WaveformRenderNotes::setTopInset`).
  `WaveformWidget::paintGL()` setzt das pro Frame. Das gilt für **beide Arten
  von Loop-Markierung**: den aktiven Loop (`WaveformRenderMarkRange`,
  `setVerticalInsets`) und die gespeicherten Loop-Cues, die
  `WaveformRenderMark` als Verlauf vom oberen und unteren Rand zeichnet
  (`setRangeInsets`). Die zweite Art war zunächst übersehen und überdeckte
  genau die obere und untere Rahmenlinie der Phrasen (2026-12-09). In der
  Mini-Waveform bleiben beide Arten 3 px vom Rand weg, zwischen den Streifen.
- **Mini-Waveform:** `WOverview::drawPhrases()`, gezeichnet vor den
  Loop-Bereichen. Eine Phrase ist dort **nur durch je einen 2 px hohen
  Streifen oben und unten** markiert, ohne Tönung und ohne Seitenlinien, damit
  die Waveform ganz sichtbar bleibt (Raiks Wunsch 2026-12-09; die erste
  Fassung hatte Rahmen und Tönung). Die Streifen enden einen Pixel vor dem
  Phrasenende, damit gleichfarbige Nachbarn getrennt bleiben. Dazu
  **angedeutete Teiler**: am Anfang einer Phrase eine Linie von oben über ein
  Viertel der Höhe, am Ende eine von unten über ein Viertel
  (`kOverviewTickFraction`). Das Label kürzt
  sich nach Platz: „Drop · 32", dann „DR 32", dann „DR", dann nichts.
  Editieren geht dort nicht.
- **Oberer Rand in Phrasenfarbe:** Die Label-Zeile (16 px) ist immer in der
  Typfarbe gefüllt (55 %, im Editiermodus 85 %), daran liest man die Section
  ab (Raiks Wunsch 2026-12-09; vorher nur im Editiermodus getönt).
- **Zurückhaltend gezeichnet:** Rahmen 1 px, Tönung 6 % Deckkraft. Die erste
  Fassung (2 px, 13 %) war Raik „überpräsent" (2026-12-09) — die Phrasen sind
  eine Ebene über der Waveform, nicht die Hauptsache darauf.
- **Gemeinsame Maße** (Rahmenstärke, Titelleistenhöhe, Greifzone, Deckkraft) in
  `src/waveform/phrasestyle.h`. Renderer und Maus-Trefferprüfung in
  `WWaveformViewer` lesen dieselben Konstanten, damit Gezeichnetes und
  Greifbares übereinstimmen.
- **Farben ändern:** Tabelle `kPhraseTypes` in `src/track/phrase.cpp`. Die
  Werte sind aus dem Screenshot der djay-Farbeinstellungen gemessen; Intro und
  Outro teilen sich dort wie hier ein Blau.
- **Dateien:** neu `src/track/phrase.{h,cpp}`,
  `src/library/dao/phrasesdao.{h,cpp}`, `src/waveform/phrasestyle.h`,
  `src/engine/controls/phrasecontrol.{h,cpp}`, `src/test/phrasecontrol_test.cpp`,
  `src/engine/phraseprogram.{h,cpp}`, `src/waveform/phraseprogramsteps.{h,cpp}`,
  `src/test/phraseprogram_test.cpp`, `src/test/phraseprogramsteps_test.cpp`,
  `src/test/loopfrontcut_test.cpp`, `src/test/sawtoothenginetest.h`,
  `src/track/beatfollow.{h,cpp}`, `src/test/beatfollow_test.cpp`,
  `src/waveform/phrasealignmentsnapshot.{h,cpp}`, `src/widget/wphrasetimeline.{h,cpp}`,
  `src/widget/phrasetimelinemarkers.{h,cpp}`, `src/test/phrasetimelinemarkers_test.cpp`,
  `src/waveform/phrasesettings.h`, `src/preferences/dialog/dlgprefphrases.{h,cpp}`,
  `res/images/preferences/{dark,light}/ic_preferences_phrases.svg`,
  `src/waveform/renderers/allshader/waveformrenderphrases.{h,cpp}`,
  `src/test/phrase_test.cpp`; geändert `res/schema.xml`,
  `src/database/mixxxdb.cpp`, `src/track/track.{h,cpp}`,
  `src/library/dao/trackdao.{h,cpp}` (ctor nimmt zusätzlich `PhrasesDAO&`),
  `src/library/trackcollection.{h,cpp}`,
  `src/library/scanner/libraryscanner.{h,cpp}`, `src/skin/skincontrols.{h,cpp}`,
  `src/engine/controls/loopingcontrol.{h,cpp}`, `src/engine/enginebuffer.{h,cpp}`,
  `src/engine/enginemixer.cpp`, `src/engine/readaheadmanager.{h,cpp}`,
  `src/skin/legacy/legacyskinparser.{h,cpp}`, `res/skins/LateNight/skin.xml`,
  `src/preferences/dialog/dlgpreferences.cpp`, `res/mixxx.qrc`,
  `src/test/looping_control_test.cpp`,
  `src/skin/legacy/tooltips.cpp`, `src/widget/wwaveformviewer.{h,cpp}`,
  `src/widget/woverview.{h,cpp}`,
  `src/waveform/widgets/allshader/waveformwidget.{h,cpp}`,
  `src/waveform/renderers/allshader/waveformrendermarkrange.{h,cpp}`,
  `src/waveform/renderers/allshader/waveformrendermark.{h,cpp}`,
  `src/waveform/renderers/allshader/waveformrendernotes.{h,cpp}`,
  `src/test/trackdao_test.cpp`, `res/skins/LateNight/toolbar.xml`,
  `CMakeLists.txt`.

### Library/Skin: Empfehlungs-Panel (2026-12-28)

Branch `feat/phrase-recommendations`. Rechts neben der Track-Tabelle (nur
LateNight) ein Panel mit Reitern; bisher einer, **„Outro → Intro"**: welche
Intros anderer Tracks klanglich zum Outro des laufenden Tracks passen. Knopf
**MATCH** in der Toolbar (`[Skin],show_recommendations`, wird gespeichert).
Grundlage ist der **Phrasen-Atlas** (`~/phrasen-atlas/phrasen.db`, geschrieben
von `atlas.py`, hier nur gelesen), Pfad auf der Einstellungsseite „Phrases"
(`[Phrases],AtlasPath`, leer = Standard). Fehlt er, steht das im Panel.

**Regeln (mit Raik festgelegt, nicht ohne Absprache ändern):**

- Aneinandergrenzende Phrasen gleichen Typs (Lücke unter einem Beat) sind ein
  Block. Je Outro-Block eine Gruppe, je Intro-Block eines Kandidaten eine Zeile.
  Ohne Outro gilt der letzte Groove-Block, orange beschriftet.
- Jede Phrase des einen Blocks gegen jede des anderen, das beste Paar zählt.
  Welches, steht im Tooltip. MERT (`mert2`) und CLAP neu (`clap2`) je 50 %, nur
  das Signal `master`; CLAP alt ist hier absichtlich nicht dabei.
- Angezeigt wird der **Prozentrang** unter allen Outro/Intro-Paaren
  verschiedener Tracks, nach Abzug des Durchschnittsklangs je Modell. Die rohen
  Ähnlichkeiten taugen nicht zur Anzeige (zwei beliebige Phrasen: ~0,8–0,9).
  Grün, wenn beide Modelle mindestens 95 % geben.
- Ausgang ist der spielende Sync-Leader, sonst das lauteste Deck (`PlayerInfo`).
  Spielt nichts, bleibt der letzte Ausgang.
- Tempo-Filter (±/+/−, Standard 6 %) und Abweichung gegen das laufende oder das
  Original-Tempo.
- **Laden aus dieser Liste** (Load-Tasten, Doppelklick, Ziehen) stellt das Deck
  auf den Anfang des Intro-Blocks, per `phrase_goto`, sobald der Track da ist.
  Laden aus der Library bleibt unverändert; ein solches Laden verwirft einen
  noch ausstehenden Sprung.
- Daumen gelten für genau einen Ausgangs- plus einen Intro-Block und liegen in
  `phrase_thumbs.json` neben der Mixxx-DB (kein Schema-Eingriff). Runter:
  ausgegraut ans Ende. Blöcke werden an der Überlappung wiedererkannt, eine
  Raster-Korrektur verliert sie nicht. Unter `context` steht zum Auswerten,
  wie es zu dem Vorschlag kam (`thumbContext()`): Tab, eigene Wahl oder
  Automatik, Typ und Nummer der Phrasen, Werte, Platz in der Liste, Tempo,
  Filter. **Versionen vor 2026-12-28 werfen `context` beim nächsten Daumen
  für alle Einträge weg.**
- **Dial:** Das Panel ist die Station nach der Track-Tabelle. Mit Fokus dort
  nehmen Load-Tasten und `[Library],MoveVertical` die Liste
  (`FocusWidget::Recommendations`, Wert 8, hinter `Unknown`, damit die alten
  Nummern von `[Library],focused_widget` bleiben). Wird das Panel mit Fokus
  ausgeblendet, geht der Fokus auf die Seitenleiste; dafür blendet es sich
  selbst ein und aus statt über eine `<Connection>` im Skin.
- **`!` vor dem Typ** in der großen Waveform: Der Atlas hat zu Track, Anfang und
  Ende keinen Vektor beider Modelle, auch sofort nach dem Verschieben. Anfang
  und Ende dürfen je 44 Frames (1 ms) danebenliegen
  (`PhraseIndex::kToleranceFrames`, seit 2026-12-29): Das Beatgrid einen
  Schritt hin und zurück geschoben landet 1 Frame neben dem Ausgangspunkt, weil
  Mixxx beim Verschieben abrundet; vorher blieb das `!` dann stehen. Ein
  einzelner Schritt (5 ms) ist weiter eine Änderung. Dieselbe Zahl steht als
  `TOLERANZ_F` in `~/phrasen-atlas/gemeinsam.py`, sonst würde das Skript solche
  Phrasen neu rechnen.

- **Vorhören:** Die Spalte „Preview" zeigt schematisch alle Blöcke des Tracks in
  den Farben der Typen (Breite nach Länge, aber mindestens 11 px, damit jeder
  einen Knopf hat; `layoutBlocks()`), der empfohlene Intro-Block leuchtet. Klick
  spielt den Block bis zu seinem Ende im Preview-Deck, noch ein Klick stoppt
  (`PhrasePreview`). Solange ist nur das auf den Kopfhörern:
  `[Master],headphone_preview_solo` lässt in `EngineMixer` alle anderen
  PFL-Kanäle, den Main-Anteil und Head-Split weg. Absichtlich dort statt über
  die `pfl`-Controls: Es gibt nichts wiederherzustellen, die Tasten und ihre
  LEDs bleiben, wie sie sind. Vorbei ist es auch, wenn die Liste ausgeblendet
  wird, der Track aus ihr verschwindet oder etwas anderes ins Preview-Deck
  geladen wird.
  **Grenze:** Die MASTER-Taste am Inpulse 500 mischt den Master im Gerät auf
  den Kopfhörer, das kann Mixxx nicht unterbrechen. Die Taste meldet nur den
  Druck (`90 02`); denselben Befehl, laut Hercules-MIDI-Liste auch vom PC zum
  Gerät vorgesehen, zurückzuschicken blieb am 2026-12-28 ohne Wirkung.
- Die Spalte „Preview" bekommt den Platz, den die anderen lassen
  (`fitBlocksColumn()`), mindestens 110 px.
- **Grüner Haken:** gespielt, seit Mixxx gestartet wurde
  (`track/sessionplayedtracks`, nur im Speicher). Eigene Spalte „✓ Session" in
  allen Listen mit Bibliotheks-Tracks und „✓" im Panel. Die Spalte `played`
  allein reicht nicht, sie bleibt nach einem Absturz stehen. Ab wann ein Track
  als gespielt zählt, entscheidet wie bisher `SetlogFeature`; das Häkchen
  „gespielt" von Hand zu setzen oder zu löschen wirkt mit.
  - `Track::setPlayCounter()` darf den Haken nicht löschen: `TrackDAO` setzt
    beim Laden erst die Anzahl und zuletzt das Flag, dazwischen sieht es nach
    „nicht gespielt" aus. So verschwanden die Haken beim Anwählen
    (2026-12-28, Test `sessionPlayedSurvivesReloadingTheTrack`).
  - Die Spalte `session_played` hängt am Ende von `library_cache_view`, damit
    sich die Nummern der anderen Spalten nicht verschieben (die gespeicherte
    Sortierung enthält eine). `WTrackTableViewHeader` stellt sie einmalig vor
    den Titel. Sortiert wird nach `played`, `SortColumnId::SessionPlayed` = 33.
- **Tabs Blend, Layer, Groove** (2026-12-28, `phrasepairs`, `RecommendationTab`):
  zwei *einzelne* Phrasen gleichzeitig, nicht die verschmolzenen Blöcke des
  ersten Tabs. Eine Zeile je Track mit dem besten Paar, „From" nennt die Phrase
  des laufenden Tracks; weitere passende Phrasen leuchten mit, die mit dem
  weißen Strich ist die, an der geladen wird.
  - *Ruhig*: Drums und Bass unter −24 LUFS, jeder Typ außer Trim. *Groove*: Typ
    Groove oder Drop mit Drums. *Beat*: Intro oder Outro mit Drums, nur als
    Unterlage in Layer, nicht im Tab Groove. Alles ab 16 Beats. Ohne Stems zählt der Typ.
  - Blend (ruhig + ruhig) und Groove (Groove + Groove) sortieren nach
    Klangfarbe, und zwar nach MERT, CLAP steht daneben. Layer (ruhig über
    Groove, Drop, Intro oder Outro mit Drums, je eine Gruppe pro Richtung) sortiert nach Tonart: Klangfarbe
    versagt da, weil die beiden Phrasen verschiedene Aufgaben haben.
  - Tonart = Korrelation der 24 Tonart-Werte ohne Drums, aus der Phrase (P),
    ersatzweise aus bis zu zwei Phrasen davor und danach (N), sonst unsicher
    (?). **Nie aus dem Gesamttrack** (Raik): Tracks ändern sich zu stark.
    Deshalb fehlt hier auch die Tonart-Spalte des Tracks.
  - Prozentwerte: besser als so viel Prozent einer Stichprobe aller Paare
    (je 200 Phrasen). Sortiert wird nach dem Rohwert, oben sind die
    Prozentwerte gleich.
  - „Live": nur die laufende Phrase und die kommenden. Standard ist aus, die
    Tabs sind zum Vorbereiten gedacht.
  - Prozentfeld mit − und + (Zehnerschritte, freie Eingabe, ab Werk 30 %): nur
    Phrasen, die in diesem Teil des neuen Tracks beginnen, von vorne gezählt
    (`PairLimits`). 100 % = ganzer Track.
  - „≥ 16" (ab Werk an): Phrasen unter 16 Beats zählen auf beiden Seiten nicht.
    Die Ränge beziehen sich immer auf die langen.
  - Gerechnet wird nur, solange einer der drei Tabs offen ist. Die Vektoren der
    Kandidaten werden einzeln gelesen und verworfen (`PhraseAtlas::compare()`).
  - Geprüft an Raiks Paaren: Hell Or Heaven ↔ Nero (Blend) 1/1, TECHY MF ↔ 2001
    (Groove) 2/2, A Bloody Beginning ↔ I Am Here (Layer) 2/3, Smoke ↔ Eyes On Me
    (Layer) 7/12; das erste Buildup von Smoke allein nur 17, seine Tonart ist
    kaum messbar.
- **Markierung im Phrasen-Streifen** (`phrasematchmarks`, alle Tabs): weißer
  Rahmen um die Phrase des laufenden Tracks, für die der Vorschlag gilt.
  Gestrichelt für den in der Liste ausgewählten, durchgezogen nach dem Laden
  auf ein Deck. Der durchgezogene bleibt, bis der Bezugstrack von allen Decks
  verschwunden ist oder für ihn ein anderer Vorschlag geladen wird.
- **Phrase selbst wählen:** Rechtsklick auf einen Block im Phrasen-Streifen
  (`toggleChosenPhrase()`), pinker Rahmen; noch ein Rechtsklick darauf hebt es
  auf. Alle vier Tabs suchen dann nur für diese Phrase, auch wenn sie kürzer als
  16 Beats oder schon vorbei ist („Live" ist so lange grau). In Outro → Intro
  ersetzt sie die Outros; ihr Rang bezieht sich auf dieselben Paare wie sonst
  (`setExtraSource()`). Ihr Deck bleibt der Bezug, auch wenn ein anderes führt.
  Auswerfen, Überladen oder Löschen der Phrase setzt die Wahl zurück.
- **Doppelklick in der Liste** lädt auf das erste stehende Deck, das nicht der
  Bezug ist; bei zwei sichtbaren Decks nur auf 1 oder 2. Gibt es keins, gilt
  Mixxx' Regel (erstes stehendes Deck). Die Trackliste ist unverändert.
- **Dial drücken** (`[Library],MoveFocus`): feste Reihenfolge Suchfeld →
  Seitenleiste → Trackliste → Empfehlungen (`moveFocusInLibrary()`), auch
  rückwärts. Der Dial-Knopf ist direkt auf `MoveFocus` gelegt und schickt
  beim Drücken den MIDI-Wert 127; das zählt als **ein** Schritt
  (`focusSteps()`). Früher wurden daraus 127 Tab-Tasten an Qt, deren Kette
  auch an Links und Knöpfen hält, daher das Springen. Ohne die Umrechnung
  liefe es bei vier Stationen rückwärts (127 mod 4 = 3). Ausgeblendetes und Abgeschaltetes wird übersprungen, z. B.
  das Suchfeld in Auto DJ. Die Tab-Taste geht weiter durch die Kette von Qt.
- **Ohne Intro** zählt der erste Groove-Block als Einstieg
  (`buildTargetBlocks()`), so wie ohne Outro der letzte als Ausstieg; der
  Tooltip sagt es.

**Abspielen hat Vorrang:** Lesen und Rechnen laufen in einem eigenen Thread mit
`QThread::IdlePriority` (unter Linux `SCHED_IDLE`). Alle Outro- mal
Intro-Phrasen werden einmal beim Start verglichen (183 × 113 in rund 0,16 s auf
dem G9), danach ist ein Trackwechsel nur Nachschlagen. Neu gerechnet wird, wenn
sich die Menge der Phrasen oder die Atlas-Datei ändert (alle 5 s geprüft, erst
15 s nach dem letzten Schreiben gelesen). Der Pitchfader ändert nur Filter und
Prozente.

**Dateien:** `src/library/recommendations/` (`phraseblocks` Blöcke und Filter,
`phraseatlas` Datei, Vektoren, Rangtabelle, `phrasethumbs`, `phraseatlasindex`
für das `!`, `recommendationworker` Thread, `recommendationservice`
Ausgang/Laden, `recommendationmodel` Zeilen, `phrasepreview` Vorhören),
`src/widget/wrecommendationpanel.{h,cpp}`,
`src/widget/wrecommendationtableview.{h,cpp}`, Skin-Knoten `<Recommendations>`,
Tests `src/test/recommendations_test.cpp`. Angefasst: `library`,
`librarycontrol`, `library_decl.h`, `legacyskinparser`, `skincontrols`,
`util/dnd` (`allowLoadToPlayer()` ist jetzt öffentlich), `enginemixer`,
`track.cpp`, `basetracktablemodel` (Haken), LateNight
`library.xml` (eigener Splitter, damit `librarySidebar_splitsize` gültig
bleibt), `toolbar.xml`, Stylesheets.

**Vielleicht später:** ein Schloss in der Kopfzeile, das den Ausgangs-Track
festhält; weitere Reiter (Breakdown-Tausch, Vocal-Overlays), dort evtl. CLAP alt.

### Engine/Library/Skin: Referenz-Hotcues und Tab „References" (2026-12-28)

Branch `feat/reference-hotcues`. Drei Dinge, die zusammengehören: ein eigener
Satz Hotcues **je Track-Paar**, eine echte **Richtung** an ETA Notes mit
Track-Bezug, und ein fünfter Tab im Empfehlungs-Panel, der alle Tracks zeigt,
die mit dem laufenden verbunden sind.

**Regeln (mit Raik festgelegt, nicht ohne Absprache ändern):**

- **8 Pads je Track und Partner:** 8 in A für B und 8 in B für A. Partner ist
  der Track auf dem anderen sichtbaren Deck (1↔2, 3↔4). Ohne Partner sind die
  Pads dunkel und tun nichts.
- **Ein Satz ist sichtbar, nie beide:** Pads, Hotcue-Knöpfe, Waveform und
  Übersicht zeigen den Satz, mit dem das Deck gerade arbeitet (`HotcueBank`).
- **Automatik:** Hat das Paar auf einem der beiden Tracks auch nur einen
  Referenz-Hotcue, schalten beim Laden **beide** Decks um, ebenso beim Setzen
  des ersten. Ein Paar ohne schaltet beide zurück. Von Hand geht es je Deck
  unabhängig: HOT CUE = normal, Shift+HOT CUE (Pad-Mode 5) = Referenz.
- **Knopf REF** rechts neben den Hotcues: grau = keine, weiß = vorhanden,
  pink = aktiv. Klick schaltet um. Am Controller blinkt dafür nichts.
- **Richtung einer Note:** Outgoing (►, aus diesem Track heraus), Incoming (◄, in
  diesen Track hinein) oder Other. Neue Notes: erste Trackhälfte Incoming, zweite
  Outgoing. Das Symbol wird gezeichnet und steht nicht mehr im Text; früher war
  es das erste Zeichen `>` oder `<`.
- **Tab „References (n)":** IN = kann auf den Track folgen, MISC, OUT = kann davor
  laufen. Eine Note auf einem der beiden Tracks genügt. Paare nur mit
  Referenz-Hotcues oder nur mit Text stehen unter MISC. n zählt jeden Track
  einmal. Kein Tempo-Filter. Ausgang ist der laufende Track, läuft nichts, der
  **zuletzt geladene** (anders als in den anderen Tabs).
- **Reference Note:** ein Text je Track, Partner und Rubrik, per Doppelklick in der
  Liste zu bearbeiten. Die ETA-Texte stehen dort absichtlich nicht. Fällt eine
  Rubrik weg, rückt ihr Text zu MISC; es verschwindet keiner.
- **Laden aus dem Tab** stellt das Deck auf den frühesten Referenz-Hotcue, sonst
  wie beim normalen Laden.

**Umsetzung:**

- **Persistenz:** Migration **v43** (`min_compatible="3"`): Spalte
  `track_notes.direction`, Tabellen `track_reference_cues` (wie `cues`, plus
  `ref_track_id`) und `track_reference_texts`. Eigene Tabelle statt einer Spalte
  in `cues`, damit eine ältere Version die Referenz-Hotcues nicht für normale hält.
- `Track` hält die Referenz-Cues in einer eigenen Liste; sie folgen einer
  Raster-Korrektur wie die normalen.
- `CueControl` hat je Deck: `reference_hotcues` (0/1, umschaltbar),
  `reference_hotcues_toggle` (für den Knopf im Skin), `reference_partner` (Track-ID
  oder −1), `reference_hotcues_available`, `reference_hotcues_status` (0 keine,
  1 vorhanden, 2 aktiv). Der Knopf braucht das eigene `_toggle`, weil ein
  `WPushButton` mit drei Zuständen sonst auch 2 in den Schalter schriebe.
  **Falle:** Ein `ControlObject` meldet seinem Besitzer nicht, was der Besitzer
  selbst setzt; deshalb ruft der Toggle `slotHotcueBankChanged()` direkt auf.
- `ReferenceHotcues` (gehört dem `PlayerManager`) kennt die Paare und schaltet um.
- **F2 gibt es in der Liste nicht:** Die Taste liegt auf `rate_perm_up` und kommt
  nie bei der Liste an.
- **Controller** (`~/mixxx-controllers`, eigenes Repo): Pad-Mode 5 ist jetzt der
  Referenz-Satz, die Tonhöhen-Pads samt Bereichswahl sind weg. `91 0F 7F` /
  `91 13 7F` (Deck B: `92`) schalten Pad-Mode und LED am Gerät um, ohne Echo und
  ohne Abfrage; das Skript merkt sich den Stand und stellt beim Start beide Seiten
  auf HOT CUE. Mit einer Version ohne die neuen Controls sind die Pads in Mode 5
  normale Hotcues.
- **Einmalige Umstellung der Daten:** `~/mixxx-drag-crash/referenz-migration.py`
  (nicht im Repo) setzt die Richtungen der alten Notes, nimmt die Pfeile aus den
  Texten und zieht zwei Hotcues um.

**Dateien:** `src/track/hotcuebank.h`, `src/mixer/referencehotcues.{h,cpp}`,
`src/library/dao/referencesdao.{h,cpp}`,
`src/library/recommendations/references.{h,cpp}`, Tests
`src/test/referencehotcues_test.cpp`. Angefasst: `cue`, `note`, `track`,
`cuedao`, `notesdao`, `trackdao`, `trackcollection`, `cuecontrol`,
`playermanager`, `waveformrendermarkbase`, `waveformwidgetrenderer`,
`waveformrendernotes`, `woverview`, `whotcuebutton`, `wnotemenupopup`,
`recommendationworker`, `recommendationservice`, `recommendationmodel`,
`wrecommendationpanel`, `wrecommendationtableview`, `tooltips.cpp`,
`mixxxdb.cpp`, `schema.xml`, LateNight `row_5_transportLoopJump.xml` und
Stylesheets.

### Library: Abgleich mit dem gemeinsamen Stand (2027-01-01)

Branch `feat/companion-sync`. Hält die Bibliothek mit dem Stand auf Raiks Server
gleich, damit Tracks auch in der Companion App und in weiteren Mixxx-Instanzen
vorbereitet werden können. Die Arbeit macht ein Programm außerhalb von Mixxx
(Repo `RaikCC/mixxx-companion`, `g9/abgleich.py`); Mixxx ruft es nur auf.

**Einschalten** (sonst ist nichts davon aktiv, auch kein Menüpunkt), in `mixxx.cfg`:

    [Companion]
    SyncCommand /home/…/mixxx-companion/g9/abgleich.py

Mixxx hängt immer `--mixxx-db <settingsPath>/mixxxdb.sqlite` an. Das Programm
lehnt eine Datenbank ab, für die es nicht eingestellt ist: Ein Dev-Build mit
eigenem Settings-Verzeichnis kann die echte nicht verwechseln.

| Wann | Was |
|---|---|
| Start, **vor** dem Öffnen der Datenbank (`CoreServices::initialize`) | `run()`: wartet; holt und schickt. Ohne Server nach 3 s weiter, hängt das Programm, nach 30 s |
| direkt nach dem `TrackCollectionManager` | `applyBeatgrids()` |
| Menü Bibliothek → „Sync Now" | `start()`: speichert die geladenen Tracks und schickt; Fremdes kommt erst beim nächsten Start, weil die Datenbank offen ist |
| Ende, **nach** dem Schließen der Datenbank (`finalize`) | `startDetached()`: ohne zu warten |

Sonst passiert nie etwas von selbst, also auch nichts während eines Sets.

**Raster sind die Ausnahme.** Hotcues, Loops und Notes müssen einem verschobenen
Raster folgen, und das kann nur Mixxx (`BeatFollow`). Das Programm schreibt
solche Raster deshalb nicht selbst, sondern als Auftrag in
`<settingsPath>/abgleich-raster.json`. `applyBeatgrids()` setzt Raster, Phrasen
und Downbeat als ein Paket und trägt `erledigt` erst ein, wenn das neue Raster
in der Datenbank steht. Die BPM-Sperre schützt hier nicht, sie gehört zum Paket.

Die letzte Zeile der Ausgabe ist JSON: `status` (`ok`/`offline`/`fehler`),
`meldung` (wird beim Start gezeigt, falls nicht leer) und `bericht` (nur nach
„Sync Now"). Das Fenster ist nicht modal; „offline" schließt sich nach 15 s.

Dateien: `src/companion/companionsync.{h,cpp}`, Aufrufe in `src/coreservices.{h,cpp}`,
Fenster in `src/mixxxmainwindow.{h,cpp}`, Menüpunkt in `src/widget/wmainmenubar.{h,cpp}`.
Test: `companionsync_test.cpp`.

### Dev-only (nicht feature-relevant)

- **WSL-Guard** in `CMakeLists.txt` (~Z. 212): Upstreams `FATAL_ERROR` bei
  WSL-Erkennung auf `if(FALSE)` gepatcht. Nur nötig, solange auf der
  Windows-Maschine in WSL gebaut wird. Bei Rebase-Konflikt: einfach neu anwenden
  (oder weglassen, wenn nur noch nativ auf Linux gebaut wird).
- Test-Notes „Stacking-Test 1–4" in der WSL-Dev-DB — bewusst behalten als
  Stacking-Regressionscheck (nur lokale DB, nicht im Repo).

## 4. Tragende Entscheidungen (nicht ohne Grund ändern)

1. **DB bleibt rückwärtskompatibel:** Migration v40 hat `min_compatible="3"` —
   die offizielle 2.6.0-beta öffnet die DB weiterhin und ignoriert `track_notes`.
   Wichtig, weil Raiks produktive Windows-Installation sich die DB mit der
   offiziellen Beta teilen kann.
2. **Keine Farb-Spalte in der DB.** Farben sind globale Per-Deck-Settings (§9)
   und werden zur Render-Zeit aufgelöst (`schemeForNote`).
3. **`position` = Engine-Sample-Position** wie bei Cues (Frames × 2), gleiche
   Einheit wie der restliche Engine-Code.
4. **Settings via Factory-Singleton, Pull-per-Frame:** `WaveformRenderNotes`
   liest die Settings jeden Frame aus `WaveformWidgetFactory`
   (`refreshSettings()`), keine per-Instanz-Slots/Signale. Bewusst so: das
   untilMark-connect-Muster wäre ~27× Boilerplate gewesen; Pull ist billig, die
   Waveform rendert ohnehin durchgehend, Apply wirkt im nächsten Frame.
   Persistenz: Config-Gruppe `[EtaNotes]` in `mixxx.cfg`.
5. **Countdown floort** (zeigt 0 im letzten angefangenen Takt) — bewusst
   abweichend von Mixxx' until-mark, das auf den nächsten Beat rundet
   (Raiks Wunsch).
6. **GL-Kontext-Regel:** Textur-Erzeugung/-Zerstörung nur in `update()` (wird aus
   `paintGL()` gerufen), **nie** in `preprocess()`. Wer hier refactort, holt sich
   sonst GL-Crashes.
7. **Nur der allshader-/Legacy-Skin-Pfad** rendert Notes. Der QML-Waveform-Pfad
   ist ein separater CMake-Block und bewusst (noch) nicht angebunden.
8. **Bewusste Abweichungen von KONZEPT.md:** Countdown kann Takte **und** Zeit
   zeigen (umschaltbar, Spec sah nur Takte vor); Nachleuchten-Opacity 0.6–0.7
   statt 0.25–0.33 (0.3 war unlesbar); Live-Bars wrappen auf feste Breite statt
   zu elidieren (§10-Verhalten, nach Zwischenschritt mit Eliding).
9. **Keine Phrasen-Anzeige über ein festes Beat-Raster.** Am 2026-09-18 gebaut
   und von Raik noch am selben Abend verworfen: ein Phrasen-Anker pro Track,
   daraus alle 32 Beats eine pinke Linie (Technik wie beim Downbeat). Auf echten
   Tracks passt das nur an einem Ende. Einschübe von 4 oder 16 Beats, Breaks und
   Übergänge verschieben die Phase, und ein einzelner Anker mit fester Periode
   kann das grundsätzlich nicht abbilden. Beim Downbeat (Periode 4) ist dasselbe
   Prinzip unkritisch. **Nicht erneut vorschlagen.** Falls Raik das Thema selbst
   aufbringt, bräuchte es Phrasenmarken pro Abschnitt (jede gilt ab ihrer
   Position). Der Code wurde gelöscht und war nie in `eta-notes`.
   Genau diese Variante hat Raik am 2026-12-08 selbst beauftragt, siehe
   „Phrasen" in Abschnitt 3: von Hand gesetzte Abschnitte mit eigenem Anfang
   und eigener Länge. Das feste Raster bleibt verworfen.

## 5. Rebase-Leitfaden

Ziel: irgendwann auf **2.6.0 stable** (Upstream-Branch `2.6` bzw. Release-Tag).

```bash
git fetch upstream
git rebase upstream/2.6        # oder: git rebase <release-tag>
```

Danach prüfen:

1. **Schema-Kollision:** Hat Upstream inzwischen selbst eine Migration v40
   vergeben? Dann unsere auf v41 umziehen (`res/schema.xml` +
   `kRequiredSchemaVersion` + bestehende Dev-DBs beachten).
2. **`digitsrenderer.{h,cpp}`:** unsere Erweiterungen sind additiv mit
   Default-Argumenten — Upstream-Änderungen dort sorgfältig mergen, der
   Until-Mark-Look darf sich nicht ändern.
3. **`CMakeLists.txt`:** es gibt **zwei** Waveform-Quellblöcke (mixxx-lib und
   QML); unsere Dateien gehören nur in den ersten. WSL-Guard-Patch neu bewerten.
4. **ctor-Signaturen:** `TrackDAO` (Params `NotesDAO&`, `PhrasesDAO&`) und `WWaveformViewer`
   (Param `PlayerManager*`) — Aufrufer in `TrackCollection`, `LibraryScanner`,
   `legacyskinparser.cpp` mitziehen, falls Upstream dort umgebaut hat.
5. Build + `mixxx-test` (`-j6`!) + GUI-Smoke (Track laden, Note anlegen,
   abspielen → Live-ETA sichtbar).

## 6. Bauen, Testen, Starten

**Linux nativ** (z. B. Ubuntu Studio 26.04, Raiks Zielrechner):

```bash
tools/debian_buildenv.sh setup      # Build-Deps (ninja-build ggf. manuell nach)
mkdir -p build && cd build && cmake -G Ninja .. && ninja mixxx
./mixxx --resourcePath ../res
ninja -j6 mixxx-test && ./mixxx-test    # -j6: volle Parallelität → OOM
```

- DB/Settings unter `~/.mixxx/` (`mixxxdb.sqlite`, `mixxx.cfg` mit `[EtaNotes]`).
  Erster Fork-Start migriert eine ältere DB automatisch auf den aktuellen Stand
  (v39 → v40 `track_notes`, v40 → v41 `downbeat_position`,
  v41 → v42 `track_phrases`, v42 → v43 Referenzen zwischen Tracks,
  v43 → v44 `library.replaygain_offset`).
- Headless-Tests: `QT_QPA_PLATFORM=offscreen ./mixxx-test --gtest_filter=…`,
  komplett: `QT_QPA_PLATFORM=offscreen ctest --output-on-failure` (~20 min,
  1232 Tests).
- **Keine bekannten Wackeltests mehr (seit 2026-12-28).** Fällt ein Test durch,
  ist das ernst zu nehmen. Bis dahin gab es drei, die Ursachen:
  - `StemControlTest` `StemCount`/`StemColor` (Lade-Timeout, danach SEGFAULT;
    40 Läufe: 25 Abstürze, 7 Fehlschläge). Zwei Fehler übereinander. Im Test:
    `QCoreApplication::processEvents(…, maxtime)` wartet nicht auf Ereignisse,
    die „10 s" Wartezeit waren gemessen 7 ms (jetzt `QTest::qWaitFor`;
    Upstream hat es in `12c4fb7af5` umfassender gelöst, beim Rebase deren
    Fassung nehmen). In Mixxx selbst: Beim Beenden wurden die Controls eines
    Decks gelöscht, bevor dessen Lade-Thread gestoppt war, siehe Abschnitt 3
    „Beenden während des Ladens".
  - `EngineSyncTest.ImplicitLeaderToInternalClock` (etwa jeder zweite bis
    dritte Lauf) durch die parallele Deck-Verarbeitung, siehe Abschnitt 3
    „Patch B", Sync-Anforderungen.
  - `SoundSourceProxyTest.openEmptyFile` (immer, Exit 130): Der Test legte seine
    Dateien mit relativem Pfad an, Tracks brauchen einen absoluten. Aus
    Upstream vorgezogen (`95ec577cbb`).
- **Komplettlauf nur über `ctest`, nicht als ein `./mixxx-test`-Prozess**
  (gemessen 2026-09-18, Debug-Build). Als Einzelprozess scheitern die vier
  `ControllerScriptEngineLegacyTimerTest.beginTimer_singleShotTimer*`, die
  einzeln bestehen. Das ist Upstream-Verhalten und hat nichts mit dem Fork zu
  tun. `ctest` startet jeden Test in einem eigenen Prozess und umgeht das.
  **Exit 130 heißt immer: ein `DEBUG_ASSERT` hat angeschlagen** (er beendet
  den Prozess per SIGINT), nicht „jemand hat abgebrochen". Die Shell, die
  `./mixxx-test` gestartet hat, bricht dabei den Rest ihrer Befehlskette mit
  ab — eine angehängte Auswertung (`…; grep …`) läuft nicht mehr und es sieht
  aus, als sei der Lauf von außen unterbrochen worden. Deshalb in eine
  Subshell mit Ausgabe in eine Datei: `(./mixxx-test … > log 2>&1; echo
  "exit $?" >> log)`, danach im Log nach `DEBUG ASSERT` suchen (2026-12-12:
  zweimal darauf hereingefallen).

**GUI-Smoke-Test, ohne Raiks laufende Session zu stören.** Raik hat oft sein
produktives Mixxx offen (Inpulse, JACK). Eine zweite Instanz auf seinem Desktop
würde um Audiogerät und Controller konkurrieren und Fenster aufpoppen lassen.
Xvfb und xdotool sind nicht installiert (apt nur nach Absprache). Dieser Weg
braucht nichts davon und wurde am 2026-09-18 erprobt:

1. **Eigenes Settings-Verzeichnis:** Kopie von `~/.mixxx`. Die DB per SQLite-Backup
   kopieren (`src.backup(dst)` in Python), weil sie im Betrieb offen ist. In
   `mixxx.cfg` unter `[Controller]` alle Geräte auf `0` setzen und eine leere
   `soundconfig.xml` (ohne `<SoundDevice>`) hinterlegen.
2. **Verschachteltes KWin im virtuellen Framebuffer**, mit eigener D-Bus-Session
   (Pflicht, sonst kollidiert es mit Raiks KWin):

   ```bash
   env -u DISPLAY WAYLAND_DISPLAY=wayland-smoke XDG_CONFIG_HOME=<leeres-verz> \
     dbus-run-session -- kwin_wayland --virtual \
     --xwayland --width 1920 --height 1080 --socket wayland-smoke \
     --no-lockscreen --no-global-shortcuts --exit-with-session ./session.sh
   ```

   **Seit Plasma 6.6 zwingend (gefunden 2026-12-08):** KWin fragt für
   XTest-Eingaben aus Xwayland um Erlaubnis („Kontrolle über Eingabegeräte").
   Zwei Dinge gehören deshalb dazu, sonst landet dieser Dialog auf Raiks
   **echtem** Desktop und die Klicks kommen nie an:

   - `XDG_CONFIG_HOME` auf ein eigenes Verzeichnis mit einer `kwinrc`, die
     `[Xwayland]` / `XwaylandEisNoPrompt=true` enthält. Das schaltet die Abfrage
     nur für die verschachtelte Instanz ab, Raiks `~/.config/kwinrc` bleibt
     unberührt.
   - `WAYLAND_DISPLAY=wayland-smoke` schon für `dbus-run-session` setzen (nicht
     entfernen). Der Portal-Prozess der Test-Sitzung erbt seine Umgebung vom
     D-Bus-Daemon; ohne die Variable fällt Qt auf `wayland-0` zurück, also auf
     Raiks Sitzung. `--virtual` sorgt dafür, dass KWin selbst die Variable
     nicht als Aufforderung versteht, sich dort einzuhängen.

   Probe vor dem ersten Klick: Mauszeiger per `XTestFakeMotionEvent` bewegen
   und mit `XQueryPointer` nachlesen. Bleibt er stehen, wartet irgendwo ein
   Dialog.

   `session.sh` startet Mixxx auf dem inneren Xwayland (war `:1`) und sperrt
   Audio komplett ab:

   ```bash
   exec env QT_QPA_PLATFORM=xcb ALSA_CONFIG_PATH=/pfad/leere-datei \
     PIPEWIRE_REMOTE=none PULSE_SERVER=unix:/nonexistent JACK_NO_START_SERVER=1 \
     ./mixxx --resourcePath ../res --settingsPath <kopie> "<track>"
   ```

   Ein Track als Argument landet direkt in Deck 1. Die allshader-Waveform
   rendert dort per Software-GL korrekt.
3. **Dialog „Keine Ausgabegeräte"** bestätigen: Klick auf „Weiter" (im Dialog
   etwa bei 117,145; Enter allein kam 2026-12-08 nicht an).
4. **Screenshot:** `DISPLAY=:1 import -window <id> shot.png` (ImageMagick,
   Fenster-ID aus `xwininfo -root -tree`). Menüs und Popups sind eigene
   X-Fenster und fehlen im Bild des Hauptfensters; sie tauchen in der
   `xwininfo`-Liste auf und lassen sich einzeln aufnehmen. Das Bild zeigt Fensterkoordinaten.
   Für Klicks den Fenster-Offset aus `xwininfo` addieren (war `+0+34`).
5. **Klicks und Tasten** per XTest über Python-ctypes, ohne Zusatzpakete:

   ```python
   import ctypes
   x11 = ctypes.CDLL("libX11.so.6"); xt = ctypes.CDLL("libXtst.so.6")
   x11.XOpenDisplay.restype = ctypes.c_void_p
   d = ctypes.c_void_p(x11.XOpenDisplay(b":1"))
   xt.XTestFakeMotionEvent(d, -1, x, y, 0)
   xt.XTestFakeButtonEvent(d, 1, 1, 0); xt.XTestFakeButtonEvent(d, 1, 0, 0)
   x11.XFlush(d)
   # Tasten: kc = x11.XKeysymToKeycode(d, x11.XStringToKeysym(b"Return")),
   # dann XTestFakeKeyEvent(d, kc, 1, 0) / (d, kc, 0, 0)
   ```

6. **Beenden mit Ctrl+Q:** Mixxx schreibt dabei die DB sauber, das virtuelle KWin
   endet mit ihm. Spielt noch ein Deck, fragt Mixxx vorher nach und bleibt
   offen — erst alle Decks stoppen, oder den Prozess per `kill` beenden. Danach lassen sich die Ergebnisse in der DB-Kopie prüfen.

Das ersetzt Raiks eigene Sichtprüfung nicht (siehe `CLAUDE.md`), fängt aber grobe
Fehler ab, bevor er sie zu sehen bekommt.

Fertige Hilfsskripte dafür liegen seit 2026-12-10 außerhalb des Repos in
`~/mixxx-drag-crash/gui-test/` (`start.sh`, `ready.sh`, `xt.py`, `shot.sh`,
`stop.sh`, dazu ein README). Die Daten (Settings-Kopie, Screenshots) gehören
in ein Wegwerf-Verzeichnis, das man als `SMOKE` übergibt.

**Grenze dieses Tests:** Die Test-Instanz läuft über Xwayland
(`QT_QPA_PLATFORM=xcb`, weil XTest nur X-Clients erreicht), Raiks Mixxx nativ
unter Wayland. Alles, was davon abhängt, an welches Fenster Maus-Events gehen
oder welcher Zeiger gezeigt wird — vor allem rund um die eingebetteten
OpenGL-Fenster der Waveforms —, kann sich bei ihm anders verhalten. Zweimal so
passiert am 2026-12-10 (Mauszeiger über Phrasen, hängender Zug am
Phrasen-Streifen). Solche Fälle als „bei mir unter X11 geprüft, unter Wayland
offen" melden.

**WSL-Besonderheiten** (nur Windows-Dev-Maschine): Distro `Ubuntu-24.04` explizit
angeben (Default ist `docker-desktop`), Start mit `QT_QPA_PLATFORM=xcb`
(Wayland-Plugin fehlt, WSLg liefert X11), kein Audio (ALSA/JACK-Warnungen normal),
WSL-Guard-Patch nötig (Abschnitt 3).

## 7. CI, Installer, Releases

- **`develop.yml`** (Caller für `build.yml`, volle Matrix: Linux DEB 24.04 /
  macOS / Windows MSI x64+arm64) ist **im Repo deaktiviert**
  (`disabled_manually`, geprüft 2026-09-06). Ein Push löst also keinen Build mehr
  aus. Wer die Matrix braucht, muss den Workflow in den GitHub-Einstellungen erst
  wieder aktivieren; danach triggert er wieder auf **jeden** Push.
- **Windows-MSI:** aus der vollen Matrix; **unsigniert** (keine Signing-Secrets im
  Fork → SmartScreen-Warnung, trotzdem installierbar).
- **DEB für Ubuntu Studio 26.04:** eigener Workflow **`deb-only.yml`**
  (`workflow_dispatch`-only, Runner `ubuntu-26.04`, ohne Test-Gate, mit
  `-DWARNINGS_FATAL=OFF`). Grund: ein 24.04-DEB installiert sich auf 26.04
  **nicht** (neue Sonames: ffmpeg 8, Qt 6.10; die `*-private-abi (= x)`-Deps sind
  exakt gepinnt → nach Qt-Point-Update auf dem Zielsystem neu bauen).
  Anstoßen: `gh workflow run deb-only.yml -R RaikCC/mixxx --ref eta-notes`.
- **DEB lokal bauen — für Raiks eigenen Rechner der deutlich schnellere Weg.**
  Der Fork hat kein `debian/`-Verzeichnis, gepackt wird mit **CPack**, also genau
  dem, was `deb-only.yml` auch tut. Gemessen 2026-09-06 auf dem G9 (i5-12400,
  12 Threads): **9,3 min** Build + ~1 min `cpack` gegen **41–109 min** (Median
  ~90) für die letzten sieben CI-Läufe. Alle Optionen des Workflows lassen sich
  hier konfigurieren, `QML=ON` eingeschlossen.

  ```bash
  cmake -S . -B build-deb -G Ninja <Flags aus deb-only.yml>   # RelWithDebInfo, QML=ON, BULK=ON …
  cmake --build build-deb && (cd build-deb && cpack -G DEB)
  sudo apt-get install -y --reinstall ./build-deb/mixxx-*.deb
  ```

  Zwei Fallen: CPack leitet die Paketversion aus dem **Tag** ab, nicht aus
  `git describe` → sie ist identisch mit der installierten, ein `apt-get install`
  ohne **`--reinstall`** tut deshalb nichts. Und die Abhängigkeiten entstehen aus
  dem, was auf *dieser* Maschine gelinkt wurde — für fremde Rechner (T440s, W541)
  bleibt der CI-Build die sicherere Quelle. Ein eigenes Build-Verzeichnis nehmen,
  damit das schnelle Debug-Verzeichnis für die Entwicklung erhalten bleibt.
- **Artifact-Download-Falle:** Artifacts werden mit `archive: false` hochgeladen →
  der `/artifacts/<id>/zip`-API-Endpoint liefert die **rohe Datei** (MSI/DEB),
  kein Zip. `gh run download` und Entpacken scheitern daher.
- **Anonyme Download-Links** (für andere Rechner ohne `gh`-Auth): GitHub-**Release**
  anlegen — `gh release create <tag> -R RaikCC/mixxx --target eta-notes <datei>`.
  Beispiel: Tag `ubuntu2604-ea41d16da7`.
- **DB-Schutz Windows:** Fork-MSI und offizielle Beta teilen sich
  `%LOCALAPPDATA%\Mixxx\`. Dank `min_compatible="3"` sperrt die Migration die Beta
  nicht mehr aus; DB-Backup vor Fork-Erststart trotzdem empfohlen.

## 8. Bekannte Fallen (Kurzliste)

- `mixxx-test` nur mit `ninja -j6` (OOM bei voller Parallelität; `ninja mixxx` ok).
- Ein neues Signal in einem Header, eingefügt **während** ein Build läuft,
  führt zu `mold: undefined symbol Track::…Changed()`. Der moc-Code wird zwar
  neu erzeugt, das `.cpp` mit `#include "moc_….cpp"` aber nicht neu übersetzt.
  Einfach `ninja` noch einmal laufen lassen.
- `NotePointer` hat kein `operator=(nullptr_t)` → mit `.reset()` leeren.
- `QTextDocument::setTextWidth(-1)` heißt **nicht** „kein Umbruch" (fällt auf
  Default-Page-Size zurück) → für no-wrap große feste Breite setzen,
  Content-Breite via `idealWidth()`.
- `LibraryScanner` hat **eigene** DAO-Instanzen — neue DAOs dort separat
  verdrahten **und** initialisieren (vergessenes `initialize()` war ein echter Bug).
- `-R RaikCC/mixxx` bei `gh` trotzdem immer mitgeben: hier zeigt `origin` zwar
  schon auf RaikCC, auf der WSL-Maschine aber auf Upstream (Abschnitt 2).
- Push + zusätzliches `gh workflow run` = **zwei** Builds; eins canceln.
- Commit-Messages mit Apostroph/Klammern brechen `wsl bash -lc '…'`-Quoting →
  Message in Datei schreiben, `git commit -F <datei>`.

## 9. Offene Punkte

1. **QML-Waveform-Pfad:** `waveformrendernotes` ist nicht im QML-CMake-Block;
   bräuchte QML-Wrapper/Factory + Update-Hook über QSG statt `paintGL()`. Nur
   nötig, falls QML-Skins genutzt werden — Legacy-XML-Skins (aktueller Pfad)
   funktionieren vollständig.
2. **Rebase auf 2.6.0 stable** (Abschnitt 5), wenn Upstream released hat.

## 10. Pflege dieses Dokuments

Bei **strukturellen** Änderungen mitziehen: neue/weitere modifizierte
Upstream-Dateien (Tabellen in Abschnitt 3), neue tragende Entscheidungen
(Abschnitt 4), CI-Änderungen (Abschnitt 7). Feinschliff und Bugfix-Historie
gehören **nicht** hierher — dafür gibt es `git log`.
