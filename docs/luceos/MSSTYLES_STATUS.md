# Stato di M8 — Visual Styles binari

Baseline del lavoro su `main` `0eddbb71`, con il reader PE già presente e il compositor Ring 3 derivato da M7. La build di verifica usa `NOVA_WM_SCENE_TEST=ON` e `NOVA_WM_SURFACES_ONLY=ON`.

## Fixture e inventario

La fixture fornita è un PE32+ x64 di 1.491.088 byte. Il suo SHA-256 è `7688fe0d80089f04eba381ecd853ab84b00dbd7e5d1d42b7ec724a3ba2332010`. L'analisi host ha rilevato `PACKTHEM_VERSION=4`, la variante `Normal` / `NormalColor` / `NormalSize`, 338 classi, 8.979 record della variante, 14 record `RMAP`, 1.267 risorse `IMAGE` e 3 `STREAM`. Revisione Windows, UBR e lingua non sono stati forniti. La fixture e gli screenshot che ne contengono le risorse risiedono nell'area locale di test.

## Implementazione

| Blocco | Stato |
| --- | --- |
| Container e modello | Lettura PE32/PE32+ come dati, risorse con limiti verificati, varianti, base class, fallback classe/parte/stato e cache del resolver. `msstyleinfo` elenca classi, record e risorse su host e guest. |
| UXTheme e GDI | Handle associati alla generazione, query tipizzate, override HWND, dimensioni e testo. Il renderer decodifica PNG/BMP e stream con atlas, seleziona sprite e DPI, usa clipping, alpha e nine-slice tramite GDI. |
| Attivazione | `NovaApplyTheme` convalida i byte prima della pubblicazione. Il Registry per utente conserva percorso, digest, variante e generazione. I consumer mantengono il proprio snapshot e le finestre ricevono `WM_THEMECHANGED`. |
| Decorazioni | Il compositor disegna le parti `WINDOW` nelle aree di caption, bottoni e bordi definite dalla geometria M7, scalando gli asset con il target. Le parti senza disegno disponibile usano il percorso classico. |

## Verifiche e limiti

- Su macOS, il decoder ha letto `aero.msstyles` con ASan e UBSan. I quattro test host coprono fixture sintetiche PE32/PE32+, varianti e ereditarietà, framing e risorse malformate. L'hash della fixture coincide prima e dopo l'esecuzione.
- Compilazione mirata COFF del decoder, del renderer e delle API per x64 e x86. Il controllo dei manifest di build è passato.
- L'ambiente di build usa un volume APFS case-sensitive per gli header generati di WinUI. Su un volume case-insensitive l'include generato `weakreference.h` collide con quello di destinazione.
- Il file fornito contiene riferimenti a stringhe e font che non risiedono nel PE. Le query restituiscono l'assenza del dato e, durante il paint, GDI può usare il font del DC. Non è stato fornito il companion `.mui`.
- La geometria delle decorazioni usa le stesse dimensioni e aree di hit test del window manager. L'oracolo Windows e la certificazione di parità restano aperti, così come le opzioni di disegno fuori dal corpus verificato.
