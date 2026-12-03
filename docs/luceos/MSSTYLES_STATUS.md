# Stato di M8 — Visual Styles binari

## Baseline audit storico `fdcceecb` (2026-12-01)

Il checkout attuale è `main` a `fdcceecb8d7a8ba4b660b45be83f37eda4ddc66d`, un commit avanti a `origin/main`; le modifiche locali preesistenti sono state preservate. La fixture Aero 11 24H2 resta a SHA-256 `41dccfde125e68a229faa9413d6d19b3a0b26a17c472553ed1251cdabd3ea19a`. I companion MUI esistono, ma il renderer non li carica. Non sono disponibili metadati verificati per build/UBR, provenienza e firma, né un oracolo Windows.

Verifiche host rieseguite su questo HEAD: `test_msstyles.py` con la fixture originale (4 test), `test_msstylec.py` (3), `test_wm_click.py` (1), `test_uxtheme_sysprops.py` (1), `tools/build_userland.py --check` e `make -C tools/msstyleinfo`: tutte passate. `test_msstyles.py` passa anche compilando i probe con ASan+UBSan. Un run mirato del parser ha accettato la fixture e rifiutato quattro input malformati senza diagnostiche sanitizer; LeakSanitizer non è stato verificato perché `detect_leaks=1` non è supportato da questo runtime macOS. La nuova gallery `themetest` compila in sintassi x64/x86 e ora interroga 96/120/144/192 DPI, ma il guest non è stato ricostruito né eseguito. Sono controlli host e non chiudono il gate guest/API. La configurazione CMake esistente in `build/` è Debug, Unix Makefiles, `NOVA_WM_SCENE_TEST=ON` e `NOVA_WM_SURFACES_ONLY=ON`; nessuna riconfigurazione o build completa è stata avviata.

I checkpoint funzionali `283b41f5` e `59d2cfd8` sono integrati su `main`: il parser distingue le stringhe vuote dalle risorse assenti; `GetThemeSysInt` e `GetThemeSysBool` leggono proprietà tipizzate dalla classe globale SysMetrics. La selezione COMCTL32 classica/v6 rimane bloccata dalla mancanza di activation context e redirezione manifest in kernel32/loader; non è stata forzata una selezione globale. La gallery ora prepara i probe DPI richiesti, in attesa di build guest e confronto.

La revisione corrente del documento M7 continua a lasciare aperti lifecycle e relazioni ordinarie fra finestre nel kernel e percorsi di compatibilità fuori dal contratto Ring 3. M8 non può quindi dichiarare superato il prerequisito. La fixture iniziale con hash `7688fe0d...` è stata poi ritrovata in `/Users/lvx/Downloads/aero.msstyles`; il digest corrisponde e la copia guest conserva lo stesso hash. Anche la fixture 24H2 è presente e immutata. Il ledger dettagliato, inclusi i limiti delle verifiche, è in [`M8_COMPLETION_LEDGER.md`](M8_COMPLETION_LEDGER.md).

## Prosecuzione su `master` — 2026-12-01

Il lavoro è sul branch locale `master` (tracking `origin/main`), senza push. I checkpoint `283b41f5` e `59d2cfd8` coprono stringhe vuote MSStyles e system metrics UXTheme; `32d94c0f` aggiunge i probe DPI della gallery. `themetest` interroga `OpenThemeDataForDpi` per BUTTON e WINDOW caption/close a 96, 120, 144 e 192 DPI.

La build incrementale completa via `scripts/build-macos.sh --jobs 8` è riuscita. Una prima ripetizione aveva esposto una parentesi di chiusura mancante nel blocco diagnostico locale di `theme_draw.c`; corretta la sintassi, la build kernel/userland/bootloader/immagine è passata con 236/238 cacheable calls hit. Le modifiche locali a `kernel/wm/frame.c`, `userland/programs/nova-wm/theme_frame_dc.c` e la diagnostica in `userland/uxtheme/theme_draw.c` sono state preservate; non sono incluse nel commit QA.

La prova QEMU aggiornata, con immagine `build/nova.img` e copia di lavoro separata dei dati, ha passato x64 e WoW64: rendering del tema originale, fallback Classic, rifiuto del file malformato, cambio visivo con fixture sintetica, propagazione del cambio tra processi e persistenza dopo reboot. I probe DIB BUTTON/WINDOW caption/close hanno disegnato 12/12 casi per ABI alle quattro DPI richieste. Il caso base `LISTVIEW` part 1/state 3 resta assente e usa fallback. Log e schermate sono locali in `build/m8/evidence-rerun-master-dpi/`; il confronto Windows e la geometria WM multi-monitor/per-DPI restano aperti.

La regressione `test_msstyles_standard_frame.py` passa sulla fixture Windows originale e sul log QEMU: i quattro ID Aqua `0x7f01–0x7f04` non si risolvono su WINDOW caption attiva/inattiva, le query runtime restituiscono not-found e il WM applica le metriche standard di fallback. Questa evidenza riguarda la fixture originale testata e non sostituisce la verifica Windows di hit testing.

Il checkpoint più recente aggiunge la gestione di rettangolo, flag, origini DC e ripristino DC per `DrawThemeParentBackground[Ex]`; `HTTB_SIZINGTEMPLATE` seleziona i margini di ridimensionamento del tema e prevale sui margini di sistema. I test wrapper host, la build incrementale e il rerun QEMU con reboot passano. Restano aperti il confronto con Windows, la semantica completa delle API UXTheme, `DrawThemeIcon`, glifi di font e la verifica runtime specifica dell'hit-test sizing-template.

L'ultima build ha prodotto `build/nova.img` SHA-256 `9c5558b1fed64d9b72c62dffc1f9eaf97d53b6e5bcadddffa4c058dc45752acc`. Il rerun QEMU su fixture originale ha ripassato rendering x64/WoW64, invalid fallback, cambio live, DPI API 96/120/144/192 e persistenza Aero dopo reboot. La gallery continua a mostrare il fallback del solo campione base `LISTVIEW` part 1/state 3; la matrice non misura geometria monitor DPI né parità Windows.

Baseline del lavoro su `main` `0eddbb71`, con il reader PE già presente e il compositor Ring 3 derivato da M7. La build di verifica usa `NOVA_WM_SCENE_TEST=ON` e `NOVA_WM_SURFACES_ONLY=ON`.

## Fixture e inventario

La fixture singola iniziale è un PE32+ x64 di 1.491.088 byte. Il suo SHA-256 è `7688fe0d80089f04eba381ecd853ab84b00dbd7e5d1d42b7ec724a3ba2332010`. L'analisi host ha rilevato `PACKTHEM_VERSION=4`, la variante `Normal` / `NormalColor` / `NormalSize`, 338 classi, 8.979 record della variante, 14 record `RMAP`, 1.267 risorse `IMAGE` e 3 `STREAM`. Revisione Windows, UBR e lingua non sono stati forniti. La fixture e gli screenshot che ne contengono le risorse risiedono nell'area locale di test.

L'archivio completo `aero11-24H2.7z` aggiunto successivamente contiene un altro `aero.msstyles` PE32+ di 1.491.088 byte, `aero11-24H2.theme`, `aero.msstyles.mui`, `aerolite.msstyles.mui`, `shellstyle.dll`, `shellstyle.dll.mui` e `ThemeTool.exe`. Il suo `.theme` seleziona `NormalColor` / `NormalSize`, indica `SystemMode=Dark` e `AppMode=Dark`, e punta a `Themes\aero11-24H2\aero.msstyles`. Il digest del `.msstyles` è `41dccfde125e68a229faa9413d6d19b3a0b26a17c472553ed1251cdabd3ea19a`, diverso dalla fixture iniziale. Il parser host rileva `PACKTHEM_VERSION=4`, 338 classi, 8.993 record della variante e 1.287 risorse totali. Tutti i file estratti restano in `build/m8/evidence/aero11-24H2/`; la prova QEMU descritta sotto seleziona questo file dalle Impostazioni.

## Implementazione

| Blocco | Stato |
| --- | --- |
| Container e modello | Lettura PE32/PE32+ come dati, risorse con limiti verificati, varianti, base class, fallback classe/parte/stato e cache del resolver. `msstyleinfo` elenca classi, record e risorse su host e guest. |
| UXTheme e GDI | Handle associati alla generazione, query tipizzate, override HWND, dimensioni e testo. Il renderer decodifica PNG/BMP e stream con atlas, seleziona sprite e DPI, usa clipping, alpha e nine-slice tramite GDI. |
| Controlli | USER32 usa UXTheme per pulsanti, edit, combo, listbox, scrollbar e menu. COMCTL32 usa lo stesso renderer per ListView, TreeView, TabControl, ProgressBar, TrackBar, Toolbar, Header, StatusBar, UpDown e Tooltip. I tooltip supportano tracking esplicito, hover e callback ANSI e Unicode. |
| Attivazione | `NovaApplyTheme` convalida i byte prima della pubblicazione. Il Registry per utente conserva percorso, digest, variante e generazione. I consumer mantengono il proprio snapshot e le finestre ricevono `WM_THEMECHANGED`. |
| Impostazioni | Personalizzazione mostra la selezione attiva tramite `GetCurrentThemeName`, apre un file `.msstyles`, passa al classico e riattiva l’ultimo tema. Il percorso dell’ultimo file scelto è salvato nelle preferenze personali dell’utente. |
| Decorazioni | Il compositor disegna le parti `WINDOW` nelle aree di caption, bottoni e bordi definite dalla geometria M7, scalando gli asset con il target. Le parti senza disegno disponibile usano il percorso classico. |

## Verifiche eseguite

| Verifica | Esito |
| --- | --- |
| Build macOS | Kernel e immagine avviabile prodotti con LLVM 18, userland x64 e WoW64. I sorgenti del motore e dei consumer corrispondono a `37139c5a`. Per la generazione dell’immagine è inclusa anche la correzione di build `0f97fe72`. |
| QEMU 11.1.3, compositor Ring 3 | Avvio alla risoluzione di 1920 × 1080 e scala 1. La gallery e Notepad mostrano decorazioni `WINDOW` della fixture. La caption della stessa finestra cambia raster passando al classico. |
| Fixture originale, x64 e WoW64 | 21 su 22 prove DIB hanno modificato pixel. `LISTVIEW` parte 1, stato 3, è assente nella classe base e usa il fallback. La variante con namespace `Explorer::ListView` contiene quella parte. |
| Archivio Aero 11 24H2 | Inventario host completato e quattro test modello passati con la nuova fixture. Quattro test passano anche con la fixture iniziale. La pagina Impostazioni in QEMU seleziona il file dal dialogo `.msstyles`, mostra il percorso attivo e consente di passare a Classic e riabilitarlo. Questa prova non certifica la parità pixel/API con Windows. |
| Persistenza dopo riavvio | Con la stessa unità dati e un nuovo processo compositor Ring 3, la gallery x64 aperta senza parametri ha riutilizzato Aero e ridisegnato 21 parti su 22. |
| Cambio dal vivo | Applicazione del tema originale, sostituzione con una fixture sintetica differente, riapplicazione di Aero e passaggio al classico. Il tema malformato ha restituito `0x8007000D` lasciando attivo Aero. La disattivazione da WoW64 ha notificato anche il processo x64 già aperto. Il classico ha prodotto zero disegni DIB tematici. |
| Impostazioni x64 e WoW64 | `settings.exe` compilato e collegato per entrambe le architetture. In QEMU il controllo interno ha superato 157 verifiche; il dialogo nativo seleziona `C:\Tests\aero11-24H2\aero.msstyles`, il percorso attivo viene mostrato, Classic disabilita il tema e Enable lo riattiva. |

Le catture a pieno schermo e i log QEMU sono in `build/m8/evidence/`. `desktop-aero.png` mostra la caption attiva di Notepad e quella inattiva della gallery. `gallery-x64-aero.png`, `gallery-x86-aero.png`, `gallery-x86-classic.png` e `gallery-aero-after-reboot.png` documentano i due ABI, il fallback e la persistenza. `qemu-gallery.log` e `serial.log` contengono le prove per classe, parte e stato. Il digest dell’originale e quello della copia sul disco dati coincidevano anche dopo l’arresto di QEMU. I file originali e le catture restano locali.

## Riproduzione

Sul Mac, eseguire le prove del modello con `NOVA_MSSTYLES_FIXTURE=/percorso/aero.msstyles python3 tests/tools/test_msstyles.py`. Nel guest, copiare il file intatto su un’unità dati privata e aprire `C:\Programs\themetest.exe C:\Tests\aero.msstyles`. Aprire `C:\Programs\x86\themetest.exe` per verificare la selezione condivisa. La gallery espone i pulsanti Apply theme e Classic per verificare il cambio dal vivo.

## Build e limiti

- Quattro test host sono passati su macOS con ASan e UBSan e `NOVA_MSSTYLES_FIXTURE` impostata sul file originale. Coprono fixture sintetiche PE32/PE32+, varianti, ereditarietà, framing, risorse malformate e inventario originale. Sulla variante Aero 11 24H2 e sulla fixture iniziale sono passati anche i quattro test host senza sanitizer. Il controllo dell'inventario locale accetta conteggi specifici per ciascuna variante.
- Compilazione e linking COFF di UXTheme, USER32, COMCTL32, `msstyleinfo` e `themetest` per x64 e x86. Il controllo dei manifest di build è passato.
- La build macOS parte da un export di `main` `37139c5a` su APFS case-sensitive. Questo preserva i nomi distinti richiesti dagli include WinUI e KMDF e lascia intatte le modifiche locali. KMDF e UMDF usano `NOVA_MINGW_INCLUDE`. Per i sorgenti WinUI invariati sono stati riusati oggetti della build macOS precedente. La configurazione locale di verifica esclude NetSurf e usa il payload DOS precompilato della baseline tramite `NOVA_MSDOS_PAYLOAD`.
- Il renderer non carica ancora i companion `.mui` né interpreta il file `.theme` dell'archivio. Le stringhe e i font esterni non disponibili dalle query possono ancora ricadere sul font del DC.
- Il gate `G-MSSTYLE-ORIGINAL` resta aperto: il pacchetto allegato è etichettato 24H2, ma non include i metadati UBR/firma richiesti e qui non è disponibile un oracolo Windows per confrontare HRESULT e pixel. La seconda variante 24H2 ha inventario e test host, non una prova guest.
- La redirezione fra COMCTL32 classica e v6 tramite activation context resta limitata all’implementazione preesistente del loader.
- `HTTB_SIZINGTEMPLATE`, i glifi da font e le opzioni avanzate di compositing del testo restano fuori dalla compatibilità verificata.
- La geometria delle decorazioni usa le stesse dimensioni e aree di hit test del window manager. Il gate comparativo `G-MSSTYLE-ORIGINAL` resta aperto per l’oracolo Windows, la parità e le configurazioni DPI oltre la scala verificata in QEMU.
