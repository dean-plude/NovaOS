# LuceOS — M9 / M10: Theme Manager, MSStyles+ e Window Geometry

**Specificazione tecnica v1.0 — 1 dicembre 2026**  
**Destinazione:** `docs/luceos/M9_M10_THEME_MANAGER.md`  
**Stato:** proposta implementativa; nessun gate dichiarato superato.  
**Dipendenza:** `M8_MSSTYLES_THEME_ENGINE.md`, gate `G-MSSTYLE-ORIGINAL`.  
**Successori:** M11 Material Engine; M12 animazioni e consolidamento.

## 0. Decisione architetturale

Estendere il motore esistente, non sostituirlo. `.msstyles` rimane il formato binario canonico degli stili visuali; `.theme` è il manifesto INI della personalizzazione; `.themepack` è il contenitore CAB distribuibile. Le estensioni LuceOS devono essere distinguibili dai campi Microsoft. JSON è ammesso per authoring offline, non come secondo motore runtime.

Tutta la gestione dei temi, il parsing, la decodifica degli asset e la risoluzione delle proprietà avvengono in Ring 3. Il kernel non interpreta pacchetti o temi. Il compositor già migrato in M7 è l'unico responsabile della composizione delle finestre. Nessun nuovo compositor e nessuna modifica dell'ABI Win32 per introdurre estetica proprietaria.

```text
.theme / .themepack → Theme Manager (Ring 3) → validazione e staging
                                        ↓
                              snapshot per utente
             ┌───────────┬──────────────┼──────────────┐
          UXTheme    Icon Resolver   Wallpaper     Colors / cursori / audio
             ↓           ↓              ↓              ↓
        USER32 /     Shell32 /      Explorer      API Win32 / shell
        COMCTL32     Explorer / Dock
             └───────────────────┬─────────────────────┘
                          WM Ring 3 (M10)
```

## 1. Baseline da registrare prima delle modifiche

| Componente | Evidenza sul branch main | Limite da risolvere |
|---|---|---|
| UXTheme | `userland/uxtheme/theme_model.c`, `theme_api.c`, `theme_draw.c`, `theme_session.c` | Validazione completa e interoperabilità con fixture Microsoft da provare |
| Selezione | `NovaApplyTheme`, registro `HKCU\Software\LuceOS\VisualStyles`, generazione e `WM_THEMECHANGED` | Coordinamento atomico con gli altri componenti |
| Settings | `userland/programs/settings_personalization.h` | Selezioni separate di sfondo e visual style; aggiungere catalogo temi completi |
| Icone | `userland/programs/explorer/icon_set.c`, `userland/programs/fileexplorer/icons.c` | Set a nomi fissi; unificare resolver e image list |
| Shell32 | `userland/shell32/icons.c` | Image list di sistema disegnate nel codice |
| Fallback storico | `kernel/apps/iconset.c` | Non estendere il parsing kernel; mantenere solo recovery se necessario |
| Authoring | `tools/msstylec/msstylec.py`, `tests/tools/test_msstylec.py` | Completare schema privato, round trip e validazione |
| Aqua | `themes/aqua/theme.json`, `Aqua.msstyles` | Fixture BUTTON, non tema completo; non dichiararne l'installabilità |
| WM | `userland/programs/nova-wm/theme_frame.c`, `theme_frame_dc.c` | Geometria condivisa, clipping, hit test e ombre M10 |

Registrare SHA del commit, configurazione build, risultati M7 e M8, fixture legittime, screenshot e log. Se `G-MSSTYLE-ORIGINAL` non è PASS, non attivare estensioni MSStyles+; possono proseguire solo attività indipendenti (parser manifesto, corpus sintetico, audit icon pack) senza aggirare il gate. Non modificare la fixture originale Microsoft e non distribuirla senza autorizzazione.

# M9 — MSStyles+, Theme Manager e personalizzazione completa

## M9.1 — Estensione binaria MSStyles+

Conservare il profilo moderno standard (marker PACKTHEM_VERSION 4, secondo M8), la property resolution classe/parte/stato e il caricamento PE resource-only. Nessun codice del tema viene eseguito. Non riutilizzare ID Microsoft per proprietà private.

Usare `RT_RCDATA:LUCEOS_MSSTYLE_EXTENSIONS` come proposto in M8. Prima di congelare lo schema verificare collisioni, versione, layout e compatibilità. Header little-endian di 40 byte: magic `LUCEMSX\0` (8), major/minor u16, header size u32, total size u64, directory offset u64, section count u32, flags u32. Entry directory 32 byte: kind/flags u32, offset/length u64, count/recordSize u32. Offset relativi alla risorsa, allineamento 8, padding zero.

| Kind | Contenuto |
|---|---|
| 1 STRINGS | Stringhe con lunghezza esplicita, Unicode valido |
| 2 VARIANT_MAP | Mapping semantico Light/Dark → variante standard e override |
| 3 GEOMETRY | Proprietà M10 |
| 4 MATERIALS | Riservato per M11 |
| 5 SHADOWS | Proprietà M10 |
| 6 ANIMATIONS | Riservato per M12 |
| 7 DESKTOP_ROLES | Ruoli shell con namespace privato |

Chiave tipizzata `(variantId, roleId, partId, stateId, propertyId)`. Rifiutare duplicati e riferimenti fuori range; controllare overflow, sovrapposizioni, tipi, enum, quantità e flag REQUIRED. Unknown optional section ben formata: ignorare. Major sconosciuta o REQUIRED sconosciuta: niente estensioni; fallback standard solo se validato e comunicato. Risorsa corrotta: rifiutare il candidato. Nessun puntatore, script, shader arbitrario o DLL eseguibile.

Geometria Q16.16 DIP, opacità UNORM16, colore ARGB32 straight nel modello e conversione esplicita a premoltiplicato nel renderer. Specificare rounding, endianess, range e fallback per proprietà. Conservare decoder e corpus M8 senza modificare il significato delle proprietà standard.

## M9.2 — Light, Dark, Automatic e accent color

Un singolo `.msstyles` nativo contiene entrambe le modalità e asset condivisi. La mappa privata non presume che un tema Windows originale abbia varianti chiamate Light/Dark. Se non supporta la modalità richiesta, mostrare il limite e selezionare un default valido, senza inversione automatica dei colori.

Persistenza per utente: mode Light/Dark/Automatic, preferenze shell/app, accent predefinito o override utente. Automatic segue inizialmente la preferenza di sistema, non un orario implicito. Integrare `AppsUseLightTheme` e `SystemUsesLightTheme` come proiezioni compatibili, evitando stati divergenti.

Precedenza: accessibilità e high contrast > override espliciti utente ammessi > proprietà del tema risolto > baseline/fallback. Per app con custom rendering non promettere la sostituzione dei colori proprietari. `GetThemeColor` rimane per proprietà di parte/stato; `GetSysColor`, `GetSysColorBrush`, API DWM e UISettings devono leggere valori coerenti quando applicabile, non restituire successo fittizio. Non cambiare il formato COLORREF Win32 (00BBGGRR). Distinguere palette semantica da valori RGB e colore di accento.

Completare `msstylec` e inspector: output deterministico, schema documentato, compilazione fixture Light/Dark, diagnostica ID sconosciuti, round trip semantico, verifica asset e licenze. Aqua diventa un candidato completo solo dopo test reali; la fixture BUTTON esistente resta un test minimo.

## M9.3 — Theme Manager e supporto `.theme`

Realizzare un modello immutabile `ResolvedThemeProfile` (nome progettuale) con ID, provenienza, versione, generation, visual style e selettori, mode, accent, palette, icon set e override desktop, wallpaper, cursori e suoni. Il parser INI non disegna e non introduce un secondo resolver visuale.

### Compatibilità manifesto

| Sezione | Trattamento |
|---|---|
| `[Theme]` | Nome, immagine anteprima; riferimenti localizzati risolti solo da risorse dati consentite |
| `[VisualStyles]` | Sezione obbligatoria nel profilo Windows; Path opzionale, ColorStyle, Size |
| `[Control Panel\\Desktop]` | Wallpaper, posizione, tile; validare modalità e decoder disponibili |
| `[Control Panel\\Colors]` | RGB classici, senza sovrascrivere arbitrariamente uno stile attivo |
| `[Metrics]` | Metriche legacy: validare layout documentato o segnalare non supportato |
| `[CLSID\\{...}\\DefaultIcon]` | Allowlist Computer, Documents, Network, Recycle Bin full/empty |
| `[Control Panel\\Cursors]` | Ruoli cursore, file .cur/.ani validati |
| `[Slideshow]` | Elenco immagini e timer; niente feed remoto automatico |
| `[Sounds]` / `[AppEvents\\...]` | Schemi/eventi noti e WAV locali |
| `[MasterThemeSelector]` | Compatibilità metadati |
| `[boot]` | Non eseguire screen saver o comandi importati; segnalare non supportato |
| `[LuceOS]`, `[LuceOS.IconOverrides]` | Estensione nativa versionata, mai interpretata come standard Microsoft |

Parser bounded, case-insensitive per sezioni/chiavi Windows; BOM UTF-16LE e UTF-8, ANSI legacy solo con code page esplicita verificata. Gestire CRLF/LF, commenti, stringhe, duplicati critici, numeri fuori range e percorsi con virgole; definire comportamento deterministico per chiavi duplicate. Conservare chiavi sconosciute per round trip solo come dati inerti. Nessuna espansione ambiente arbitraria: allowlist `%SystemRoot%`, `%WinDir%`, `%ResourceDir%` e variabili documentate dopo validazione. Non seguire UNC, URL, device paths o reparse point durante l'import.

### Esempio nativo (proposta)

```ini
[Theme]
DisplayName=Aqua

[VisualStyles]
Path=Aqua.msstyles
ColorStyle=NormalColor
Size=NormalSize

[Control Panel\Desktop]
Wallpaper=DesktopBackground\Ocean-Waves.png
WallpaperStyle=10
TileWallpaper=0

[CLSID\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\DefaultIcon]
DefaultValue=Icons\this-pc.ico

[MasterThemeSelector]
MTSM=DABJDKT

[LuceOS]
SchemaVersion=1
Mode=Light
AccentColor=#0860F2
IconSet=Icons
```

Questo esempio è un profilo LuceOS, non una garanzia che Windows accetti un visual style nativo o le sezioni private. Per export Windows usare soltanto campi/asset documentati e risorse Windows già disponibili nel sistema di destinazione. Non aggiungere Colors/Metrics in conflitto con un Visual Style attivo.

## M9.4 — Icon Theme Engine globale (obbligatorio)

### Obiettivo

Le icone non sono un'aggiunta opzionale: un tema completo deve poter cambiare desktop, Explorer, cartelle, file, dispositivi, icone di sistema, applicazioni integrate, dock/taskbar e glyph UI. Conservare i 17 nomi legacy Beam e il supporto ai pack esistenti in `C:\Windows\Web\Icons\<nome>`. Migrare la risoluzione in Ring 3 senza duplicare immagini e logica tra processi.

### Ruoli canonici proposti

| Namespace | Ruoli esemplificativi |
|---|---|
| Apps | terminal, file-explorer, settings, notepad, calendar, web, app-store, photos, install-novaos, welcome |
| Folders | folder, folder-documents, folder-downloads, folder-pictures, folder-projects |
| Desktop | this-pc, network, recycle-bin-empty, recycle-bin-full, user-files |
| FileTypes | file, text, pdf, archive, image, audio, video, executable, dll |
| Devices | drive, removable-drive, usb, printer, display |
| System | info, warning, error, question, shield |
| Glyphs | back, forward, search, close, minimize, maximize, menu, chevron |
| Taskbar | start, network, volume, battery, notifications, indicator |

I nomi dei nuovi ruoli sono proposti, non già esistenti. Definire un catalogo stabile con ID, dimensioni consigliate, tipo bitmap/glyph, stati e mapping legacy. Alias legacy piatti devono risolvere senza conversione preventiva. Glyph non equivale a icona applicativa: il resolver può fornire asset monochrome tintabili solo per ruoli dichiarati; preservare contrasto e semantica.

### Struttura di un tema nativo

```text
Aqua/
  Aqua.theme
  Aqua.msstyles
  DesktopBackground/Ocean-Waves.png
  Icons/
    Apps/terminal.ico
    Folders/folder.ico
    Desktop/this-pc.ico
    FileTypes/pdf.ico
    Devices/drive.ico
    System/warning.ico
    Glyphs/back.svg
    Taskbar/start.ico
  Arrow.cur
  Alert.wav
  LICENSES/
```

Questa è la struttura logica del tema nativo; il profilo CAB Windows usa il layout documentato. Non richiedere ai pack Beam legacy di adottare le sottocartelle.

### Formati e risoluzione

- `.ico` multi-size: selezionare la variante più adatta alla dimensione fisica richiesta, con alpha corretto; validare offset, count, pixel format e payload PNG/DIB.
- `.png`: decode bounded, alpha, scaling ad alta qualità; non presumere che tutti i decoder siano già presenti.
- `.svg`: estensione nativa, subordinata a renderer vettoriale sicuro e testato; niente script, risorse esterne, entity expansion, font remoti o riferimenti di rete. Se non pronto, segnalare e usare fallback raster; non marcare supporto SVG PASS prima del test.
- Icone da PE (DLL/EXE) referenziate da `.theme` originale: leggere solo risorse icon/group-icon come dati, con path autorizzati e index/resource ID verificati. Non eseguire o caricare codice; non accettare PE arbitrari nel CAB nativo.
- Dimensioni da testare: 16, 20, 24, 32, 48, 64, 128, 256 px e DPI 96/120/144/192.

Precedenza per ruolo: accessibilità > override esplicito desktop/utente > pack del tema > Beam > stock builtin. Per un'app di terzi mantenere la sua icona incorporata salvo override utente esplicito e supportato; non sostituire indiscriminatamente icone di sicurezza o badge. Per file type rispettare associazioni e icone specifiche; fallback generico soltanto quando non c'è una risorsa specifica valida.

### Integrazione e cache

Introdurre una libreria/resolver Ring 3 condivisa (nome e ABI da congelare dopo audit); API interne per ruolo, stato, dimensione e generation. Migrare `ShellIconSetStock`, `ExplorerFileIcon`, desktop/dock e Settings; collegare `SHGetFileInfo`, `SHGetImageList` e image list Shell32. Mantenere contratti Win32, indici stabili e lifetime degli HIMAGELIST/HICON restituiti; notificare i consumer tramite i meccanismi shell supportati e ricostruire o aggiornare liste senza distruggere handle ancora referenziati.

Cache bounded per `(themeGeneration, role, variant, dpi, size, state, tint, assetDigest)` con ownership esplicita e invalidazione al cambio tema. Verificare che Explorer, Dock e Settings mostrino lo stesso pack senza riavvio. Non invalidare tutte le cache a ogni repaint. Mantenere il fallback kernel solo in modalità recovery, senza introdurre nuovi decoder kernel.

### Test specifici Icon Engine

- Pack Beam originale, pack incompleto, pack con 17 override, pack nuovo per categorie; file assente/corrotto → fallback deterministico.
- Confrontare pixel/alpha e dimensioni a diversi DPI, trasparenze, icone full/empty, file type e app con risorsa embedded.
- Cambio live di pack e mode, indici Shell32 stabili, nessun handle leak dopo switch ripetuti.
- App Win32 x64 e WoW64 che chiamano SHGetFileInfo/SHGetImageList; verificare icone reali e non soltanto valori API.
- Test path traversal, ICO malformed, PNG decompression bomb, SVG esterno o eseguibile; nessuna richiesta di rete.

## M9.5 — Wallpaper, cursori e suoni

Riutilizzare il wallpaper manager esistente, `C:\Windows\Web\Wallpaper`, la registry projection `Control Panel\Desktop\Wallpaper` e le notifiche compatibili. Supportare layout center/tile/stretch/fit/fill secondo profilo verificato; slideshow con timer bounded e gestione resume. PNG già presente; aggiungere JPEG/BMP e altri formati documentati soltanto con decoder realmente disponibili e testati.

Cursori: mapping ruoli Win32, hotspot valido, .cur e .ani (frame, durate, limiti); fallback statico se animazione non disponibile. Rispettare accessibilità, dimensioni e contrasto. Audio: mapping eventi noti a WAV validati; nessuna riproduzione automatica durante import, preview solo su richiesta; eventi non disponibili dichiarati tali. Non avviare screen saver, eseguibili o installer.

## M9.6 — Import/export `.themepack` (CAB)

Supportare archivio Microsoft Cabinet, magic MSCF e formati di compressione richiesti dal corpus scelto (almeno quelli osservati nelle fixture Windows). Riutilizzare librerie/implementazioni CAB già presenti nel progetto dopo audit, senza assumere che FDI/FCI siano complete. `.deskthemepack` è estensione futura/opzionale da verificare separatamente.

Due profili: Windows-compatible (asset documentati, .theme, DesktopBackground per wallpaper, WAV/cursori/ICO, riferimenti locali); LuceOS-native (aggiunge .msstyles, icon pack, metadata privati e licenze, senza promettere applicazione integrale su Windows). Export segnala componenti non portabili e permette una proiezione Windows ridotta. Non esportare asset proprietari non redistribuibili, segreti, riferimenti assoluti personali o contenuti fuori dal tema.

Pipeline: inspect → validate manifest → enumerate CAB → staging privato → validate tutti gli asset → preview e conferma → publish installazione atomica → apply opzionale. Import non equivale ad applicazione automatica; doppio click apre Settings con anteprima. Un solo manifesto principale; ambiguità rifiutata. Installazione per utente sotto `%LOCALAPPDATA%\LuceOS\Themes\<id>\<version>` (proposta); temi di sistema read-only sotto `%SystemRoot%\Resources\Themes`. Compatibilità con directory Microsoft mediante discovery consentita, non scrittura indiscriminata.

Limiti iniziali proposti, da validare con corpus: manifesto 1 MiB, CAB 256 MiB, estratto 512 MiB, 4096 file, singolo asset 64 MiB (limiti decoder più stretti ove necessario), profondità 16, immagini max 8192 per asse e 64 Mpixel. Controllare budget aggregato memoria/tempo/output, overflow, compressione e cancellazione. Rifiutare path assoluti, traversal, UNC, ADS, NUL, nomi DOS riservati, collisioni case-insensitive, trailing dot/space, link/reparse, archivi annidati, file eseguibili e cabinet concatenati non supportati. Verificare il path finale durante l'apertura, non solo il testo. Nessuna estrazione direttamente nella directory attiva.

Test round trip semantico, CAB originale Windows, pack nativo, export Windows, asset mancanti, CAB troncato, collisioni, bomb, rollback, import offline e autorizzazioni utente standard. Non dichiarare compatibilità universale senza corpus.

## M9.7 — Settings, persistenza e cambio atomico

Settings → Personalization → Themes: catalogo, preview Light/Dark, Import, Apply, Save As, Export, Delete, Restore default. Pagine secondarie Colors, Background, Icons, Cursors, Sounds, Visual Style condividono lo stesso profilo. Personalizzazione manuale produce override e stato Modified, non modifica il pacchetto installato. Preview non pubblica impostazioni globali. Eliminare tema attivo solo dopo passaggio confermato a fallback.

Autorità unica: Theme Manager per utente, record versionato con generation e digest; le chiavi attuali `Software\LuceOS\VisualStyles`, `Software\NovaOS\Personalization`, `Control Panel\Desktop` e le preferenze Windows sono proiezioni compatibili. Evitare writer indipendenti e cicli di notifica. Migrare il profilo esistente senza perdita di wallpaper o icon set.

Commit in due fasi: risolvere e validare tutti i componenti, preparare snapshot e journal, pubblicare un record autorevole atomico, riconciliare proiezioni, notificare consumer con generation. In caso di errore pre-commit mantenere il vecchio snapshot; in caso di crash dopo commit recuperare dal journal e riconciliare prima di esporre stato incoerente. Reader usano snapshot della stessa generation, non combinazioni arbitrarie di chiavi. Gestire cambi concorrenti, lock, timeout e rundown degli handle. Non promettere transazioni registry multi-key se non implementate.

Notifiche: WM_THEMECHANGED, WM_SETTINGCHANGE, WM_SYSCOLORCHANGE e notifiche shell appropriate; accorpare notifiche duplicate, nessun deadlock su finestre non responsive. WM e Explorer invalidano risorse/scene realmente interessate. Test cambio ripetuto e rollback, riavvio, login, profili separati e accessibilità.

## M9.8 — Gate di accettazione

**G-MSSTYLE-PLUS** (originale M8): fixture originale ancora PASS, schema privato congelato, tema nativo unico Light/Dark con cambio live, compiler/inspector deterministici, validazione negativa completa. Nessun parser testuale per il rendering.

**G-THEME-MANAGER** (nuovo): entrambi i formati .theme/.themepack importati con fixture reali e sintetiche; export/reimport; icon engine globale verificato, colori e sfondo coerenti; cursori e suoni del profilo scelto supportati e testati; persistenza, rollback e isolamento; Settings operativo; nessun codice importato eseguito. Le capacità opzionali devono essere marcate esplicitamente come tali, non come PASS implicito.

M9 chiusa solo con entrambi i gate PASS e regressioni M7/M8 verdi. M10 richiede almeno G-MSSTYLE-PLUS e, per la chiusura integrata proposta, G-THEME-MANAGER. Lavori indipendenti possono essere sviluppati in branch separati senza anticipare l'attivazione.

# M10 — Geometria, decorazioni e ombre

## M10.1 — Modello di geometria condiviso

Estendere le sezioni GEOMETRY e SHADOWS M9. Distinguere disegno delle parti UXTheme dal layout non-client e dalla composizione della finestra. `ResolvedWindowGeometry` (nome proposto) contiene frame/client rect, caption/button rect, resize region, clip shape, shadow bounds, generation/DPI/stato. Un'unica risoluzione alimenta WM, compositor e contratti USER32; nessuna seconda cornice sovrapposta.

| Proprietà privata | Tipo | Semantica |
|---|---|---|
| CORNER_SHAPE | enum | Rectangle, Rounded, ContinuousRounded |
| CORNER_RADIUS | Q16.16 DIP | Raggio comune |
| CORNER_RADIUS_TL/TR/BL/BR | Q16.16 DIP | Override per angolo |
| CORNER_CONTINUITY | UNORM16 | Continuità della curva |
| FRAME_BORDER_WIDTH | Q16.16 DIP | Bordo visuale |
| CAPTION_HEIGHT | Q16.16 DIP | Altezza non-client |
| CAPTION_ALIGN | enum | Left, Center, Right; RTL |
| CAPTION_BUTTON_PLACEMENT | enum | Default, Left, Right |
| CAPTION_BUTTON_SPACING | Q16.16 DIP | Spaziatura |
| RESIZE_HIT_MARGIN | Q16.16 DIP | Margine resize accessibile e compatibile |

Range iniziali proposti: radius 0–64 DIP, border 0–8 DIP, caption 20–80 DIP, spacing 0–24 DIP, hit margin 4–16 DIP; clamp geometrico in base alle dimensioni reali, validare prima dell'uso. Non applicare valori arbitrari alle finestre custom non-client. Definire curva continua esatta e coverage con golden vector prima di congelare formato; un'opzione chiamata squircle senza algoritmo non è implementazione.

## M10.2 — Decorazioni e hit testing

Integrare `nova-wm/theme_frame.c` e `theme_frame_dc.c` con il resolver M9. Disegnare frame attivo/inattivo, titolo, pulsanti e glyph secondo proprietà standard e private; preservare WM_NCHITTEST, WM_NCCALCSIZE, WM_DPICHANGED, azioni close/minimize/maximize, menu sistema, focus, accessibilità e RTL. Le icone caption usano il resolver M9 per i soli ruoli supportati; l'icona applicativa rimane dell'app.

Rispettare `DWMWA_WINDOW_CORNER_PREFERENCE`: default dal tema; DONOTROUND, ROUND, ROUNDSMALL secondo semantica Win32 verificata, senza inventare API pubbliche per raggi arbitrari. Per fullscreen default niente clip/frame/ombra; per maximized/snapped policy esplicita, nessun bordo invisibile che intercetti input; popup, layered windows, regioni custom e custom frame rispettano ownership dell'app. Direct scanout resta possibile quando i requisiti sono soddisfatti.

Matrice stati: normal, active/inactive, hover/pressed dei pulsanti, minimized, maximized, snapped, fullscreen, popup, custom region, multi-monitor DPI e RTL. Cambio tema non deve spostare il client senza notifiche e ricalcolo previsti dal contratto Win32.

## M10.3 — Ombre

| Proprietà | Tipo |
|---|---|
| SHADOW_ENABLED | bool |
| SHADOW_COLOR | ARGB32 |
| SHADOW_RADIUS | Q16.16 DIP |
| SHADOW_SPREAD | Q16.16 DIP |
| SHADOW_OFFSET_X/Y | Q16.16 DIP |
| SHADOW_OPACITY | UNORM16 |

Range proposti: radius 0–64 DIP, spread -16–32 DIP, offset -64–64 DIP; limitare buffer/damage e budget di memoria. Risoluzione per stato attivo/inattivo, popup e tipo finestra. Un algoritmo comune software/compositor, cache di maschere bounded, chiavi per forma/DPI/parametri. Alpha premoltiplicato, composizione coerente con z-order e occlusione. Damage include bounds vecchi e nuovi quando una finestra si muove, cambia focus o tema. Ombra non intercetta input. Niente ombre fullscreen, niente blur backdrop M11 anticipato.

## M10.4 — Performance e test

Misurare full redraw vs partial redraw, software vs backend disponibili, resize continuo, switch live, memoria e leak. Baseline fissata con commit, risoluzione, DPI, backend, macchina e test. Proposta iniziale: nessuna regressione funzionale; p95 frame time del corpus geometria non oltre +10% rispetto a baseline comparabile, budget da ratificare prima dei test; riportare anche valori assoluti. Nessun benchmark inventato. Cache bounded con test sotto pressione. Conservare immagini di riferimento proprie e fixture legittime, confronti con tolleranza motivata.

**G-GEOMETRY:** DPI 96/120/144/192, resize, snap, fullscreen, regioni custom, hit test angoli e bordi, caption buttons, focus, RTL, accessibilità, damage ombre, full/partial parity, fallback M7, golden fixture M8 immutata e ancora PASS, Theme Manager M9 non regressivo. M11 parte soltanto dopo gate chiuso.

# 3. Organizzazione implementativa

Percorsi proposti da confermare dopo audit per evitare duplicazioni:

```text
userland/uxtheme/                    # estendere parser/resolver esistenti
userland/programs/theme_manager/     # servizio/helper Ring 3 e transazioni
userland/programs/explorer/icon_set.c # compatibilità legacy e adapter
userland/shell32/icons.c             # image list / resolver condiviso
userland/programs/settings*          # UI Personalization
userland/programs/nova-wm/theme_*     # geometria e decorazioni
 tools/msstylec/                     # compilatore binario esistente
 tools/themepack/                    # inspect/build/validate CAB offline
 tests/fixtures/themes/              # fixture sintetiche redistribuibili
 tests/tools/                        # parser/compiler/CAB tests
 tests/selftest/                     # test API e desktop
 docs/luceos/                        # specifica e report gate
```

Blocchi di lavoro: A audit e corpus; B schema MSStyles+ e toolchain; C manifesto e manager; D icon resolver; E asset e CAB; F Settings e integrazione; G geometria/ombre; H regressioni e gate. B–E possono procedere su interfacce congelate; F integra dopo verifica. Commit piccoli e separati per parser, compatibilità, rendering e test. Non mischiare la migrazione kernel o interventi sui materiali M11.

# 4. Matrice minima di test end-to-end

| Caso | Risultato atteso |
|---|---|
| Windows .theme con icone CLSID e wallpaper | Risoluzione dei ruoli supportati, nessun path non autorizzato |
| Windows .themepack CAB | Import, anteprima, apply, export nel profilo documentato |
| Aqua nativo Light/Dark | Un .msstyles, cambi coerenti di palette, frame e icon pack |
| Beam legacy | Nessuna perdita di compatibilità con i 17 nomi |
| Pack incompleto | Fallback per singolo ruolo, nessuna icona vuota |
| Shell32 x86/x64 | Indici e handle validi, immagine corretta |
| Tema corrotto o CAB ostile | Rifiuto, vecchio tema intatto, nessuna scrittura esterna |
| Crash durante apply | Recovery deterministico da journal |
| Utenti diversi e reboot | Persistenza e isolamento |
| High contrast | Precedenza e leggibilità |
| M10 multi-DPI/resize/snap | Layout, clip e hit test coerenti |
| M10 focus e move | Ombre, damage e z-order corretti |
| M8 golden fixture | SHA invariato, API/rendering non regressivi |

Registrare per ogni test commit, input/digest, comando, atteso, osservato, PASS/FAIL/BLOCKED/NOT RUN, log e screenshot ove utile. Test unitari parser/compiler, fuzzing con sanitizers host, test x64/WoW64 in QEMU e confronto con Windows autorizzato. Su macOS mantenere build Docker incrementale e cache; non obbligare clean build a ogni cambio di asset, ma includere manifest/risorse nelle dipendenze CMake. Verificare cold build almeno in CI e rebuild dopo singola modifica.

# 5. Definition of Done

- [ ] M7 e M8 verificati su commit identificato; G-MSSTYLE-ORIGINAL PASS.
- [ ] M9 schema privato, compiler, inspector, tema Light/Dark, regressioni: G-MSSTYLE-PLUS PASS.
- [ ] Parser .theme e import/export CAB .themepack, profili compatibili documentati.
- [ ] Icon Theme Engine globale Ring 3, compatibilità Beam, Shell32/Explorer/Dock/Settings e test DPI.
- [ ] Colori, wallpaper, cursori e suoni del profilo supportato realmente applicati.
- [ ] Settings, transazione, rollback, recovery e persistenza testati: G-THEME-MANAGER PASS.
- [ ] M10 geometria, hit test, decorazioni, ombre e performance: G-GEOMETRY PASS.
- [ ] Nessuna regressione M7/M8, niente parsing di nuovi asset nel kernel, licenze e limiti documentati.

# 6. Riferimenti e limiti

- Specifica originale: https://github.com/luca-saggese/LuceOS/blob/main/docs/luceos/M8_MSSTYLES_THEME_ENGINE.md
- UXTheme: https://github.com/luca-saggese/LuceOS/tree/main/userland/uxtheme
- Icon resolver esistente: https://github.com/luca-saggese/LuceOS/blob/main/userland/programs/explorer/icon_set.c
- Shell32: https://github.com/luca-saggese/LuceOS/blob/main/userland/shell32/icons.c
- Beam: https://github.com/luca-saggese/LuceOS/tree/main/userland/files/Windows/Web/Icons/Beam
- Aqua fixture: https://github.com/luca-saggese/LuceOS/blob/main/themes/aqua/README.md
- Microsoft Theme File Format: https://learn.microsoft.com/en-us/windows/win32/controls/themesfileformat-overview

La specifica estende M9 senza spostare geometria e ombre da M10; introduce G-THEME-MANAGER come gate aggiuntivo. Nomi di API interne, schema delle sezioni .theme private, nuovi ruoli icona, limiti, percorsi e budget sono decisioni progettuali proposte, da congelare con audit e test. Non costituiscono dichiarazione di conformità Windows. Non sono state eseguite build, VM o golden fixture per questo documento; non è stato modificato il repository. Tutti i gate restano da verificare.
