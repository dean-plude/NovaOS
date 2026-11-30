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

## Verifiche e limiti

- Quattro test host sono passati su macOS con ASan e UBSan e `NOVA_MSSTYLES_FIXTURE` impostata sul file originale. Coprono fixture sintetiche PE32/PE32+, varianti, ereditarietà, framing, risorse malformate e inventario originale. L'hash coincide prima e dopo l'esecuzione.
- Compilazione e linking COFF di UXTheme, USER32, COMCTL32, `msstyleinfo` e `themetest` per x64 e x86. Il controllo dei manifest di build è passato.
- La build macOS parte da un export di `main` `37139c5a` su APFS case-sensitive. Questo preserva i nomi distinti richiesti dagli include WinUI e KMDF e lascia intatte le modifiche locali. KMDF e UMDF usano `NOVA_MINGW_INCLUDE`. Per i sorgenti WinUI invariati sono stati riusati oggetti della build macOS precedente. La configurazione locale di verifica esclude NetSurf.
- Il file fornito contiene riferimenti a stringhe e font che non risiedono nel PE. Le query restituiscono l'assenza del dato e, durante il paint, GDI può usare il font del DC. Non è stato fornito il companion `.mui`.
- La redirezione fra COMCTL32 classica e v6 tramite activation context resta limitata all’implementazione preesistente del loader.
- La geometria delle decorazioni usa le stesse dimensioni e aree di hit test del window manager. L'oracolo Windows e la certificazione di parità restano aperti, così come le opzioni di disegno fuori dal corpus verificato.
