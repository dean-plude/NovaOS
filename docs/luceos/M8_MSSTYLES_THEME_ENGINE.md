# LuceOS / NovaOS — MSStyles Theme Engine

**Specificazione tecnica di implementazione · v1.0 · 30 novembre 2026**  
**Roadmap:** M8 → M12, successiva a `WM-RING3` M7  
**Prerequisito vincolante:** `docs/WM_RING3_MIGRATION.md` — M7 completata e verificata  
**Stato:** proposta architetturale; nessuna implementazione o verifica runtime effettuata  
**Destinazione nel fork:** `docs/M8_MSSTYLES_THEME_ENGINE.md`

## 0. Decisione architetturale

Adottare `.msstyles` come unico formato canonico **binario** dei Visual Styles del sistema. Implementare prima il formato moderno originale di Windows, verificarlo con file Microsoft autentici e non modificati, collegare UXTheme ai controlli e alle decorazioni effettive del desktop Ring 3, quindi estenderlo mediante un namespace privato di risorse binarie LuceOS (nome progettuale **MSStyles+**).

**Prima la compatibilità, poi l'innovazione.** Non iniziare le estensioni, gli effetti ottici o un nuovo tema estetico finché M8 non supera il gate `G-MSSTYLE-ORIGINAL`. Non cambiare il perimetro di M0–M7 per anticipare questa milestone.

La prima prova di successo non è una finestra ridisegnata a mano, né un parser che stampa qualche colore: è un vero `.msstyles` originale di Windows, caricato senza conversione preventiva, dal quale `uxtheme.dll`, USER32, COMCTL32 e il Window Manager Ring 3 risolvono proprietà e disegnano realmente le parti supportate.

Il tema nativo LuceOS, successivamente, sarà un singolo `.msstyles` con varianti Light e Dark, asset condivisibili e proprietà private per geometria, materiali e animazioni. I file Windows moderni senza estensioni devono continuare a funzionare esattamente come alla chiusura di M8.

### 0.1 Scelte deliberate

- Implementare il profilo moderno del formato, osservato dalla community con `PACKTHEM_VERSION` pari a 4. Il marker è necessario nel profilo scelto, ma non sufficiente per classificare tutti i file moderni come compatibili.
- Escludere il formato legacy XP con marker 3. Nessun parser parallelo per il formato storico, nessun convertitore XP necessario al runtime.
- Nessun parser GTK CSS, INI o JSON per gli stili visuali a runtime. Eventuali rappresentazioni testuali sono strumenti di authoring offline, non formati installabili alternativi.
- Conservare il contenitore PE di risorse, la risoluzione standard classe/parte/stato e le API Win32 documentate. Le nuove proprietà vivono in una risorsa privata versionata; non modificare gli ID Microsoft.
- Caricare i temi come dati non eseguibili in Ring 3. Nessun `DllMain`, import risolto, TLS callback o codice dal file del tema; nessun parsing grafico o di temi nel kernel.
- Usare il compositor Ring 3 risultante da M7. Non introdurre un secondo compositor o un nuovo modello HWND.
- Mantenere l'aspetto M7 come fallback sicuro e come modalità di controllo delle regressioni. Il fallback non costituisce un secondo motore di theming.
- Non promettere compatibilità indiscriminata con tutti i temi Windows: il formato interno è parzialmente documentato dal reverse engineering pubblico e varia tra build.

## 1. Prerequisiti e baseline

### 1.1 Prerequisito M7

Prima di aprire M8, verificare e registrare commit, architettura effettiva del fork, risultati della suite M7, processo WM, ownership delle finestre e percorso di presentazione. Il WM desktop ordinario deve già essere Ring 3; il fallback di recovery eventualmente conservato non deve diventare il renderer dei temi.

Se M7 non è conclusa, sospendere le modifiche M8 e completare M7. La ricerca offline sul formato può essere svolta in un branch isolato, senza introdurre dipendenze o regressioni nella migrazione in corso.

### 1.2 Stato osservato a monte (non stato del futuro fork)

Nella revisione NovaOS analizzata per il documento M7, `ed7fc701269677ea8d45e93420690d93eac9edb8`:

| Componente | Evidenza | Indicazione M8 |
|---|---|---|
| [`userland/uxtheme/uxtheme.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/uxtheme/uxtheme.c) | `IsThemeActive` e `IsAppThemed` restituiscono false; `OpenThemeData` non restituisce un tema; rendering tematico in gran parte non implementato; buffered painting presente. | Estendere l'implementazione esistente preservando le API operative. |
| [`userland/user32/`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/user32) | Controlli USER32 e painting Win32 già presenti. | Integrare gli stili senza cambiare messaggi, notifiche, layout e semantica dei controlli. |
| [`userland/comctl32/`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/comctl32) | Controlli comuni con implementazioni proprie. | Collegare il renderer tematico alle classi reali, rispettando i manifest e il comportamento delle versioni di common controls. |
| [`kernel/wm/wm.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/wm/wm.c) e [`kernel/gdi/gdi.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/gdi/gdi.c) | Decorazioni e backdrop software; M7 ne trasferisce le responsabilità in Ring 3. | Individuare i successori effettivi nel fork e integrarli con UXTheme. |
| [`userland/dwmapi/dwmapi.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/dwmapi/dwmapi.c) | Le API DWM non riflettono in modo completo il compositor interno. | Collegare solo gli attributi standard realmente implementati; nessun successo fittizio. |
| [`userland/dcomp/`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/dcomp), DXGI e GPU | Percorsi di composizione/presentazione delle app separati dal theming. | Preservare i test M7, nessuna riscrittura DComp. |

Non assumere che questi percorsi siano invariati dopo M7. Aggiornare l'inventario sul commit iniziale di M8; usare le directory canoniche già adottate dal fork.

## 2. Golden fixture: il file originale di Windows

### 2.1 Profilo iniziale

La prima fixture di interoperabilità proposta è **Windows 11 24H2 x64, famiglia build 26100**, con revisione cumulativa (UBR) fissata e registrata. Non scegliere dinamicamente il file dell'ultimo aggiornamento a ogni build.

File da acquisire da una VM/istanza Windows autorizzata, tipicamente:

```text
%SystemRoot%\Resources\Themes\aero\aero.msstyles
```

Verificare il percorso effettivo tramite il tema attivo e `GetCurrentThemeName`; non presumere che tutti gli SKU, le build e i temi usino gli stessi file. Registrare eventuali risorse localizzate esterne richieste e acquisirle solo se necessario e consentito.

Profilo secondario: Windows 10 22H2 x64, famiglia build 19045, con revisione esatta e file originale separato. Estendere il profilo solo dopo aver verificato quello primario. Prima di dichiarare supporto Windows 10 e Windows 11, entrambi devono superare la matrice di compatibilità prevista; una sola build verificata non equivale a compatibilità universale.

Il file `.msstyles` può essere un contenitore PE di architettura diversa dal processo che lo legge. Il decoder di risorse non deve tentare di eseguirlo. I test delle API includono processi x64 e WoW64 x86, anche quando leggono lo stesso file.

### 2.2 Acquisizione, provenienza e licenze

- L'utente o il manutentore mette a disposizione i file da un'installazione Windows ottenuta legittimamente, nel rispetto delle condizioni di licenza applicabili. Non reperire copie casuali da mirror non verificati.
- Non inserire `aero.msstyles`, DLL Microsoft, asset estratti, font proprietari o screenshot proprietari nella distribuzione pubblica senza una base giuridica che lo consenta. Non scaricare automaticamente file Microsoft da siti non autorizzati.
- Non modificare la golden fixture: niente patch di firma, modifica di risorse, conversione a CSS, normalizzazione su disco o ricompilazione per far passare il parser. Verificare SHA-256 prima e dopo i test.
- Il codice di test può essere pubblico. Gli input originali e i risultati visivi contenenti asset proprietari restano in un'area locale/privata autorizzata; la CI pubblica usa fixture sintetiche e temi con licenza verificata.
- Non aggiungere come prerequisito l'esecuzione di `uxtheme.dll` originale su NovaOS: Windows reale è l'oracolo comportamentale, non una dipendenza runtime del prodotto.

Esempio di layout locale (proposto, aggiungere `.gitignore` mirato):

```text
fixtures/private/msstyles/
  win11-26100-<UBR>/
    aero.msstyles
    fixture.json                 # metadati di test, non formato runtime
    reference/                  # dump API e immagini acquisite legalmente
  win10-19045-<UBR>/
    aero.msstyles
    fixture.json
    reference/
tests/fixtures/msstyles/         # solo file sintetici o redistribuibili
```

Metadati minimi: versione Windows e UBR, edizione, lingua, architettura, nome/path originale, dimensione e SHA-256, stato firma se verificabile, versione di formato rilevata, varianti e classi effettivamente inventariate, DPI, font e impostazioni cromatiche del riferimento, versione del programma di test.

Se la fixture originale o la VM Windows non sono disponibili, registrare il blocco e continuare soltanto con lavori indipendenti e fixture sintetiche. Non dichiarare superato `G-MSSTYLE-ORIGINAL`, non sostituire la fixture con un tema inventato e non avviare le estensioni. Nessun risultato va marcato PASS se non è stato eseguito.

### 2.3 Oracolo Windows e riferimenti visivi

Costruire un piccolo eseguibile Win32, compilabile x64 e x86, che usa esclusivamente API pubbliche e controlli reali. Eseguire lo stesso binario, ove possibile, sulla VM Windows e su LuceOS.

Su Windows, attivare il tema originale mediante il percorso supportato dal sistema. Il test deve registrare classe, parte, stato, DPI, dimensioni, proprietà risolte, HRESULT, font e pixel del rendering. Usare DIB controllati con sfondi noti, oltre a screenshot di finestre reali. Catturare il comportamento Light/Dark solo per i controlli effettivamente tematizzati da Windows nella build scelta; non dedurre le varianti Dark da una sola stringa o proprietà privata.

Il riferimento per il rendering di controlli standard è Windows, mentre il riferimento per compatibilità della shell e presentazione del sistema è la baseline M7 di NovaOS. Non pretendere che NovaOS riproduca pixel per pixel Explorer, WinUI o l'intero DWM proprietario Microsoft.

## 3. Architettura del Theme Engine

```text
                         RING 3

  Settings / preferenze sessione (tema, modalità, accent)
                          |
                   Theme coordinator
            load candidate -> validate -> publish
                          |
  .msstyles ---> Resource reader ---> Property decoder
                          |                |
                          +--> Immutable theme model
                                    |
                    Variant / class / part / state resolver
                                    |
                           UXTheme.dll (ABI Win32)
                            /           |         \
                      USER32        COMCTL32       WM Ring 3
                    controls       controls       frame/chrome
                            \           |         /
                              superfici e scene
                                    |
                             compositor Ring 3
                software/GPU backend, materiali (M11), present
================================ confine privilegi ================================
  Kernel: mapping, IPC, sessioni, isolamento, autorizzazioni e display
```

La rappresentazione interna è compilata dal file binario a runtime e può essere indicizzata/cacheata in memoria. Non è un secondo formato tema installabile. Non conservare puntatori di un processo in snapshot destinati ad altri processi. Se si condivide un modello, usare offset/handle validati, memoria read-only per i consumer, generation ID e riferimenti con lifetime esplicito.

Il Theme Coordinator è un ruolo user-mode, non obbligatoriamente un processo aggiuntivo: durante M8 può essere integrato nel servizio/session manager risultante da M7, purché l'ownership sia unica e ben definita. UXTheme rimane la facciata pubblica, il modello binario e il resolver sono condivisi fra le implementazioni, il compositor è il solo responsabile dell'effetto visivo dipendente dal backdrop.

### 3.1 Separazione delle responsabilità

| Livello | Responsabilità | Non deve fare |
|---|---|---|
| Resource reader | Lettura PE/resource tree e bounds checking | Caricare il PE come DLL eseguibile |
| Decoder | Mappe, proprietà, riferimenti, tipi e asset | Inventare valori o interpretare dati ignoti |
| Resolver | Variante, classe, parte, stato, inheritance, DPI | Modificare HWND, input o scene |
| UXTheme | ABI, handle, query, drawing su HDC, fallback | Leggere direttamente il framebuffer altrui |
| USER32/COMCTL32 | Stato, comportamento, layout, paint dei controlli | Duplicare il parser o cambiare i contratti Win32 |
| WM | Non-client geometry, decorazioni, hit test e state | Aggiungere una seconda autorità sulle finestre |
| Compositor | Clipping finale, ombre, backdrop e composizione | Analizzare file non fidati durante il frame |
| Kernel | Confini di sicurezza e risorse privilegiate | Interpretare proprietà MSStyles+ |

Usare codice comune per query, metriche, scaling e drawing. Non implementare un motore per i controlli e uno separato per la shell. Se il renderer desktop M7 non usa direttamente HDC, fornire un adapter al backend canonico o un target di rasterizzazione equivalente, con test di equivalenza.

## 4. M8 — Supporto MSStyles originale, prima delle estensioni

### M8.0 — Baseline, audit e fixture

1. Verificare M7, branch e working tree; registrare commit esatto.
2. Inventariare export di UXTheme, `LoadLibraryEx`/risorse PE disponibili, decoder immagini, GDI, activation context e manifest common controls, integrazione WM Ring 3.
3. Acquisire la fixture Windows 11 originale, calcolare hash, inventariare e congelare il profilo. Preparare l'oracolo Windows.
4. Registrare test M7 e screenshot di fallback; predisporre test host, VM Windows e QEMU con configurazioni riproducibili.

**Exit:** baseline documentata e build eseguibile. Se manca la fixture, dichiarare il blocco senza sostituire l'input.

### M8.1 — Loader PE resource-only e decoder moderno

Il contenitore moderno è un PE con risorse. La wiki del progetto msstyleEditor documenta empiricamente un marker di versione, mappe e record binari; non è una specifica ufficiale Microsoft del formato interno. Prima di congelare il parser, confrontare documentazione, sorgente dell'editor e dump della fixture originale.

Risorse da inventariare e interpretare nella misura necessaria al profilo:

| Risorsa | Funzione osservata / da verificare |
|---|---|
| `PACKTHEM_VERSION` | Marker del formato/toolchain; profilo moderno osservato 4. |
| `CMAP` | Elenco delle classi e dei relativi indici. |
| `BCMAP` | Informazioni di ereditarietà delle classi. |
| `VMAP` | Mappa delle varianti disponibili. |
| `VARIANT` | Proprietà tipizzate associate alle varianti. |
| `RMAP` | Proprietà/mappe globali, da verificare sul profilo. |
| `IMAGE` / risorse immagini | Bitmap, PNG, atlas e altri asset identificati. |
| `STREAM`, `AMAP` | Asset e metadati di animazione, interpretare solo semantiche verificate. |
| Altre risorse (es. `DESKTOP`, `PVL`, `IMMERSIVE`) | Inventariare senza presumere significato; non usarle finché non comprese. |

Non trattare i nomi come un elenco rigido di risorse sempre presenti. Il decoder individua la struttura effettiva del file e distingue risorse obbligatorie del profilo da risorse opzionali o ignote.

Record delle proprietà: la documentazione pubblica della community descrive un header di 32 byte con identificativi di proprietà, tipo, classe, parte e stato, campi di rappresentazione inline/riferimenti e dimensione del payload, seguito da eventuali dati e padding. Verificare offset, encoding, semantica del campo inline e allineamento sul file originale; non usare un cast a struttura packed non validata.

Per ogni record, calcolare il prossimo offset con aritmetica checked, convalidare l'intero range prima di leggerlo, riconoscere i tipi con un dispatch esplicito, conservare informazioni di provenienza per le diagnostiche. Un tipo sconosciuto è ignorabile solo se la lunghezza e il framing sono verificabili e nessuna proprietà obbligatoria ne dipende. Non inventare lunghezze per recuperare un record corrotto.

Riutilizzare i decoder PE/immagini esistenti solo dopo averne verificato i confini. Introdurre un tool host e guest `msstyleinfo` per inventario, errori strutturati, proprietà, risorse, classi/parti/stati e variante. Il dump deve provenire dai byte reali, non da tabelle hardcoded per `aero.msstyles`.

**Exit:** parser legge la golden fixture senza modificarla, inventario stabile e verificabile; test positivi e negativi, nessuna esecuzione del PE. Marker legacy rifiutato con messaggio esplicito.

### M8.2 — Modello tipizzato e property resolver

Implementare classi, parti e stati come da ABI Windows (`vsstyle.h`, `vssym32.h` e schema pubblico pertinente). Conservare la classe nominata e la sua identità interna; non assumere che un indice numerico di `CMAP` sia stabile tra temi.

- Risoluzione delle class list separate da punto e virgola, eventuali namespace e override di `SetWindowTheme` secondo comportamento osservato.
- Ricerca delle proprietà per variante, classe, parte e stato. Supportare proprietà comuni a parte/stato 0, inheritance e default globali, rispettando l'ordine verificato con l'oracolo Windows. Non imporre una precedenza semplificata non confermata.
- Risoluzione e cache delle immagini: image count, layout orizzontale/verticale degli stati, asset DPI-specifici, margini di sizing e contenuto, background type, image selection e altri attributi richiesti dal corpus.
- Tipi di proprietà: colori, BOOL, interi, enum, dimensioni, rettangoli, posizioni, margini, stringhe, font, liste e riferimenti risorsa nei tipi effettivamente usati. Mantenere distinta la rappresentazione interna ARGB dal `COLORREF` Win32.
- Implementare query di origine della proprietà; distinguere proprietà esplicita, ereditata, default e assente. Errore documentato per tipo incompatibile o proprietà non supportata.
- Rilevare cicli di inheritance, riferimenti inesistenti e selezioni di variante incoerenti. Un valore di fallback non deve essere riportato come dato realmente presente nel file.

**Exit:** confronto query reali Windows/LuceOS per corpus predefinito; nessun valore di successo artificiale, copertura e proprietà non supportate registrate.

### M8.3 — UXTheme: API, handle e renderer

Estendere `uxtheme.dll` esistente, conservando export, calling convention e comportamento delle funzioni buffered painting già operative. Implementare contratti x64 e x86; non richiedere alle applicazioni una nuova API privata per i Visual Styles standard.

Famiglie minime da implementare e testare, compatibilmente con le dipendenze Win32 già presenti:

| Funzioni | Requisito |
|---|---|
| `OpenThemeData`, `OpenThemeDataEx`, `OpenThemeDataForDpi`, `CloseThemeData`, `GetWindowTheme` | HTHEME opachi, class list, ownership e lifetime, DPI e validazione parametri. |
| `IsThemeActive`, `IsAppThemed`, `IsThemePartDefined`, `IsThemeBackgroundPartiallyTransparent` | Risultati dipendenti dallo stato effettivo e dalle proprietà. |
| `GetThemeColor`, `GetThemeInt`, `GetThemeBool`, `GetThemeEnumValue`, `GetThemeString`, `GetThemeFont`, `GetThemeMargins`, `GetThemeMetric`, `GetThemePosition`, `GetThemeRect`, `GetThemePartSize`, `GetThemePropertyOrigin` | Proprietà reali e metriche, output/HRESULT secondo contratto e oracolo. |
| `GetThemeSysColor`, `GetThemeSysColorBrush`, `GetThemeSysFont`, `GetThemeSysSize`, `GetCurrentThemeName` | Integrazione coerente con colori, font e metriche di sistema. |
| `DrawThemeBackground`, `DrawThemeBackgroundEx`, `DrawThemeText`, `DrawThemeTextEx`, `GetThemeTextExtent`, `GetThemeTextMetrics`, `DrawThemeParentBackground`, `GetThemeBackgroundContentRect`, `GetThemeBackgroundExtent`, `GetThemeBackgroundRegion`, `HitTestThemeBackground` | Painting reale, clipping, alpha, sizing, content margins e testo. |
| `SetWindowTheme`, `SetThemeAppProperties`, `GetThemeAppProperties` | Override di classe e policy documentate, senza forzare theming dove non richiesto. |
| API di transizione/animazione già esportate | Preservare fallback documentato; implementare proprietà standard se richieste dal corpus, senza introdurre nuovi effetti LuceOS prima del gate. |

Questa tabella è una matrice di lavoro, non un'affermazione che tutte le API siano già presenti o che ogni classe moderna sia supportata. Verificare firme, ordinali/nomi, formati degli output, semantica per handle non valido, buffer troppo piccoli e proprietà assenti. Documentare esattamente gli export supportati e non inventare HRESULT a caso.

Rendering originale: utilizzare asset del tema e proprietà effettive (immagine, fill/border, modalità stretch/tile/true-size, margini, glyph, testo, alpha). Per il nine-slice, preservare i bordi non deformabili, distribuire il centro secondo il sizing type e gestire rettangoli piccoli senza underflow. Provare stato disabled/hot/pressed/defaulted/checked, scale 100/125/150/200%, clipping parziale, parent background, immagini premoltiplicate e scaling intero/non intero. Le proprietà non supportate devono risultare identificabili e portare a fallback coerente, non a un frame vuoto.

HTHEME è associato a una generazione del tema. Al cambio del tema, applicare le semantiche documentate di invalidazione; applicazioni ricevono `WM_THEMECHANGED` e possono chiudere/riaprire gli handle. Internamente conservare le risorse della vecchia generazione fino al completamento delle letture e delle operazioni in corso, evitando use-after-free. Non notificare mentre sono detenuti lock globali.

**Exit:** test Win32 x64/x86 con handle reali, query e rendering DIB; buffered painting non regredisce. Il file originale resta immutato.

### M8.4 — Controlli e decorazioni realmente tematizzati

Integrare USER32 e COMCTL32 tramite il percorso di paint già esistente. Rispettare activation context e manifest, dove supportati; non rendere automaticamente tematizzati tutti i controlli owner-drawn e non cambiare il comportamento dei programmi legacy. Se il sistema non possiede ancora una corretta distinzione versioni/common controls, implementare il minimo necessario al corpus e testarlo senza riscrivere il loader in generale.

Corpus minimo:

| Famiglia | Parti/stati da verificare |
|---|---|
| BUTTON | Push button, checkbox, radio, groupbox; normal, hot, pressed, disabled, checked/mixed e focus dove previsto. |
| EDIT / COMBOBOX / LISTBOX | Background, bordo, read-only/disabled, focus, selection, frecce e popup. |
| SCROLLBAR / TRACKBAR / SPIN | Arrow, thumb, track, hot/pressed/disabled, orizzontale e verticale. |
| TAB / PROGRESS | Tab selezionato/non selezionato, pane, progress fill. |
| MENU / TOOLTIP / TOOLBAR / STATUS | Menu, item hover/disabled, separator, glyph, tooltip e barre. |
| LISTVIEW / TREEVIEW / HEADER | Selezione, focus, intestazioni, expand/collapse, sort glyph dove disponibile. |
| WINDOW | Caption, frame, pulsanti minimize/maximize/restore/close, active/inactive e stati dei pulsanti. |

Per ciascuna famiglia inventariare le classi e le parti del profilo reale prima di fissare la matrice. Se la fixture non contiene una parte, non costruirla artificialmente per attribuirla a Windows; usare il comportamento di fallback verificato e distinguerlo dal supporto nativo.

I controlli devono conservare messaggi, notifiche, mouse capture, keyboard navigation, disabled/focus state, accessibility e hit test. I layout usano metriche coerenti con il disegno; evitare hardcoding di misure specifiche di un singolo tema.

Il WM Ring 3 disegna il non-client con il medesimo resolver UXTheme quando la classe `WINDOW` e le parti della fixture lo consentono. Mantenere una separazione fra frame visuale e superficie client; preservare `WM_NCCALCSIZE`, `WM_NCHITTEST`, `AdjustWindowRectEx[ForDpi]`, `GetSystemMetrics[ForDpi]` e le relative semantiche già operative. Nessun cambiamento di renderer GPU, DComp o modalità secure desktop.

**Limite importante:** i file moderni di Windows non codificano necessariamente ogni comportamento DWM e shell. Non ricreare automaticamente blur, rounded window clip o effetti DWM proprietari in M8. Confrontare le parti visuali effettivamente rappresentate e mantenere la geometria/composizione M7 dove manca una semantica standard verificabile. L'estensione di tali proprietà è successiva al gate.

Implementare un selettore minimale per applicare/ripristinare il file, senza redesign. Il desktop M7 rimane disponibile come fallback; tema selezionato e generazione sono persistenti per utente/sessione. Non modificare il file originale quando cambia l'accent o la modalità.

**Exit:** almeno un'app Win32 nativa x64 e una x86 con controlli standard visualizzano asset/proprietà provenienti dalla fixture; il WM usa il tema per le decorazioni supportate. Test screenshot e API, non solo log.

### M8.5 — Gate obbligatorio G-MSSTYLE-ORIGINAL

Il gate precede qualsiasi estensione LuceOS e costituisce la Definition of Done di M8. L'agente può passare a M9 solo dopo evidenza riproducibile di tutti i punti obbligatori:

- [ ] M7 completata, baseline funzionante e commit registrato.
- [ ] File Windows 11 originale acquisito localmente e SHA-256 verificato; nessun asset proprietario aggiunto al repository o all'immagine pubblica.
- [ ] File originale moderno caricato direttamente; nessuna conversione preventiva, riscrittura o patch.
- [ ] Parser resource-only con proprietà, immagini e inheritance reali; corpus di risorse non supportate pubblicato.
- [ ] `msstyleinfo` produce un inventario verificabile e rifiuta input legacy/corrotti.
- [ ] UXTheme standard funziona per il corpus, inclusi x64/x86, DPI e gestione HTHEME.
- [ ] Almeno BUTTON, EDIT, COMBOBOX, SCROLLBAR, TAB, PROGRESS, MENU e WINDOW sono verificati nelle parti/stati pertinenti alla fixture; tutte le altre famiglie della matrice §4 M8.4 verificate per le parti pertinenti dichiarate obbligatorie prima dei test.
- [ ] Il renderer legge realmente gli asset dal file; test di una seconda fixture sintetica con proprietà diverse dimostra che non si tratta di hardcoding.
- [ ] Confronto API e rendering rispetto alla VM Windows, con differenze motivate; nessuna regressione visiva non spiegata nel corpus obbligatorio.
- [ ] Cambio tema, fallback, riavvio del WM e recovery testati; secure desktop e altre sessioni isolati.
- [ ] Suite M7, compatibilità Win32/WoW64 e percorsi DComp/GPU senza regressioni note introdotte.
- [ ] Nessun codice MSStyles+ necessario per caricare la fixture originale; nessuna dichiarazione anticipata di compatibilità con Windows 10 se il relativo profilo non è stato testato.
- [ ] Commit incrementali, rapporto di test con revisioni, fixture hash, comandi eseguiti e limiti residui.

Il gate richiede test reali. Un test non eseguito, una classe obbligatoria non implementata o una dipendenza non verificata mantengono il gate aperto. Non ridurre il corpus dopo un errore per ottenere un PASS.

---

## 5. M9 — MSStyles+ binario, varianti Light/Dark in un solo file

**Prerequisito:** `G-MSSTYLE-ORIGINAL = PASS` su un commit identificato. Conservare permanentemente il corpus M8 e rieseguirlo dopo ogni estensione.

### 5.1 Container e namespace privato

Mantenere `.msstyles`, le risorse originali moderne e il marker di versione standard. Le estensioni LuceOS non devono essere inserite come record di proprietà con ID Microsoft riciclati. Non cambiare `PACKTHEM_VERSION` per rappresentare la versione dell'estensione.

Proposta: una risorsa PE di tipo `RT_RCDATA`, nome Unicode `LUCEOS_MSSTYLE_EXTENSIONS`, ID lingua neutro o selezione deterministica documentata. Definire un contenitore binario separatamente versionato. Verificare il nome/tipo durante l'implementazione e impedire collisioni con risorse standard. È possibile che un parser di terze parti ignori la risorsa aggiuntiva; non garantire che un `.msstyles` così modificato sia accettato o firmabile da Windows.

```text
LuceOS.msstyles                         # unico file installabile
  PACKTHEM_VERSION                     # formato moderno standard
  CMAP / BCMAP / RMAP / VMAP / VARIANT  # proprietà standard
  IMAGE / STREAM / ...                  # risorse grafiche standard
  RT_RCDATA:LUCEOS_MSSTYLE_EXTENSIONS   # schema privato versionato
    Header + directory
    Variants / string table
    Geometry records
    Material records
    Shadow records
    Animation records
    Desktop visual roles
```

Il file originale Microsoft della fixture non viene modificato. `msstylec` produce temi nuovi da asset propri o con licenza appropriata. Un eventuale strumento per estendere file di terzi scrive una copia separata, non modifica la golden fixture e segnala che l'operazione può invalidare la firma originale. Non è un tool per bypassare le restrizioni di Windows.

### 5.2 Specifica binaria proposta v1

La seguente definizione riguarda esclusivamente la **risorsa privata**, non il formato Microsoft. Congelare i numeri, le dimensioni e le regole normative dopo i test M8 e una revisione dello schema, prima di delegare parser e compiler a implementazioni parallele.

Formato little-endian, interi fixed-width, offset relativi all'inizio della risorsa, nessun indirizzo virtuale e nessuna struttura C serializzata tramite `sizeof`. Allineamento proposto a 8 byte per tabelle/payload, padding azzerato.

Header di 40 byte (layout proposto):

| Offset | Tipo | Campo |
|---:|---|---|
| 0 | byte[8] | Magic ASCII `LUCEMSX\0` |
| 8 | u16 | Major (1) |
| 10 | u16 | Minor (0) |
| 12 | u32 | Header size (40) |
| 16 | u64 | Total size in bytes |
| 24 | u64 | Section directory offset |
| 32 | u32 | Section count |
| 36 | u32 | Flags (riservati, zero per v1) |

Directory entry di 32 byte: `kind:u32`, `flags:u32`, `offset:u64`, `length:u64`, `recordCount:u32`, `recordSize:u32`. Se la sezione contiene record variabili, `recordSize=0` e il decoder usa framing esplicito e verificato; per record fissi, verificare prodotto count×size e padding. Tutti gli intervalli devono essere contenuti nella risorsa, allineati e non sovrapposti, salvo condivisioni esplicitamente definite in una futura revisione. Riservare il flag `REQUIRED` per sezioni necessarie al significato dell'estensione.

| Kind proposto | Contenuto |
|---|---|
| 1 `STRINGS` | Tabella stringhe con lunghezza esplicita e Unicode validato; nessun path arbitrario. |
| 2 `VARIANT_MAP` | ID modalità semantica, ID variante privata, riferimento a variante/class mapping standard verificato. |
| 3 `GEOMETRY` | Geometria non-client e clipping, per ruolo/stato/variante. |
| 4 `MATERIALS` | Materiale tipizzato e parametri numerici limitati. |
| 5 `SHADOWS` | Parametri di ombre attive/inattive. |
| 6 `ANIMATIONS` | Identificatore di effetto, durata e curva; niente script. |
| 7 `DESKTOP_ROLES` | Ruoli shell e associazioni a risorse/materiali. |

Il decoder deve validare versione, offset, dimensioni, quantità, flags, riferimenti, unicità degli ID, enum e conflitti. Per record tipizzati, usare una chiave esplicita `(variantId, roleId, partId, stateId, propertyId)`, con type tag e payload limitato; i ruoli LuceOS hanno un namespace separato. Documentare la risoluzione dei record duplicati (preferibilmente rifiutarli) e la semantica delle proprietà comuni. Non usare puntatori, shader binari non verificati, script o DLL nel tema.

Per i parametri grafici in DIP usare fixed-point signed Q16.16 dove il range è sufficiente; opacità e quantità normalizzate possono usare UNORM16, colori ARGB32 con alpha straight nel modello dichiarativo e conversione esplicita a premoltiplicato nel renderer. Definire i tipi per proprietà e il rounding. In alternativa float32 è ammissibile soltanto con controllo `isfinite`, range e test cross-architecture; non mescolare tipi impliciti fra compiler e parser.

Versione major sconosciuta o sezione REQUIRED sconosciuta: l'estensione non è supportata, il tema standard può essere caricato in modalità standard soltanto se completamente validato e con avviso esplicito. Un'estensione corrotta o incoerente invalida il candidato MSStyles+ (mantenere il tema precedente). Sezioni opzionali nuove con framing valido possono essere saltate. Nessuna proprietà standard assume un significato diverso solo perché esiste la risorsa privata.

### 5.3 Light e Dark nello stesso file

I temi **nativi LuceOS** devono contenere almeno due modalità semantiche, Light e Dark, in un singolo contenitore `.msstyles`. High Contrast è opzionale come variante, ma le impostazioni di accessibilità hanno comunque precedenza.

Non assumere che `aero.msstyles` originale esponga una variante letterale `Light` e una `Dark` nella `VMAP`. Nei temi Windows la modalità scura può coinvolgere classi dedicate, proprietà, preferenze di sistema e comportamenti specifici della build. M8 rileva il layout reale; M9 aggiunge una mappa semantica privata esplicita per i temi nativi.

La risorsa `VARIANT_MAP` associa una modalità LuceOS a un selettore standard verificato, più eventuali override privati. Il resolver standard resta lo stesso. Se il formato moderno consente la rappresentazione mediante più varianti standard e asset comuni, usarla; se il corpus dimostra che serve un mapping di classi/namespaces differente, rappresentarlo esplicitamente nella mappa privata senza attribuirgli semantiche Microsoft non verificate.

Regole:

- Preferenze `Light`, `Dark`, `Automatic` persistenti per sessione/utente; `Automatic` segue una policy esplicita di sistema (inizialmente preferenza di sistema, eventuale orario in seguito).
- Modalità app e shell eventualmente distinte, con un default coerente e policy testata; due context dello stesso tema non sono due theme engine.
- Asset comuni condivisi tramite riferimenti alle risorse; override solo dei dati necessari, evitando copie del file per Light/Dark.
- Tema Windows originale privo di estensioni: usare il resolver standard e i dati disponibili; nessuna generazione automatica di un tema scuro invertendo i colori. Se la variante richiesta non esiste, usare default supportato e notificare chiaramente la limitazione.
- Cambio atomico di generazione: caricare e validare il nuovo modello, pubblicare, invalidare cache e layout/scene interessati, notificare `WM_THEMECHANGED`, preservare i riferimenti in corso e liberare la generazione precedente solo a rundown completato.
- Il fallback M7 deve rimanere selezionabile e leggibile. La policy di accessibilità può forzare materiali solidi senza distruggere il tema.

### 5.4 Toolchain e tema originale LuceOS

`msstyleinfo` (M8) rimane l'analizzatore canonico. In M9 introdurre `msstylec`, che compila un progetto di authoring offline in un unico `.msstyles` con risorse standard e private; non basta modificare un tema Microsoft. Implementare prima un tema nativo piccolo con asset originali/propri e due modalità, verificato con i medesimi test di M8.

Testare build riproducibile del tema, dump/compile round trip semantico, riferimenti asset validi, gestione di proprietà ignote e confronto tra backend. Un editor grafico `msstyleedit` è un obiettivo successivo, non condizione per il funzionamento del loader. La CI pubblica può distribuire fixture generate e tema nativo se le relative licenze lo consentono.

**Gate G-MSSTYLE-PLUS:** un file nativo binario Light/Dark caricato, switch live verificato, nessun parser testuale runtime, golden fixture originale ancora PASS, schema privato documentato e validazione negativa completa. Solo dopo passare alle proprietà avanzate.

## 6. M10 — Geometria, decorazioni e ombre

**Prerequisito:** `G-MSSTYLE-PLUS = PASS`.

La distinzione fondamentale è tra le proprietà che disegnano una parte di un controllo (già esprimibili in MSStyles standard) e la geometria della finestra composta, che coinvolge layout, regioni, clip, ombre e input. Non sovrapporre un secondo frame alla decorazione prodotta dal WM.

### 6.1 Proprietà geometriche private

| Proprietà proposta | Tipo / unità | Semantica |
|---|---|---|
| `CORNER_SHAPE` | enum | Rectangle, Rounded, ContinuousRounded/Squircle. |
| `CORNER_RADIUS` | Q16.16 DIP | Raggio richiesto per finestra ordinaria. |
| `CORNER_RADIUS_TL/TR/BL/BR` | Q16.16 DIP opzionali | Override dei quattro angoli; default al raggio comune. |
| `CORNER_CONTINUITY` | UNORM16 | Parametro di curva continua, con algoritmo definito e testato. |
| `FRAME_BORDER_WIDTH` | Q16.16 DIP | Spessore del bordo visuale; non confondere col resize hit zone. |
| `CAPTION_HEIGHT` | Q16.16 DIP | Altezza non-client richiesta dal tema. |
| `CAPTION_ALIGN` | enum | Left, Center, Right; rispettare layout RTL. |
| `CAPTION_BUTTON_PLACEMENT` | enum | Default, Left, Right; preservare ruoli close/minimize/maximize. |
| `CAPTION_BUTTON_SPACING` | Q16.16 DIP | Distanza fra i pulsanti del frame. |
| `RESIZE_HIT_MARGIN` | Q16.16 DIP | Solo se compatibile con metriche e behavior Win32; applicare limiti accessibili. |

I nomi indicano proprietà da implementare nel namespace privato, non costanti Win32 ufficiali. Il raggio è in DIP e viene convertito al DPI effettivo con rounding coerente. Limitare il raggio alla geometria effettiva della finestra. Per squircle/continuous corners, definire esattamente curva e funzione di coverage (non basta assegnare un nome a un rounded rectangle).

Definire un `ResolvedWindowGeometry` interno immutabile per generazione/monitor/stato. Il WM applica un'unica risoluzione di frame, client rect, hit test e posizioni dei pulsanti; il compositor usa la stessa geometria per maschera alpha, ombre e materiale. Non duplicare il calcolo delle coordinate in USER32, WM e compositor con costanti diverse.

Le preferenze geometriche rispettano gli attributi standard Win32/DWM documentati quando implementati. In particolare `DWMWA_WINDOW_CORNER_PREFERENCE` non diventa un'API per impostare un raggio arbitrario: `DWMWCP_DEFAULT` usa la policy del tema; `DONOTROUND`, `ROUND`, `ROUNDSMALL` conservano semantica standard secondo il profilo verificato. Il tema può fornire i raggi di default/small, ma non ridefinire i valori enum.

Finestre fullscreen e massimizzate, snapped, popup, custom non-client, layered windows e finestre con regioni personalizzate hanno policy esplicite: non tagliare contenuto o imporre arrotondamenti contro la regione fornita dall'app. Per uno stato fullscreen, il default è niente frame, ombra o corner clip aggiuntivo; non invalidare i criteri di direct scanout. Per gli altri stati seguire il contratto WM e verificare compatibilità prima di consentire override. La regione di input deve restare coerente con quella visuale senza violare la semantica Win32 delle regioni e dei bordi di resize.

### 6.2 Ombre

| Proprietà proposta | Tipo / unità |
|---|---|
| `SHADOW_ENABLED` | bool |
| `SHADOW_COLOR` | ARGB32 |
| `SHADOW_RADIUS` | Q16.16 DIP |
| `SHADOW_SPREAD` | Q16.16 DIP |
| `SHADOW_OFFSET_X/Y` | Q16.16 DIP |
| `SHADOW_OPACITY` | UNORM16 |

Risoluzione separata per finestra attiva/inattiva, popup e stato. Usare un algoritmo comune, con bounds di damage comprensivi delle ombre vecchie e nuove, cache bounded e clipping coerente. Il tema originale privo di estensioni mantiene il comportamento della baseline M8. Eventuali modifiche di prestazioni indispensabili devono essere misurate, non introdurre un refactoring del compositor non richiesto.

**Gate G-GEOMETRY:** test su DPI, resize, snapping, fullscreen, focus, regioni custom, hit test, accessibilità, full vs partial redraw; golden fixture M8 immutata e ancora PASS.

## 7. M11 — Material Engine: Solid, Clear, Blur, Acrylic, Mica, Aqua, Liquid Glass

**Prerequisito:** `G-GEOMETRY = PASS`.

Un solo Material Engine nel compositor Ring 3, parametrizzato dai dati MSStyles+. UXTheme disegna le parti dei controlli; gli effetti che richiedono il backdrop sono eseguiti soltanto dal compositor, dopo la validazione della scena. Non implementare blur dello schermo in ogni controllo o applicazione.

### 7.1 Materiali e origine del backdrop

| Materiale proposto | Sorgente | Funzione |
|---|---|---|
| `SOLID` | Nessuna | Riempimento opaco o fallback accessibile. |
| `CLEAR` | Scena sotto la superficie | Alpha/tint, nessuna sfocatura. |
| `BLUR` | Scena sottostante | Sfocatura live con eventuale tint. |
| `ACRYLIC` | Scena sottostante | Blur, tint, saturation ed eventuale grain; materiale ispirato ad Acrylic, non promessa di identità pixel Microsoft. |
| `MICA` | Wallpaper / background desktop | Materiale cached, non deve campionare continuamente finestre sottostanti. Variante alternativa se specificata e testata. |
| `AQUA` | Sorgente esplicita | Materiale grafico lucido/traslucido con gradienti e highlights definiti; distinguere il tema dei controlli Aqua dal materiale di composizione. |
| `LIQUID_GLASS` | Scena sottostante o backdrop consentito | Rifrazione, dispersione, bezel, rim, magnification, blur, grain, shadow. |

`AQUA` è un nome di progetto per un materiale/estetica da specificare con asset originali; non comporta importazione di asset Apple né uso di framework proprietari. `LIQUID_GLASS` usa algoritmi riadattati e testati, non una dichiarazione di riproduzione esatta di macOS.

### 7.2 Parametri privati

Le proprietà sono risolte per variante, ruolo e stato, poi convertite in un descrittore immutabile per il compositor.

| Campo | Tipo / unità | Vincolo iniziale proposto |
|---|---|---|
| `MATERIAL_TYPE` | enum | Solo tipi registrati e implementati. |
| `BACKDROP_SOURCE` | enum | NONE, SCENE_BELOW, WALLPAPER; mai una superficie arbitraria nominata dal tema. |
| `OPACITY` / `TINT_OPACITY` | UNORM16 | 0..1. Distinguere opacità del materiale da quella del contenuto client. |
| `TINT_COLOR` | ARGB32 | Convenzione alpha esplicita. |
| `FALLBACK_COLOR` | ARGB32 | Opaco e leggibile se l'effetto non è disponibile. |
| `BLUR_RADIUS` | Q16.16 DIP | 0..64 DIP iniziali; modificare solo con test e budget. |
| `SATURATION` | Q16.16 | 0..2 iniziali. |
| `DOWNSAMPLE` | enum | 1×/2×/4× o policy backend, non valore arbitrario. |
| `GRAIN` | UNORM16 | Intensità limitata; seed stabile. |
| `BEZEL` / `THICKNESS` | Q16.16 DIP | 0..128 iniziali, limitati alla geometria. |
| `REFRACTION` / `DISPERSION` | Q16.16 o UNORM16 secondo schema | Range esplicito, non NaN/Inf. |
| `MAGNIFICATION` | Q16.16 | 1..2 iniziali; campionamento bounded. |
| `RIM_INTENSITY` / `RIM_TINT` | tipo esplicito | Limiti documentati, deterministici. |

I range sono proposte conservative, da confermare sui profili e hardware target. Non sono limiti di Microsoft o Apple. Non permettere al tema di scegliere un codice shader, un indirizzo memoria, una DLL o un file esterno da eseguire. Il tema seleziona un algoritmo preimplementato nel compositor.

Per Liquid Glass partire dal renderer MIT già sviluppato in MicaNT (`tools/liquid_glass_effect.cpp`, `tools/liquid_glass_effect.hpp`, `include/micant/shared/liquid_glass.h`), dopo verifica della provenienza MacShell e delle licenze di ciascuna componente. Portare gli algoritmi, non l'IPC di MicaNT. Il backend deve usare le superfici e le transazioni M7. Per blur separabile, caching, damage e materiali wallpaper-only, studiare SaunaOS senza importarne il protocollo o il toolkit.

### 7.3 Composizione, sicurezza e fallback

Il compositor seleziona il backdrop esclusivamente da pixel appartenenti alla scena autorizzata nella sessione attiva e sotto la superficie. Non campionare altre sessioni, secure desktop, login, prompt privilegiati o contenuto protetto. L'asset `.msstyles` non è una capability.

Applicare il materiale sotto il contenuto appropriato, rispettando alpha premoltiplicato, regioni trasparenti, client background e clipping. Un tema non deve rendere automaticamente trasparente un contenuto Win32 opaco o alterare alpha/layering delle app. Per un controllo che necessita di glass live, USER32/COMCTL32 può pubblicare un descrittore autorizzato nel percorso di composizione esistente; una draw call su HDC arbitrario usa un fallback locale deterministico. Non introdurre API Windows inventate.

- Calcolare il footprint di blur, rifrazione, shadow e campionamento; espandere il damage considerando dipendenze fra superfici trasparenti e cambiamenti di geometria/tema/wallpaper. Non imporre full redraw sistematico.
- Cache regionali bounded per generazione di contenuto, materiale e geometria; invalidare solo quando necessario. Evitare copie fullscreen aggiuntive, hash superflui e allocazioni per frame.
- Backdrop wallpaper-only separato e riutilizzabile finché il wallpaper e i suoi parametri sono invariati; non riusare i pixel di una scena che contiene finestre.
- Direct scanout: una superficie GPU può restare diretta soltanto se nessun effetto o overlay necessita di campionarla e i criteri M7 restano validi. In caso contrario revocare il percorso diretto, attendere/sincronizzare la superficie e usare il fallback canonico già verificato. Non leggere un framebuffer stale o protetto.
- Implementare prima un backend CPU realmente eseguibile; utilizzare accelerazione GPU solo quando esiste un backend funzionale e misurato. Nessuno stub che dichiari accelerazione.
- Per High Contrast, reduced transparency, errori di memoria, assenza del backdrop o materiale non supportato, applicare fallback deterministico al colore opaco dichiarato o di sistema. Non far dipendere la leggibilità dalla disponibilità della GPU.

### 7.4 DWMAPI e precedenza

Non alterare la semantica pubblica Microsoft. `DWMWA_SYSTEMBACKDROP_TYPE` conserva i propri valori e comportamenti documentati quando implementati (AUTO, NONE, MAINWINDOW, TRANSIENTWINDOW, TABBEDWINDOW); non aggiungere valori Aqua/LiquidGlass alla enum ufficiale. Le API non supportate restituiscono l'errore appropriato e non successo fittizio. Non simulare la presenza di DWM, sync, blur o accelerazione.

Proposta di precedenza per decisioni grafiche LuceOS (distinta dall'ordine di ricerca delle proprietà MSStyles standard, che resta verificato in M8):

1. Sicurezza, sessione, proprietà del contenuto e limiti del backend: sempre vincolanti.
2. Policy di accessibilità, riduzione trasparenza/movimento e requisiti fullscreen.
3. Override dell'app tramite contratti Win32/DWM supportati, nei limiti previsti da tali contratti.
4. Proprietà private per modalità/ruolo/stato del tema corrente.
5. Proprietà MSStyles standard dove pertinenti e verificabili.
6. Default M8/M7, senza estensioni implicite.

Se l'app esplicitamente disabilita rounding, backdrop o transizioni mediante un contratto supportato, il tema non deve riabilitarli occultamente. Le impostazioni utente, come accent e modalità, selezionano la variante e gli override di policy: non modificano i file su disco. Gli attributi che non si possono rendere correttamente restano non implementati fino alla relativa evidenza.

**Gate G-MATERIAL:** materiali distinti e testati su scena deterministica; differenze visive motivate; nessuna lettura cross-session, nessuna regressione Win32/DComp/GPU; full/partial parity e budget memoria verificati. Il tema originale continua a caricarsi con tutte le estensioni assenti.

## 8. M12 — Animazioni, consolidamento e strumenti

Dopo il gate materiali, introdurre proprietà di transizione private: `ANIMATION_OPEN`, `CLOSE`, `MINIMIZE`, `RESTORE`, `DURATION_MS`, `CURVE`, `EFFECT_STRENGTH`, con enum chiusi e durata bounded (proposta 0..1000 ms, 0 disabilita). Effetti iniziali: None, Fade, Scale; Genie e altre transizioni soltanto quando il backend produce un risultato reale, verificabile e compatibile con input e lifecycle delle finestre. Studiare `wm_anim.c` di SaunaOS per snapshot e invalidazione, non sostituire il WM.

Il tema descrive la transizione, il compositor possiede stato temporale e scheduling. Nessun programma, script o shader caricato dal tema. Conservare `DWMWA_TRANSITIONS_FORCEDISABLED` quando supportato, risolvere reduce-motion, terminazione processo durante animazione, cambio tema e resize. Una chiusura non può trattenere una superficie senza limiti o impedire al processo di terminare.

Completare un tema nativo LuceOS con Light/Dark nello stesso file e materiali realmente verificati. L'editor grafico può essere sviluppato in parallelo dopo il congelamento dello schema M9; deve leggere/scrivere attraverso la toolchain canonica, preservare proprietà note e diagnosticare quelle sconosciute. Non aggiungere un runtime testuale o un secondo parser editor-only incoerente con il loader.

**Gate G-M12:** test animazioni deterministiche, tempo monotonic, disabilitazione, teardown e pixel parity; compatibilità originale M8 invariata, toolchain documentata e tema nativo redistribuibile. Le estensioni non ancora implementate non sono pubblicizzate come funzionanti.

---

## 9. Robustezza, risorse e protocollo di cambio tema (tutte le fasi)

### 9.1 Trattare ogni tema come input non fidato

Il parser deve essere testabile su host e usato in Ring 3. Preferire un modulo piccolo e senza dipendenze kernel; dove disponibile, eseguire l'importazione/decodifica in un processo con privilegi limitati, memoria e tempo limitati. Non eseguire codice da PE, non invocare loader ordinario, non seguire riferimenti a risorse esterne arbitrarie, traversal o reparse point non autorizzati. Non utilizzare la firma del file come sostituto della validazione.

Controlli obbligatori:

- Dimensione file, DOS/PE header, section table, RVA-to-file conversion, resource tree, profondità e quantità di nodi, duplicati e cicli.
- Offset/size e aritmetica checked per ogni struttura e record; niente overflow, underflow, unaligned read, OOB, letture oltre il mapping.
- Unicode e lunghezze, classi/parti/stati, enum, tipi, alignment, inheritance e riferimenti risorsa.
- Decode immagini con limiti di width/height/stride, pixel totali, formato, compressione e allocazione; non fidarsi delle dimensioni dichiarate. Rifiutare i payload malformati e decompression bomb.
- Limiti per property count, asset count, generazioni attive, heap/cache e durata decode. Definire nel profilo valori numerici espliciti dopo inventario delle fixture, con test appena sotto/sopra i limiti. Una proposta iniziale, non ancora misurata: file fino a 128 MiB, massimo 1 milione di record, 8192 px per asse e limite separato per byte decodificati per asset e per tema; verificare che la golden fixture rientri senza deroghe speciali.
- Non allocare il prodotto di larghezza × altezza × stride senza controlli; usare cache LRU con budget a byte, non soltanto numero di entry.
- Nessun percorso da file tema al kernel che esponga indirizzi, input privilegiato, mapping di superfici non autorizzate o scritture sullo stato della sessione.

La policy di importazione consente temi di terze parti non firmati da Microsoft, purché validi e autorizzati dall'utente, senza bypass delle protezioni del sistema host Windows. La firma può essere una informazione di provenienza; non trattare un tema come eseguibile attendibile.

### 9.2 Cambio tema atomico

1. Aprire il candidato in modalità dati non eseguibili; ottenere una vista coerente del file (evitare TOCTOU fra validazione e utilizzo).
2. Validare e costruire modello, risorse e variante; verificare budget, richieste e policy utente. Il tema attivo non cambia durante il parsing.
3. Pubblicare una nuova generazione con il solo coordinator autorizzato. Il WM riceve metriche/geometry/material descriptor validati e atomici; i consumer acquisiscono snapshot/handle con lifecycle esplicito.
4. Aggiornare le preferenze persistenti solo dopo esito positivo; invalidare cache e layout pertinenti; consegnare notifiche `WM_THEMECHANGED` secondo semantica supportata, senza lock globali durante callback o IPC.
5. Presentare almeno un frame coerente con la generazione; registrare esito e liberare risorse precedenti soltanto a fine letture. Gestire la riapertura di HTHEME e il crash/rundown del consumer.
6. In caso di errore, mantenere la generazione precedente (o fallback M7 se non esiste), registrare il motivo, permettere ripristino in Settings. Non lasciare metà delle app con metriche incompatibili o un tema corrotto selezionato al boot.

Un aggiornamento non richiede la sincronizzazione forzata di tutti i processi applicativi: un'app bloccata non deve bloccare il desktop o la pubblicazione. Le notifiche e i riferimenti obsoleti hanno timeout/rundown e responsabilità definite. Non esporre nuove proprietà di altre sessioni attraverso snapshot condivisi.

### 9.3 Policy del kernel e integrazione M7

Preservare il broker GUI, le syscall e le garanzie di ownership realizzate da M7. Nessun nuovo syscall necessario per leggere `.msstyles`; introdurre estensioni a contratti esistenti solo se indispensabili e validate. Win32k/broker non disegna blur, non esegue il parser, non contiene palette o asset tema.

Il compositor usa scene transaction, surface lifetime e frame acknowledgement già presenti. Un cambio tema non deve consentire al processo di scrivere pixel sopra il secure desktop o di trattenere la lease del display durante login/recovery. Il processo di boot/recovery usa il proprio fallback leggibile indipendentemente da temi esterni.

## 10. Piano di test e criteri di accettazione

### 10.1 Tre baseline distinte

| Baseline | Cosa dimostra | Cosa non dimostra |
|---|---|---|
| NovaOS M7, tema precedente/fallback | Nessuna regressione funzionale del sistema, input, geometrie, presentazione. | Fedeltà visiva al tema Windows. |
| Windows VM, fixture originale pinned | Semantica delle API e resa delle parti standard realmente disponibili nella build. | Identità dell'intero desktop NovaOS con Windows o supporto a ogni tema. |
| Tema nativo MSStyles+ e reference renderer | Correttezza dello schema e degli effetti privati, full/partial parity, Light/Dark. | Compatibilità di un file esteso con UXTheme proprietario Microsoft. |

### 10.2 Test automatizzati

1. **Parser/host:** fixture sintetiche positive e negative, allineamenti, record sconosciuti, troncamenti, resource tree malformato, dimensioni estreme, inheritance cycle, immagini corrotte, fuzzing (ASan/UBSan dove supportati). Copertura di tutte le sezioni, incluse versioni legacy e future.
2. **Golden parser:** dump della fixture originale, SHA-256 prima/dopo, inventario classi/risorse, proprietà effettive e segnalazione delle feature non supportate. Dump di un secondo tema differente per evitare hardcoding.
3. **Differential UXTheme:** programma Win32 x86/x64, query proprietà, origin, HRESULT, invalid handle, buffer sizes, class list, override, DPI con monitor configurati, theme reload e close/open handle. Non eseguire API non documentate come requisito di parità universale.
4. **Raster:** asset, sprite state, nine-slice, sizing, alpha, parent background, clipping, testo e font. Confrontare DIB/screenshot in scene fisse; registrare hash, diff e massimi errori. Nessun successo ottenuto soltanto con valori di ritorno.
5. **Controlli e WM in QEMU:** app native e Windows con corpus minimo, stati interattivi reali, titlebar active/inactive e caption buttons, resize, popup, menu, DPI, owner/child, session switch.
6. **Regressioni:** suite M7, selftest core/graphics, WoW64, DirectComposition, GPU direct present/fallback, applicazioni originali compatibili, input e recovery. Conservare la possibilità di riprodurre le suite con tema disattivato.
7. **Cambio tema:** Light/Dark e fallback, swap durante redraw/present/resize, app bloccata, apertura/chiusura handle e crash del loader o WM. Verificare che non crescano cache o generazioni senza limiti.
8. **Effetti M10–M12:** clipping e hit testing degli angoli, ombre, occlusione, blur e wallpaper-only, alpha, direct scanout eligibility, effetti disabilitati in secure desktop, timing animazioni e reduced motion.

La matrice di test deve essere congelata prima dell'integrazione del blocco. Ogni riga registra fixture, profilo Windows, API/classe/parte/stato, DPI, input, aspettativa, esito Windows, esito LuceOS, tolleranza predefinita e motivo, artifact privato/pubblico, commit. Le parti obbligatorie realmente presenti nel profilo non possono essere riclassificate a posteriori per far passare il gate.

### 10.3 Pixel parity e performance

Per controlli a immagini con sfondo e geometria deterministici, mirare all'identità dei pixel ove il contratto lo consenta. Verificare coordinate, margini, alpha, layout e stati indipendentemente dalle differenze di rasterizzazione del testo o asset DPI. Fissare prima del test eventuali tolleranze numeriche per rounding, font o backend, con motivazione. Conservare heatmap/diff e casi regressivi, non applicare una tolleranza globale che nasconda errori.

Per la scena completa confrontare rendering full e partial del medesimo stato, con identici input, tempo di animazione, seed grain e generazioni delle superfici. Studiare il damage verifier di SaunaOS come riferimento metodologico. Non cambiare algoritmo o proprietà del tema durante il confronto. Escludere soltanto elementi non deterministici dichiarati in anticipo.

Misurare baseline M7 e ogni milestone con hardware/configurazione QEMU identici: tempo di composizione full e partial (median/p95/p99), memoria residente e cache, numero di frame/pixel composti, byte trasferiti, latenza interazione e cambio tema, leak dopo cicli di reload. Distinguere TCG, KVM, VirtIO 2D, GPU host e hardware reale. Non assegnare obiettivi FPS assoluti senza evidenze: prima fissare budget dal baseline, poi verificare che non si superino i limiti documentati. Evitare cache illimitate per ottenere velocità apparente.

### 10.4 Politica di fallimento

- Un tema non valido non compromette boot o sessione; ritorno a last-known-good/fallback M7 con diagnostica.
- Una proprietà assente è distinta da proprietà ignota, errore di tipo o schema non supportato; le API rispondono secondo contratto.
- Una mancanza di supporto non si risolve aggiungendo costanti hardcoded per `aero.msstyles`, restituendo `S_OK` fittizio, usando una PNG statica dell'interfaccia o disabilitando test.
- Mancanza di VM, fixture o hardware è un limite esplicito. Non dichiarare un test superato senza esecuzione.

## 11. Organizzazione del repository e lavoro per blocchi

I path sono indicativi e vanno adattati al fork post-M7:

```text
userland/uxtheme/              # export Win32, handle, renderer e integrazione
  msstyles_resource.c          # reader resource-only
  msstyles_decode.c            # decoder formato moderno
  theme_model.c                # modello, proprietà e resolver
  theme_draw.c                 # rendering condiviso
  msstyles_extensions.c       # soltanto dopo gate M8
userland/user32/               # controlli, metriche, notifiche
userland/comctl32/             # common controls
<wm-ring3>/                    # percorso effettivo risultante da M7
  theme_bridge.c               # decorazioni / layout / generazioni
  material_engine.c            # soltanto M11
  window_animation.c          # soltanto M12
tools/msstyleinfo/             # parser host/guest e diagnostica
tools/msstylec/                # M9: compilatore offline
<theme-assets>/                # asset propri / redistribuibili, M9+
tests/fixtures/msstyles/       # solo input sintetici e redistribuibili
fixtures/private/msstyles/     # escluso da Git e release
docs/M8_MSSTYLES_THEME_ENGINE.md
docs/MSSTYLES_STATUS.md         # avanzamento, evidenze, decisioni
```

Non creare moduli paralleli se esistono già i proprietari corretti. Mantenere lo stile C e la build PE di NovaOS, riutilizzare i decoder/font/backend appropriati, non importare indiscriminatamente ReactOS/Wine/MicaNT.

### 11.1 Parallelizzazione autonoma

Dopo M7, l'orchestratore assegna ownership per decoder, modello/resolver, UXTheme renderer, controlli, WM e QA. Il formato e l'interfaccia del modello vengono concordati e temporaneamente congelati prima di implementazioni concorrenti. Usare Git worktree o branch isolati, integrare secondo dipendenze. Non modificare in parallelo gli stessi file/ABI senza coordinamento.

L'oracolo Windows, fixture sintetiche, fuzzing, inventario API, audit dei controlli e baseline possono procedere in parallelo. I consumer di UXTheme possono preparare test e adapter contro un contratto verificato; la validazione finale avviene sulla reale implementazione. Non assegnare a subagenti l'implementazione anticipata di MSStyles+ mentre il gate M8 è aperto. Il lavoro offline sul design non è un via libera all'integrazione.

Mantenere `docs/MSSTYLES_STATUS.md` aggiornato con revisione, ownership, milestone, profili, manifest di fixture senza asset proprietari, comandi, test realmente eseguiti, regressioni, limiti, commit e blocchi. In caso di interruzione, lasciare un checkpoint riprendibile.

### 11.2 Commit locali incrementali

Preservare modifiche preesistenti e concorrenti. Niente force push, reset distruttivi o push senza autorizzazione. Ogni commit comprende un blocco coerente con build/test pertinenti; non accumulare l'intera feature in una singola revisione.

Esempio di sequenza (non lista di commit già realizzati):

```text
docs(theme): record M7 baseline and Windows fixture profile
test(theme): add Windows differential visual style harness
feat(theme): add bounded PE resource-only reader
feat(theme): decode modern msstyles property records
feat(theme): implement class and variant property resolution
feat(uxtheme): add generation-bound theme handles and queries
feat(uxtheme): render standard themed backgrounds and text
feat(user32): integrate themed standard control painting
feat(comctl32): integrate visual styles with common controls
feat(wm): use standard WINDOW visual style parts
fix(theme): preserve DPI and live theme switching contracts
test(theme): verify unmodified Windows visual style compatibility
docs(theme): close G-MSSTYLE-ORIGINAL gate with evidence
feat(theme): add versioned LuceOS binary extension resource
feat(theme): support unified light and dark variants
tools(theme): compile native binary visual styles
feat(wm): resolve extended window geometry and shadow properties
feat(compositor): implement backdrop material descriptors
feat(compositor): add acrylic and wallpaper-only materials
feat(compositor): add aqua and liquid glass materials
feat(compositor): implement theme-selected window transitions
test(theme): verify extension compatibility and rendering parity
docs(theme): finalize M8-M12 theme architecture
```

Proseguire autonomamente dopo ogni gate superato; se un task è bloccato, continuare con attività indipendenti nel perimetro consentito. Correggere la causa radice, aggiungere test regressivi e aggiornare lo stato. Non considerare completato un blocco delegato finché non è integrato, verificato e committato.

## 12. Matrice di interoperabilità finale

| Input | Comportamento atteso |
|---|---|
| `.msstyles` Windows originale, profilo moderno verificato | Caricato senza modifiche, proprietà e parti standard supportate. |
| `.msstyles` moderno di terzi nel profilo | Stesso loader, validazione e fallback; nessuna promessa per file o classi fuori profilo. |
| `.msstyles` moderno senza variante Dark | Modalità disponibile/default, limitazione esplicita; niente inversione artificiale dei colori. |
| `.msstyles` MSStyles+ nativo | Light/Dark nello stesso file, proprietà private supportate e materiali verificati. |
| MSStyles+ con estensione futura non supportata ma ben formata | Standard-only se base valida e fallback consentito; segnalazione esplicita. |
| MSStyles+ corrotto | Rifiutare candidato, mantenere tema precedente/fallback. |
| `.msstyles` XP legacy v3 o formato fuori profilo | Rifiuto diagnostico, nessun parser legacy. |
| INI / GTK CSS / JSON | Non è un formato di stile runtime. Gli strumenti offline possono generarne un file binario compatibile. |
| Tema che include materiale o animazione non disponibile | Fallback deterministico, nessun crash, nessuna falsa dichiarazione di supporto. |

## 13. Definition of Done complessiva

M8 è completata al superamento di `G-MSSTYLE-ORIGINAL`, indipendentemente dal successivo sviluppo estetico. Le milestone M9–M12 sono sequenziali per gate e costituiscono l'estensione nativa successiva. Non retrodatare il completamento di M8 dopo aver aggiunto le estensioni.

- [ ] M7 completata e verificata; WM Ring 3 invariato come architettura.
- [ ] M8 PASS: golden fixture originale Windows 11 caricata direttamente e confronto con oracolo reale.
- [ ] Windows 10 verificato separatamente se dichiarato supportato.
- [ ] UXTheme, USER32, COMCTL32 e decorazioni WM usano lo stesso modello canonico.
- [ ] Profilo moderno supportato esplicitamente; formato XP legacy escluso.
- [ ] M9 PASS: schema binario privato versionato, un solo `.msstyles` nativo con Light/Dark, compiler e inspector.
- [ ] M10 PASS: geometria e ombre coerenti con hit test e DPI.
- [ ] M11 PASS: materiali implementati e misurati; fallback, damage e isolamento verificati.
- [ ] M12 PASS: animazioni effettive e opt-out; nessun claim per effetti non implementati.
- [ ] Golden fixture e test standard ancora PASS dopo tutte le estensioni.
- [ ] Nessun parsing tema nel kernel, nessuna esecuzione di PE tema, nessun secondo compositor.
- [ ] Nessun asset proprietario redistribuito senza autorizzazione; licenze e attribuzioni documentate.
- [ ] Build/test riproducibili, no regressioni note nel corpus, commit incrementali e report conclusivo con evidenze/limiti.

## 14. Riferimenti e limiti della specifica

**Contratti pubblici Microsoft (normativi per le API Win32, non per il formato interno MSStyles):**

- [Visual Styles](https://learn.microsoft.com/en-us/windows/win32/controls/themes-overview)
- [Parts and States](https://learn.microsoft.com/en-us/windows/win32/controls/parts-and-states)
- [Enabling Visual Styles](https://learn.microsoft.com/en-us/windows/win32/controls/cookbook-overview)
- [Using Visual Styles with Custom and Owner-Drawn Controls](https://learn.microsoft.com/en-us/windows/win32/controls/using-visual-styles)
- [UXTheme API reference](https://learn.microsoft.com/en-us/windows/win32/api/uxtheme/)
- [OpenThemeDataForDpi](https://learn.microsoft.com/en-us/windows/win32/api/uxtheme/nf-uxtheme-openthemedatafordpi)
- [DWMWINDOWATTRIBUTE](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute)
- [DWM_WINDOW_CORNER_PREFERENCE](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_window_corner_preference)
- [DWM_SYSTEMBACKDROP_TYPE](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_systembackdrop_type)
- [Apply rounded corners in desktop apps](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-rounded-corners)
- [PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)

**Formato interno e implementazioni open source (riferimenti empirici da verificare sulle fixture):**

- [msstyleEditor](https://github.com/nptr/msstyleEditor) e [.msstyles Format](https://github.com/nptr/msstyleEditor/wiki/.msstyles-Format). Il marker 4, la struttura dei record e il significato delle mappe derivano da reverse engineering pubblico, non da una specifica Microsoft completa. Verificare ogni particolare prima dell'uso normativo.
- [NovaOS](https://github.com/dean-plude/NovaOS), revisione upstream `ed7fc701269677ea8d45e93420690d93eac9edb8` per l'inventario iniziale. Il branch post-M7 sarà la base effettiva di implementazione.
- [MicaNT: Liquid Glass](https://github.com/luca-saggese/MicaNT/blob/main/tools/liquid_glass_effect.cpp), [descrittore](https://github.com/luca-saggese/MicaNT/blob/main/include/micant/shared/liquid_glass.h). Studiare a partire da M11; rispettare MIT e licenze dei componenti derivati.
- [SaunaOS: wm_glass.c](https://github.com/eveningworks/saunaos/blob/main/userland/apps/system/toywm/wm_glass.c), [ugfx_blur.c](https://github.com/eveningworks/saunaos/blob/main/userland/libs/ui/ugfx_blur.c), [wm_anim.c](https://github.com/eveningworks/saunaos/blob/main/userland/apps/system/toywm/wm_anim.c), [GUI regression tests](https://github.com/eveningworks/saunaos/tree/main/tools/tests/gui). Riferimenti per materiali, ottimizzazioni e verifica, non dipendenze runtime.
- [Wine UXTheme](https://github.com/wine-mirror/wine/tree/master/dlls/uxtheme) e [ReactOS UXTheme](https://github.com/reactos/reactos/tree/master/dll/win32/uxtheme) come riferimenti per comportamento e test delle API; verificare versione effettivamente supportata e licenza prima di qualunque riutilizzo. Non importare un parser legacy solo perché disponibile.

I nomi `MSStyles+`, `msstylec`, `msstyleinfo`, la risorsa privata, lo schema v1, i range numerici, le suddivisioni M9–M12 e la scelta della build Windows 11/10 sono decisioni progettuali proposte. Non sono standard Microsoft o componenti esistenti del fork. Non sono stati verificati direttamente i byte di `aero.msstyles` perché il file originale non è stato fornito, né è stata eseguita una VM Windows/QEMU in questa fase di progettazione. La verifica iniziale M8.0 deve risolvere questi limiti prima di congelare l'implementazione. Nessuna modifica è stata apportata ai repository.

**Direttiva per l'agente:** implementare e dimostrare prima il Visual Style originale di Windows con il file intatto; preservare la compatibilità a ogni commit; soltanto quando il gate M8 è realmente superato introdurre le estensioni binarie LuceOS. Un tema nativo esteso non è un sostituto della golden fixture Microsoft. Nessuna funzionalità estetica ha precedenza su una base Win32 corretta e verificata.
