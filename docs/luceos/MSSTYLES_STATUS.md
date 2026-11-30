# Stato di M8 — Visual Styles binari

Baseline del lavoro su `main` `0eddbb71`, con il reader PE già presente e il compositor Ring 3 derivato da M7. La build di verifica usa `NOVA_WM_SCENE_TEST=ON` e `NOVA_WM_SURFACES_ONLY=ON`.

## Fixture e inventario

La fixture fornita è un PE32+ x64 di 1.491.088 byte. Il suo SHA-256 è `7688fe0d80089f04eba381ecd853ab84b00dbd7e5d1d42b7ec724a3ba2332010`. L'analisi host ha rilevato `PACKTHEM_VERSION=4`, la variante `Normal` / `NormalColor` / `NormalSize`, 338 classi, 8.979 record della variante, 14 record `RMAP`, 1.267 risorse `IMAGE` e 3 `STREAM`. Revisione Windows, UBR e lingua non sono stati forniti. La fixture e gli screenshot che ne contengono le risorse risiedono nell'area locale di test.

## Implementazione

| Blocco | Stato |
| --- | --- |
| Container e modello | Lettura PE32/PE32+ come dati, risorse con limiti verificati, varianti, base class, fallback classe/parte/stato e cache del resolver. `msstyleinfo` elenca classi, record e risorse su host e guest. |
| UXTheme e GDI | Handle associati alla generazione, query tipizzate, override HWND, dimensioni e testo. Il renderer decodifica PNG/BMP e stream con atlas, seleziona sprite e DPI, usa clipping, alpha e nine-slice tramite GDI. |
| Controlli | USER32 usa UXTheme per pulsanti, edit, combo, listbox, scrollbar e menu. COMCTL32 usa lo stesso renderer per ListView, TreeView, TabControl, ProgressBar, TrackBar, Toolbar, Header, StatusBar, UpDown e Tooltip. I tooltip supportano tracking esplicito, hover e callback ANSI e Unicode. |
| Attivazione | `NovaApplyTheme` convalida i byte prima della pubblicazione. Il Registry per utente conserva percorso, digest, variante e generazione. I consumer mantengono il proprio snapshot e le finestre ricevono `WM_THEMECHANGED`. |
| Decorazioni | Il compositor disegna le parti `WINDOW` nelle aree di caption, bottoni e bordi definite dalla geometria M7, scalando gli asset con il target. Le parti senza disegno disponibile usano il percorso classico. |

## Verifiche eseguite

| Verifica | Esito |
| --- | --- |
| Build macOS | Kernel e immagine avviabile prodotti con LLVM 18, userland x64 e WoW64. I sorgenti del motore e dei consumer corrispondono a `37139c5a`. Per la generazione dell’immagine è inclusa anche la correzione di build `0f97fe72`. |
| QEMU 11.1.3, compositor Ring 3 | Avvio alla risoluzione di 1920 × 1080 e scala 1. La gallery e Notepad mostrano decorazioni `WINDOW` della fixture. La caption della stessa finestra cambia raster passando al classico. |
| Fixture originale, x64 e WoW64 | 21 su 22 prove DIB hanno modificato pixel. `LISTVIEW` parte 1, stato 3, è assente nella classe base e usa il fallback. La variante con namespace `Explorer::ListView` contiene quella parte. |
| Persistenza dopo riavvio | Con la stessa unità dati e un nuovo processo compositor Ring 3, la gallery x64 aperta senza parametri ha riutilizzato Aero e ridisegnato 21 parti su 22. |
| Cambio dal vivo | Applicazione del tema originale, sostituzione con una fixture sintetica differente, riapplicazione di Aero e passaggio al classico. Il tema malformato ha restituito `0x8007000D` lasciando attivo Aero. La disattivazione da WoW64 ha notificato anche il processo x64 già aperto. Il classico ha prodotto zero disegni DIB tematici. |

Le catture a pieno schermo e i log QEMU sono in `build/m8/evidence/`. `desktop-aero.png` mostra la caption attiva di Notepad e quella inattiva della gallery. `gallery-x64-aero.png`, `gallery-x86-aero.png`, `gallery-x86-classic.png` e `gallery-aero-after-reboot.png` documentano i due ABI, il fallback e la persistenza. `qemu-gallery.log` e `serial.log` contengono le prove per classe, parte e stato. Il digest dell’originale e quello della copia sul disco dati coincidevano anche dopo l’arresto di QEMU. I file originali e le catture restano locali.

## Riproduzione

Sul Mac, eseguire le prove del modello con `NOVA_MSSTYLES_FIXTURE=/percorso/aero.msstyles python3 tests/tools/test_msstyles.py`. Nel guest, copiare il file intatto su un’unità dati privata e aprire `C:\Programs\themetest.exe C:\Tests\aero.msstyles`. Aprire `C:\Programs\x86\themetest.exe` per verificare la selezione condivisa. La gallery espone i pulsanti Apply theme e Classic per verificare il cambio dal vivo.

## Build e limiti

- Quattro test host sono passati su macOS con ASan e UBSan e `NOVA_MSSTYLES_FIXTURE` impostata sul file originale. Coprono fixture sintetiche PE32/PE32+, varianti, ereditarietà, framing, risorse malformate e inventario originale. L'hash coincide prima e dopo l'esecuzione.
- Compilazione e linking COFF di UXTheme, USER32, COMCTL32, `msstyleinfo` e `themetest` per x64 e x86. Il controllo dei manifest di build è passato.
- La build macOS parte da un export di `main` `37139c5a` su APFS case-sensitive. Questo preserva i nomi distinti richiesti dagli include WinUI e KMDF e lascia intatte le modifiche locali. KMDF e UMDF usano `NOVA_MINGW_INCLUDE`. Per i sorgenti WinUI invariati sono stati riusati oggetti della build macOS precedente. La configurazione locale di verifica esclude NetSurf e usa il payload DOS precompilato della baseline tramite `NOVA_MSDOS_PAYLOAD`.
- Il file fornito contiene riferimenti a stringhe e font che non risiedono nel PE. Le query restituiscono l'assenza del dato e, durante il paint, GDI può usare il font del DC. Non è stato fornito il companion `.mui`.
- La redirezione fra COMCTL32 classica e v6 tramite activation context resta limitata all’implementazione preesistente del loader.
- `HTTB_SIZINGTEMPLATE`, i glifi da font e le opzioni avanzate di compositing del testo restano fuori dalla compatibilità verificata.
- La geometria delle decorazioni usa le stesse dimensioni e aree di hit test del window manager. Il gate comparativo `G-MSSTYLE-ORIGINAL` resta aperto per l’oracolo Windows, la parità e le configurazioni DPI oltre la scala verificata in QEMU.
