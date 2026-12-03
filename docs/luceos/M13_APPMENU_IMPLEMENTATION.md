# LuceOS — M13: implementazione nativa di AppMenu

**Versione:** 1.0 · **Data:** 30 novembre 2026  
**Stato:** specifica tecnica proposta, non implementazione  
**Destinazione nel repository:** `docs/luceos/aquashell/M13_APPMENU_IMPLEMENTATION.md`  
**Baseline ispezionata:** `luca-saggese/LuceOS`, `main`, commit `2dc8afb35e6cef93bd7db567628f156b9817d475`  
**Licenza prevista del nuovo codice:** Apache-2.0, coerente con LuceOS, salvo componenti preesistenti con licenze proprie.

## 1. Obiettivo e perimetro

Implementare AppMenu, ossia una modalità alternativa di presentazione della barra dei menu Win32: la shell mostra nella propria barra globale il menu appartenente alla finestra applicativa selezionata. Il menu rimane un normale menu Win32; non diventa un oggetto della shell.

La decisione architetturale fondamentale è che il modello del menu (`Menu`, `MItem`, testi, stati, sottomenu e dati applicativi) resta **nella memoria privata del processo applicativo**. L'applicazione continua a crearlo e modificarlo attraverso USER32, esattamente come prima. USER32 rende gli handle interrogabili anche da altri processi, notifica i cambiamenti e gestisce la modalità di presentazione. La shell non possiede né modifica il modello autorevole.

Requisiti vincolanti:

- Nessun cambiamento richiesto alle applicazioni Win32 con menu standard supportati.
- `GetForegroundWindow()`, `GetMenu()`, `GetMenuItemCount()`, `GetMenuItemInfoW()` e `GetSubMenu()` funzionano anche quando la shell e l'applicazione sono processi differenti, nei limiti della sicurezza e della compatibilità Win32 verificata.
- `WM_NOVAMENUCHANGED` comunica **soltanto l'HWND della finestra interessata in `wParam`**; `lParam` è zero.
- Con AppMenu attivo e utilizzabile, il menu standard non viene né disegnato né conteggiato nella non-client area della finestra. L'area client recupera lo spazio. `GetMenu(hwnd)` continua a restituire l'HMENU associato.
- Quando AppMenu viene disabilitato, la shell viene sostituita o perde la propria disponibilità, la presentazione locale viene ripristinata automaticamente.
- Explorer conserva per impostazione predefinita il menu tradizionale. Aqua Shell potrà attivare AppMenu; qualunque shell autorizzata potrà utilizzare lo stesso contratto.
- Nessun `appmenuservice.exe`, nessun database autorevole duplicato dei menu, nessuna logica AppMenu in `nova-wm.exe`.
- Nessuna DLL injection, hook invasivo, patch di applicazioni, lettura arbitraria di memoria remota o imitazione del menu attraverso OCR/accessibilità non necessaria.

La specifica riguarda **solo AppMenu**. Sono esclusi Dock, Launchpad, Spotlight, Finder, Control Center, redesign delle finestre, Liquid Glass, nuove skin e una reimplementazione generale di UI Automation. I menu custom non riconducibili a HMENU restano locali. Non importare codice o asset WacOS. Il test iniziale può usare una shell minimale già disponibile o una fixture Win32, senza costruire Aqua Shell completa.

Prerequisito architetturale: M7 verificata, compositor dedicato Ring 3, USER broker canonico e shell sostituibile. Il piano complessivo colloca questa attività in M13; non dipende tecnicamente da Liquid Glass o dalle estensioni MSStyles+ per il test funzionale iniziale. Il rendering deve utilizzare le API e il renderer comune già disponibili, senza creare un Theme Engine specifico per AppMenu.

## 2. Stato reale del sorgente e gap

L'audit statico della revisione indicata ha individuato questi punti di integrazione. I numeri di riga si riferiscono a quella revisione, non sono API stabili.

| Sorgente | Evidenza | Intervento |
|---|---|---|
| `userland/user32/menu.c:12–58` | `Menu` e `MItem` sono allocati localmente; `HMENU` è il puntatore a `Menu`; `M()` usa `handle_live()` | Separare l'identità pubblica dall'indirizzo privato; mantenere il modello nel processo |
| `menu.c:67–473` | Mutatori e lettori agiscono sul modello locale | Identità opaca, sincronizzazione, query remote, notifiche dopo commit |
| `menu.c:478–501` | `GetMenu()` legge `W(h)->menu`; `SetMenu()` e `DrawMenuBar()` aggiornano la geometria | Lookup cross-process, associazione pubblicata e invalidazione corretta |
| `menu.c:555–712` | Layout, altezza, disegno, hit test e informazioni geometriche della barra | Un unico predicato di presentazione locale; nessun rettangolo locale fittizio |
| `menu.c:863–1245` | Tracker modale, popup e dispatch dei comandi; il percorso osservato conclude normalmente con `WM_COMMAND` | Riutilizzare il tracker nel thread proprietario anche da anchor globale; completare `MNS_NOTIFYBYPOS`, reentrancy e lifetime |
| `userland/user32/win.c:609–674,799–853` | `has_menu_bar()`, `default_nc_calc()`, `WM_NCCALCSIZE`, frame e aggiornamento geometria kernel | Distinguere menu associato da menu visibile; coordinare geometry/surface commit |
| `win.c:1060–1064,1154–1155` | Associazione alla creazione da parametro o risorsa di classe; distruzione nel teardown | Registrazione e teardown di ogni percorso, non soltanto `SetMenu()` |
| `win.c:1511–1514,1670–1688` | Foreground e registrazione shell | Riutilizzare autorità USER e lifecycle shell |
| `userland/user32/defwnd.c:27,67–84,148–184` | Hit test del menu, `WM_NCCALCSIZE`, `WM_NCPAINT`, attivazione da Alt/F10/mnemonic | Soppressione locale completa e routing dei tasti menu |
| `userland/user32/paint.c` e percorso `nc_paint` | Invalidazione e painting non-client | Audit di tutti i call site; preservare caption, bordi e scrollbar |
| `userland/user32/xproc.c:22–109` | `XHdr`, `CTL_XSEND`, `CTL_XRESULT`, coda e risposta cross-process con timeout | Estendere il trasporto USER esistente, non crearne uno specifico della shell |
| `kernel/um/um_gui.c:2770–2802` | Registrazione shell verificata rispetto a processo, sessione e HWND | Destinatario autorizzato delle notifiche e revoca capability AppMenu |

Il trasporto attuale è orientato a operazioni su HWND; non si deve presumere che supporti già HMENU, query di menu senza finestra associata, marshalling di `MENUITEMINFO` o tutte le condizioni UIPI. L'agente deve verificare questi aspetti prima di estenderlo.

Microsoft documenta che gli handle USER possono essere utilizzati da altri processi se autorizzati, ma non tra sessioni differenti [R1]. `GetMenu` legge l'associazione di una finestra e non si applica ai menu custom che imitano una barra Win32 [R2]. La scelta di mantenere il modello nell'address space dell'applicazione è un dettaglio implementativo LuceOS: non richiede di replicare la disposizione interna della memoria di Windows.

## 3. Architettura e responsabilità

```text
 PROCESSO APPLICAZIONE (Ring 3)              PROCESSO SHELL (Ring 3)
 ┌───────────────────────────────┐          ┌───────────────────────────┐
 │ WndProc / message loop        │          │ Global menu bar           │
 │ CreateMenu / AppendMenu / ... │          │ HWND attivo selezionato   │
 │             │                 │          │ GetMenu / GetMenuItemInfo │
 │ USER32: Menu / MItem privati  │          │ cache visuale effimera    │
 │             │                 │          │ USER32                    │
 └─────────────┼─────────────────┘          └────────────┬──────────────┘
               │        query / reply                    │
               │       WM_NOVAMENUCHANGED(hwnd)          │
 ┌─────────────┴─────────────────────────────────────────┴──────────────┐
 │ USER / GUI broker: identità, routing, associazione HWND → HMENU,      │
 │ autorizzazioni, lifecycle, code, capability di presentazione         │
 │ Nessun MItem, stringa, bitmap o modello menu autorevole nel kernel.   │
 └──────────────────────────────────────────────────────────────────────┘
                 │ superfici USER ordinarie
          nova-wm.exe: composizione delle superfici, nessuna logica menu
```

### 3.1 Autorità sui dati

- **Applicazione / USER32 proprietaria:** struttura e mutazioni dei menu, lock e lifetime delle strutture locali, stato dei comandi, owner callback, tracking e invocazione effettiva.
- **USER broker esistente:** identità pubbliche, associazione fra HWND e HMENU, routing delle query al proprietario, controlli sessione/desktop/integrità, code e stato minimo della presentazione. Il broker può conoscere PID/TID, identificatori e generazioni, non il contenuto autorevole.
- **Shell:** selezione della finestra applicativa, lettura attraverso le API Win32, disegno della barra globale, invalidazione della propria cache; richieste di apertura/chiusura del tracker del menu. Nessuna mutazione di `HMENU` altrui per finalità di AppMenu.
- **Compositor:** riceve le superfici della barra, delle finestre e dei popup attraverso il percorso USER ordinario. Non riceve strutture `Menu`, non esegue `AppendMenu`, non interpreta le notifiche.

La cache della shell è soltanto una rappresentazione visuale derivata. La shell non decide se un comando è realmente abilitato sulla base della cache quando viene invocato: l'ultima verifica spetta al proprietario.

## 4. Handle HMENU e accesso cross-process

### 4.1 Identità opaca, modello locale

Un indirizzo virtuale non identifica un oggetto in modo affidabile tra processi. Aggiungere un namespace di handle menu USER, integrato con l'identità HWND già esistente, senza convertire tutti gli oggetti USER o GDI in questa milestone.

Proposta di rappresentazione interna (non ABI pubblico definitivo):

```c
/* Identità logica del broker: non contiene un puntatore Menu *. */
struct MenuIdentity {
    uint32_t public_handle;
    uint32_t owner_endpoint;
    uint64_t object_generation;
    uint64_t owner_process_identity;
    uint32_t session_id;
    uint32_t desktop_id;
};
```

Il layout reale deve seguire le convenzioni del repository. L'handle pubblico deve essere rappresentabile nello stesso modo a 32 e 64 bit, distinto da indirizzi locali, NULL e handle riservati. Riutilizzare la disciplina di validazione e teardown degli HWND se applicabile. Una generazione soltanto interna, senza un meccanismo che impedisca di risolvere un handle pubblico obsoleto al nuovo oggetto, non è sufficiente: prevedere generazione nel token o politica equivalente di non riuso sicuro, con test di wrap e saturazione. PID/TID da soli non costituiscono identità stabile.

USER32 del proprietario conserva una tabella locale `HMENU → Menu *`. `M(h)` risolve soltanto handle di cui il processo è proprietario; per handle esterni invoca il percorso di interrogazione remoto. Il broker non deve mai usare il `Menu *` come indirizzo remoto da dereferenziare.

Registrare l'identità alla creazione del menu (`CreateMenu`, `CreatePopupMenu`, `LoadMenu*`, `LoadMenuIndirect*`, risorse di classe e `GetSystemMenu`), con rollback se la registrazione fallisce. Menu non ancora associati sono validi oggetti USER; non generano notifiche alla shell. Rivedere ogni cast `HMENU`/`Menu *`, i parametri `wParam`/`lParam` dei messaggi menu, i campi `Wnd.menu`, `Wnd.sysmenu`, `GWLP_ID` e le API con semantica distinta per finestre child. Non modificare la rappresentazione degli ID dei controlli child.

La distruzione invalida l'identità pubblica e cancella le associazioni e le richieste pendenti prima di liberare il modello. Sincronizzare con il tracking, i callback e le query già in esecuzione tramite ref/rundown o meccanismo equivalente. Non tenere puntatori `MItem *` attraverso callback applicativi capaci di riallocare l'array. Su uscita del processo, il broker invalida le identità senza attendere la cooperazione del proprietario.

### 4.2 Associazione HWND → HMENU

Il broker USER conserva soltanto l'associazione logica e validata. Il proprietario la aggiorna alla creazione della finestra, in `SetMenu`, durante rimozione/distruzione e nel teardown. Le chiamate fallite non devono pubblicare un'associazione nuova. Associazione locale e broker devono convergere atomicamente dal punto di vista dei lettori o usare un commit con rivalidazione; in caso di errore non lasciare riferimenti dangling.

`GetMenu(hwnd)`:

- Finestra locale: restituire l'handle associato, secondo la semantica Win32.
- Finestra esterna autorizzata: ottenere l'associazione dal broker e restituire lo stesso handle pubblico, non una copia del menu.
- Finestra senza menu: NULL. Per HWND invalido e child seguire gli esiti di compatibilità osservati; Microsoft non definisce il valore per una child window [R2].

### 4.3 API canoniche

L'interfaccia usata dalla shell per leggere rimane Win32, non un'API AppMenu proprietaria.

| API | Requisito |
|---|---|
| `GetMenu` | Identità associata all'HWND, anche esterno |
| `IsMenu` | Validazione dell'identità e lifetime |
| `GetMenuItemCount` | Conteggio del modello corrente |
| `GetSubMenu` | Handle pubblico del sottomenu |
| `GetMenuItemID` | ID e sentinel secondo Win32 |
| `GetMenuItemInfoA/W` | Maschera `MIIM_*`, testi, lunghezze, stati, tipi, ID e sottomenu |
| `GetMenuStringA/W`, `GetMenuState` | Semantica posizione/comando, conversione ANSI |
| `GetMenuInfo`, `GetMenuDefaultItem`, `GetMenuContextHelpId` | Metadati documentati e corretta semantica degli errori |
| `GetMenuBarInfo`, `GetMenuItemRect`, `MenuItemFromPoint` | Audit per presentazione locale/globale; non inventare rettangoli di una barra non disegnata |

Per `MENUITEMINFOA/W` rispettare `cbSize`, `fMask`, buffer e conteggio caratteri. Il pattern con `dwTypeData == NULL` per calcolare la lunghezza, seguito da una seconda chiamata, va supportato [R3]. Gestire il cambiamento della stringa fra le due chiamate con limiti, troncamento secondo il contratto e retry limitato lato shell.

Tutti i mutatori locali devono funzionare senza cambiamenti per l'applicazione. Le mutazioni cross-process consentite da Windows, se osservate nei test, devono essere inoltrate al proprietario e applicate soltanto lì dopo i controlli appropriati. Non supporre che ogni mutatore sia accessibile a qualsiasi processo, né introdurre un divieto indiscriminato in modalità tradizionale. Le query non vanno limitate al solo foreground o alla sola shell: sono API USER generiche. Il perimetro AppMenu è la lettura del foreground e l'attivazione autorizzata dei comandi, non una revisione completa di tutte le API USER.

### 4.4 Trasporto: estensione di xproc, non un servizio

Riutilizzare il modello `XHdr`/`XRes`, `CTL_XSEND`/`CTL_XRESULT`, con richieste private USER tipizzate per `MENU_QUERY` e operazioni di tracking. I nomi sono indicativi. Il broker risolve l'HMENU e autorizza la richiesta, poi la inoltra all'endpoint USER32 del proprietario.

Per le query su HMENU associati, riutilizzare il routing verso il thread della finestra quando appropriato. Per menu non ancora associati o sottomenu raggiungibili da più finestre, definire un endpoint USER32 process/thread con lifetime validato: non usare una finestra arbitraria, non rendere il PID un endpoint non autenticato. Se il trasporto esistente non copre il caso, estenderlo minimamente. Le letture di modelli condivisi da più thread devono essere sincronizzate; il callback/dispatch applicativo rimane nel thread della finestra bersaglio.

Wire format con campi a larghezza fissa, revisione interna, operation, identità, posizione/ID, maschera, dimensione massima e risposta con scalari e UTF-16 copiati. Non marshallare direttamente le strutture native `MENUITEMINFO`, `MENUINFO`, `Wnd` o `Menu` perché contengono puntatori o campi di dimensione dipendente dal chiamante. Tradurre i risultati nelle strutture locali A/W. Validare overflow, limiti, sottotipi e buffer su entrambi i lati. I dati applicativi opachi (`dwItemData`, `dwMenuData`) non sono indirizzi dereferenziabili dal lettore; riprodurre eventuali valori scalari documentati solo secondo i test di compatibilità e non utilizzarli nel renderer globale. Un bitmap handle privato non diventa accessibile copiandone il numero.

**Prima implementazione scelta:** query verso il modello autorevole del proprietario, nessuna copia persistente dell'albero nel kernel o in un altro servizio. Una cache visuale nella shell è sufficiente. Se in seguito i test dimostrano che query puntuali sono troppo costose, valutare batching interno trasparente a USER32 o una proiezione read-only non autorevole, senza cambiare la notifica pubblica e senza duplicare la responsabilità delle mutazioni.

Le API Win32 di interrogazione restano sincrone dal punto di vista del chiamante. La shell non deve eseguirle in una catena bloccante nel suo UI thread: usare un worker di lettura con il supporto di dispatch necessario e consegnare il risultato al message loop della shell. Il worker usa le stesse API canoniche, non legge memoria remota. Query finite, cancellabili, con timeout e budget complessivo per refresh. Come valori iniziali da misurare: massimo 250 ms per query remota nel percorso AppMenu, 500 ms per un refresh, senza moltiplicare il timeout per ogni voce. I valori non sono requisiti Microsoft e possono essere regolati dopo misurazioni; non rendere le API normali incompatibili applicando indiscriminatamente il timeout della shell.

Il modello remoto può cambiare durante l'enumerazione. Usare internamente una revisione per detection/retry, oppure ottenere un risultato coerente dal proprietario tramite batching interno. Non esporre la revisione in `WM_NOVAMENUCHANGED`. Se una query fallisce, scartare risultati incompleti e ripristinare il menu locale, senza mostrare voci eseguibili obsolete. Limitare numero voci, profondità e lunghezza; un menu valido ma troppo grande per la shell deve restare accessibile localmente, non essere troncato in modo irreversibile.

## 5. Contratto WM_NOVAMENUCHANGED (vincolante)

| Campo | Valore |
|---|---|
| Nome | `WM_NOVAMENUCHANGED` |
| `MSG.hwnd` | Finestra destinataria registrata della shell |
| `wParam` | HWND della finestra applicativa il cui menu è cambiato |
| `lParam` | `0`, riservato |
| Semantica | Invalidazione: il destinatario può rileggere il menu |
| Delivery | Asincrona, nello stesso desktop/sessione, verso la shell registrata |

Riservare un ID messaggio non in conflitto con i messaggi USER e NOVA esistenti, dopo audit degli header e del marshalling x64/WoW64. Non fissare qui un numero arbitrario. Il messaggio è un'estensione LuceOS; non viene presentato come API Microsoft. Non include HMENU, PID, ID voce, flag dirty, puntatori, struttura, testo o generazione. Tutti questi dettagli restano interni.

### 5.1 Produzione

Un mutatore riuscito che modifica effettivamente il modello o l'associazione invalida i relativi HWND. Emettere la notifica **dopo** aver committato il cambiamento, rilasciato i lock del modello e aggiornato eventuali associazioni. Non inviare una notifica mentre il lettore potrebbe trovare sistematicamente il vecchio stato a causa dell'ordine di commit.

| Famiglia | Effetto da notificare |
|---|---|
| `SetMenu`, associazione alla creazione, detach | Nuovo menu, rimozione, sostituzione |
| `AppendMenu`, `InsertMenu`, `InsertMenuItem` | Nuove voci |
| `ModifyMenu`, `SetMenuItemInfo` | Testo, ID, tipo, sottomenu, dati/stato |
| `EnableMenuItem`, `CheckMenuItem`, `CheckMenuRadioItem` | Stato delle voci |
| `SetMenuDefaultItem`, `SetMenuItemBitmaps`, `SetMenuInfo`, `SetMenuContextHelpId` | Proprietà e metadati |
| `RemoveMenu`, `DeleteMenu`, `DestroyMenu` | Rimozione e invalidazione del menu |
| `DrawMenuBar` | Richiesta esplicita di refresh, utile come invalidazione conservativa |

Le API A/W o wrapper che chiamano un mutatore comune non devono notificare due volte. Un fallimento o un'operazione senza cambiamento non necessita di un evento. `DrawMenuBar` è un'eccezione intenzionale: non muta necessariamente il modello ma può essere trattata come richiesta di invalidazione.

Le modifiche a menu scollegati non generano eventi. L'associazione successiva genera l'evento per il nuovo HWND. Una modifica a un sottomenu deve raggiungere l'HWND del menu root; mantenere nel proprietario una relazione inversa sottomenu → parent → root → finestre associate. Se il modello ammette più parent o più finestre (verificare la semantica reale), invalidare ciascuna finestra interessata una volta. Gestire sostituzione, detach, destroy e grafi malformati con protezione da cicli/ricorsione. Non mantenere nel broker l'intero albero soltanto per ricavare gli HWND.

Pseudo-codice interno, illustrativo:

```c
/* Called after the successful local mutation, outside model locks. */
void NotifyAffectedWindows(HMENU changed)
{
    // Resolve the affected live root HWNDs using USER32's local graph.
    // For each unique HWND: notify the USER broker (scalar identity only).
}
```

Il broker valida che il mittente abbia titolo a notificare l'HWND/associazione. La notifica non autorizza comandi, non rende accessibile il menu e non contiene riferimenti alla memoria privata. Anche un evento contraffatto che arrivi tramite un normale messaggio non deve poter cambiare la selezione o eseguire un comando: al massimo causa una rilettura validata e rate-limited.

### 5.2 Distribuzione e accorpamento

Broadcast **logico**, non `SendMessage(HWND_BROADCAST, ...)` verso tutte le finestre. Usare la coda della shell registrata o un endpoint registrato dalla shell verificato dal broker. Non introdurre `if (process == aquashell.exe)` in USER32. Explorer può scegliere di non sottoscrivere le notifiche quando AppMenu è inattivo.

Al massimo un messaggio pendente per identità HWND/destinatario; modifiche successive possono essere accorpate perché il consumatore rilegge l'ultimo stato. Se un cambiamento arriva durante il refresh, mantenere dirty la finestra e assicurare un ulteriore passaggio, senza perdere l'ultima mutazione. Le code devono essere limitate e non bloccare il producer: in caso di saturazione mantenere uno stato dirty per le finestre interessate e garantire un successivo reinvio degli stessi messaggi HWND, oppure un resync del destinatario al ripristino della coda. Non introdurre payload pubblico alternativo. Cambio foreground, registrazione/ripartenza della shell e apertura del menu effettuano sempre una rilettura: le notifiche sono invalidazioni, non un log di eventi indispensabile per ricostruire il modello.

Alla distruzione di un HWND, rimuovere le notifiche pendenti relative alla vecchia identità o renderle innocue con le generazioni interne del broker. Le notifiche di rimozione di un menu da una finestra ancora viva devono raggiungere la shell anche quando il nuovo `GetMenu(hwnd)` è NULL. Nessuna notifica deve poter essere reinterpretata come modifica di una nuova finestra che riutilizza un handle.

### 5.3 Consumatore: esattamente il filtro richiesto

```c
case WM_NOVAMENUCHANGED:
{
    HWND changed = (HWND)wParam;
    if (changed == g_activeAppWindow)
        RefreshGlobalMenu(changed);
    return 0;
}
```

`RefreshGlobalMenu` schedula una rilettura coalesced, non blocca il WndProc in IPC verso l'app. Se l'HWND non è quello selezionato, la shell non deve interrogare il menu né ridisegnare la barra. Prima di pubblicare il risultato, verificare che la selezione corrente sia ancora la stessa; un risultato tardivo non può sostituire il menu di un'app diversa.

## 6. Foreground e modello visuale della shell

Al cambio foreground la shell ricava `GetForegroundWindow()`, normalizza il bersaglio top-level secondo la semantica USER (owner/modalità, child/embedded), chiude il tracking precedente se necessario e interroga il nuovo menu. Preferire `SetWinEventHook(EVENT_SYSTEM_FOREGROUND, ..., WINEVENT_OUTOFCONTEXT)` se il percorso esiste ed è funzionante; altrimenti implementare l'evento nel sottosistema USER esistente o utilizzare una notifica equivalente del broker. Verificare la disponibilità effettiva, non basarsi sul solo export [R4]. Non richiedere UI Automation completa per ricevere un evento foreground.

La barra non deve diventare l'app foreground semplicemente perché l'utente clicca su File: usare finestre/toolwindow non attivanti e gestire input/capture attraverso USER. Durante una interazione con la barra, conservare il bersaglio applicativo autorizzato. Se compare un dialog modale, non inoltrare comandi al parent disabilitato. La shell non interpreta il titolo o il PID come identità del bersaglio. Finestre di un medesimo processo possono avere menu diversi.

Esempio indicativo di lettura (eseguito sul worker; omessi qui i dettagli di stringa, errore e limiti per brevità):

```c
HMENU root = GetMenu(hwnd);
if (!root) { /* clear the visual menu */ }
else {
    int count = GetMenuItemCount(root);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW info = {0};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID |
                     MIIM_SUBMENU | MIIM_STRING;
        // Query string length, then allocate a bounded local buffer.
        // Read via GetMenuItemInfoW(root, i, TRUE, &info).
        // If needed, obtain children with GetSubMenu(root, i).
    }
}
```

La cache visuale conserva i dati necessari per disegnare la barra: label Unicode, mnemonic e shortcut visualizzati (non reinterpretare scorciatoie testuali come binding veri), tipi, stati, ID e handle pubblici dei sottomenu. Nessun puntatore remoto. Per i popup si preferisce enumerazione lazy/owner tracking, evitando di visitare in anticipo interi menu dinamici non ancora inizializzati. L'app può decidere il contenuto soltanto quando il popup viene aperto.

Non cambiare `TranslateAccelerator` né la consegna normale degli acceleratori alla finestra attiva. Alt/F10 e mnemonic della barra, quando in modalità globale, devono attivare il menu corretto tramite il normale percorso USER; non far aprire un menu invisibile all'origine locale. Alt+Space, system menu e menu contestuali mantengono il comportamento tradizionale. Verificare layout tastiera, RTL, caratteri non ASCII, Escape, cambio focus e multi-monitor.

## 7. Presentazione globale e non-client area

### 7.1 Stato minimo

Distinguere sempre **menu associato** (presenza di HMENU) da **menu locale presentato** (scelta grafica). Non chiamare `SetMenu(hwnd, NULL)` per nascondere la barra, non alterare i dati, non patchare lo stile dell'applicazione in modo permanente.

Proposta di politica interna:

```c
bool ShouldDrawWindowMenu(const Wnd *w)
{
    return WindowHasAttachedStandardMenu(w) &&
           !IsGlobalMenuPresented(w);
}
```

Il predicato effettivo deve essere centralizzato e usato da tutti i call site. AppMenu è una capability revocabile della shell autorizzata per sessione/desktop; il singolo HWND è eleggibile solo se menu standard, rappresentazione supportata e accessibile, non custom/non-client incompatibile, e la shell dichiara pronta la barra. Il broker conserva soltanto il bit/politica di presentazione e identità, non i menu. All'attivazione, le finestre eleggibili vengono aggiornate una volta, non a ogni cambio foreground. L'inattività della finestra non è di per sé motivo per far ricomparire il menu locale: evitare resize continui quando si passa tra app. Una finestra non ancora qualificata, con query fallita o divenuta non rappresentabile rimane/torna locale.

La shell può inizialmente classificare un sottoinsieme mediante i dati restituiti dalle API; USER32 del proprietario può contribuire alla classificazione delle caratteristiche locali. Non nascondere in via preventiva tutti i menu non verificati. Il lifecycle della capability deve essere indipendente dal nome dell'eseguibile. Registrazione, disponibilità e revoca sono operazioni USER interne; non aggiungere campi a `WM_NOVAMENUCHANGED`.

| Stato | Presentazione |
|---|---|
| Explorer / nessuna shell / AppMenu disattivato | Locale |
| AppMenu attivo, shell disponibile, finestra eleggibile | Globale; altezza menu locale zero |
| Nessun HMENU / menu custom non supportato | Invariata |
| Owner-drawn, bitmap non leggibili, MDI/custom frame non verificato | Locale finché non supportato |
| Timeout, perdita di capability, menu non più rappresentabile | Locale per la finestra interessata |
| Shell terminata, sostituita, bloccata o desktop protetto | Revoca globale; ripristino locale quando il thread proprietario può elaborare il frame |

Il broker revoca immediatamente l'autorizzazione globale su morte/uscita/desktop non autorizzato, cancella il tracking e programma il relayout nei processi proprietari. Un watchdog/lease minimale integrato nella supervisione shell può gestire una shell viva ma non responsiva, con heartbeat eseguito dal thread UI, non da un worker indipendente che mascheri un blocco. Non promettere repaint istantaneo di un'app già bloccata: la policy torna locale e la geometria deve essere ripristinata non appena l'app riprende a elaborare messaggi. Non attendere la cooperazione della shell morta.

### 7.2 Calcolo area client e painting

Con AppMenu globale, l'altezza della barra menu locale è **zero**. Il rettangolo esterno della finestra rimane invariato; il client top si sposta verso la caption e l'area recuperata è disponibile all'app. Non eliminare caption, bordo, system menu, scrollbar, menu popup o effetti. Esempio a DPI costante: se la barra tradizionale occupava 24 px, a parità di frame la client area recupera 24 px; l'altezza reale è determinata dal layout, anche per menu a più righe.

Modificare almeno:

- `has_menu_bar`, `default_nc_calc`, `menu_bar_height` e i call site che sommano la barra al frame;
- `bar_band`, `menu_bar_draw`, `nc_paint`, invalidazione non-client;
- hit testing `HTMENU`, `bar_hit`, routing mouse e tastiera;
- calcolo dei rettangoli client/screen, `MapWindowPoints`, regioni di clipping, update del broker e surface resize;
- `GetMenuBarInfo`, `GetMenuItemRect`, `MenuItemFromPoint`: non restituire coordinate locali inesistenti. Definire e testare la semantica LuceOS in modalità globale, mantenendo l'equivalenza Windows in modalità locale. Non attribuire a un HWND applicativo coordinate della barra di un processo diverso senza un contratto esplicito;
- creazione iniziale, resize, cambio DPI, maximize/restore, fullscreen, cambio tema e display change.

Per il cambio di modalità usare il normale percorso di frame change nel thread proprietario, concettualmente equivalente a:

```c
SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
    SWP_NOACTIVATE | SWP_FRAMECHANGED);
```

`SWP_FRAMECHANGED` consente di ricalcolare la non-client area senza ridimensionare il rettangolo esterno [R5]. USER32 deve produrre le notifiche di layout/resize corrette, aggiornare i metadati client e surface generation, invalidare/repaintare le aree interessate. Nessun frame parzialmente aggiornato con vecchio offset di hit test e nuovo offset grafico. Evitare loop di `WM_NCCALCSIZE`/`WM_NOVAMENUCHANGED` causati da semplici repaint. Il broker può accodare il relayout; non chiamare procedure applicative sotto lock kernel.

`AdjustWindowRectEx` / `AdjustWindowRectExForDpi` ricevono un flag menu e non un HWND: non falsare globalmente la loro semantica soltanto perché AppMenu è attivo. Conservare il calcolo Win32 generico e definire attraverso fixture come l'effettivo frame di una finestra cambia quando viene qualificata per la presentazione globale; documentare l'eventuale differenza intenzionale. Applicazioni che disegnano manualmente il proprio frame o non rispettano il percorso standard rimangono in fallback locale fino a verifica.

## 8. Apertura e invocazione: menu proprietario, tracker comune

La sola enumerazione delle voci non basta a implementare correttamente un menu dinamico. La proposta iniziale, per ridurre complessità e duplicazione, è:

1. La shell disegna la barra superiore e identifica l'item root selezionato tramite le API canoniche.
2. USER32 apre una sessione di tracking del menu bar nel thread proprietario dell'HWND applicativo, con anchor globale indicato dalla shell (rettangolo in screen coordinates, DPI/monitor corretti, item/posizione validata).
3. Il tracker USER32 esistente viene adattato per usare l'anchor esterno invece di `bar_item_screen()` della barra locale. Il popup resta una normale superficie USER dell'applicazione e può usare il renderer menu comune/UXTheme. Non è un painter del compositor e non richiede che la shell reinveti il loop modale.
4. USER32 verifica nuovamente associazione, item, stato, sessione e autorizzazione, prima di ogni apertura/invocazione. L'operazione viene richiesta con IPC USER autorizzato e non con un puntatore a `Menu *` o con una sequenza di messaggi non validata.

Non serve un nuovo modello di menu, né che l'applicazione pubblichi un protocollo volontario. Un'estensione interna per la presentazione e l'anchor del tracker è sufficiente. `TrackPopupMenuEx` locale non va sostituito da una chiamata cross-process che apre il menu sbagliato o che ne cambia la semantica da menu bar a context menu. Riutilizzare `track()` e distinguere esplicitamente le modalità locale/globale. Il nome di eventuali entry point interni (`NovaTrackGlobalMenuBar`, ecc.) è da definire nell'implementazione; non costituisce una nuova API Win32 documentata.

### 8.1 Ciclo dei messaggi

Preservare la semantica osservata su Windows e nel tracker comune, inclusi callback, reentrancy e cancellazione. Di seguito il ciclo concettuale, non un ordine totale da hardcodare senza confronto:

| Momento | Messaggio / azione |
|---|---|
| Attivazione menu da mouse/tastiera | `WM_SYSCOMMAND` (`SC_MOUSEMENU` / `SC_KEYMENU`) dove previsto |
| Ingresso nel tracking | `WM_ENTERMENULOOP`, `WM_INITMENU` |
| Apertura dropdown/sottomenu | `WM_INITMENUPOPUP` nel thread owner, poi rilettura del modello aggiornato |
| Movimento/evidenziazione | `WM_MENUSELECT` e comportamento dei mnemonic |
| Selezione comando ordinario | `WM_COMMAND`, `MAKEWPARAM(id, 0)`, `lParam=0` |
| Menu con `MNS_NOTIFYBYPOS` | `WM_MENUCOMMAND`, `wParam=posizione`, `lParam=HMENU` del menu contenente la voce [R6] |
| Chiusura popup/menu | `WM_UNINITMENUPOPUP`, reset di selezione, `WM_EXITMENULOOP` secondo il tracker |

Le notifiche iniziali consentono all'app di aggiornare le voci [R7, R8]. `WM_NOVAMENUCHANGED` può quindi arrivare durante il tracking: aggiornare la rappresentazione quando opportuno, senza creare un secondo tracker o chiudere ogni popup solo perché cambia una voce. Prima di utilizzare un item dopo un callback, risolvere nuovamente handle/posizione e convalidare l'identità. Non eseguire un comando disabilitato, eliminato, sostituito o riferito a un bersaglio distrutto. La consegna del comando avviene nel processo/thread proprietario, con la stessa semantica di un menu locale. Non limitarsi a `PostMessage(WM_COMMAND)` dalla shell: perderebbe semantiche di posizione, tracking e inizializzazione dinamica.

Verificare `TPM_RETURNCMD`, `TPM_NONOTIFY`, `WM_SYSCOMMAND`, ID zero/duplicati, separatori, submenu, shortcut, `WM_MENUCHAR`, menu default e MDI ove applicabile. Le regole dei context menu esistenti rimangono intatte. Completare le lacune Win32 necessarie anche per il percorso locale; non introdurre una seconda implementazione per AppMenu. Un popup non supportato non deve diventare inutilizzabile.

### 8.2 Input e lifecycle della sessione di tracking

Una sessione per interazione, legata a shell autorizzata, HWND/identità owner e root HMENU. La geometria anchor è copiata, validata e riferita a monitor/sessione; non è una capability permanente. Il tracker gestisce capture, focus, frecce, hover tra item principali, sottomenu, Esc, click fuori e chiusura. La shell può ricevere aggiornamenti interni di tracking per evidenziare l'item root; non sovraccaricare `WM_NOVAMENUCHANGED` con tali eventi.

Rilascio garantito su cambio foreground, destroy, lock della sessione, shell switch, crash e timeout. L'attivazione viene accettata soltanto per il bersaglio selezionato/autorizzato, non per un HWND arbitrario. Non consentire alla shell ordinaria di aggirare UIPI o il desktop protetto. L'IPC di avvio è asincrono verso il thread owner; una sessione di tracking interattiva lunga non è un RPC sincrono che tiene occupato il thread della shell fino alla chiusura. Disaccoppiare timeout di avvio/query dalla durata legittima del menu aperto.

Se l'applicazione non risponde all'inizializzazione entro un limite ragionevole, annullare la sessione e non mostrare comandi cache eseguibili. Se non è possibile far corrispondere fedelmente il comportamento, mantenere il menu locale. Owner-drawn, callback di drawing/measure e bitmap private si gestiscono nel proprietario o, per il gate iniziale, si lasciano locali. Mai eseguire il callback dell'app nel processo della shell.

## 9. Sicurezza, concorrenza e compatibilità

- **Sessione/desktop:** risolvere gli handle solo nell'ambito autorizzato; escludere login, secure desktop, UAC, altre sessioni. Nessun leak di etichette o menu protetti attraverso notifiche o risposte.
- **Integrità:** preservare i controlli USER esistenti, implementando quelli mancanti nel percorso nuovo. Le query read-only e i comandi/mutazioni non hanno necessariamente la stessa politica: verificare gli esiti Windows. Se una shell medium non può interagire in sicurezza con una finestra high, lasciare il menu locale. Non elevare automaticamente la shell, non modificare i filtri per aggirare UIPI.
- **Identità:** validare tipo, ownership, HWND associato, HMENU, sessione e generazioni. Nessun handle alias cross-process per collisione di indirizzo virtuale. Query/risposte tardive non possono riferirsi a un menu o finestra riutilizzati.
- **Memoria e trasporto:** copiare solo dati autorizzati e con dimensioni verificate; limiti di messaggi, voci, stringhe, profondità, risposte e code. Validare input A/W e layout x64/WoW64. Non concedere mapping dell'intero address space e non leggere puntatori remoti.
- **Lock e reentrancy:** niente attese IPC o callback applicativi mentre si possiede `DesktopLock`, BKL o lock incompatibili del modello; pin/ref, rilascio, dispatch, rivalidazione. I callback menu possono modificare/distruggere menu o finestre. Nessuna invalidazione dal mutatore prima del commit. Audit di `x_call`, `x_claim`, `process_sent`, cancellazione e buffer/error path.
- **Failure handling:** owner che termina o non risponde, shell bloccata, broker che rifiuta richiesta, out-of-memory, coda satura e risultato obsoleto. Nessuna condizione deve disabilitare permanentemente il menu locale. Cleanup anche se una richiesta va in timeout dopo essere stata accodata: una risposta tardiva non può riattivare tracking cancellato.
- **Compatibilità locale:** nessun cambiamento visivo o funzionale quando AppMenu è OFF. Nessuna app patch; niente regressione dei menu child ID, menu di sistema, popup, acceleratori e app WoW64. Il comportamento non documentato di Windows va rilevato con fixture, non inventato.

## 10. Piano di implementazione incrementale

Ogni fase ha un gate. L'agente può parallelizzare i moduli indipendenti, ma deve concordare identità, wire format, policy e ordering prima di integrare. Niente refactoring indiscriminato del sottosistema USER.

| Fase | Lavoro | Gate |
|---|---|---|
| M13.0 | Audit e fixture differenziali; baseline menu locali, IPC, handle, shell, NCA | Output Windows/LuceOS registrato e casi di test riproducibili |
| M13.1 | Handle HMENU opachi, tabella locale, associazione HWND, lifetime | Tutti i test menu locali superati; nessun cambiamento grafico |
| M13.2 | `GetMenu` e query canoniche cross-process su x64/WoW64 | Due PE indipendenti leggono menu e sottomenu reali; owner resta autorevole |
| M13.3 | Invalidation graph, `WM_NOVAMENUCHANGED`, subscriber e foreground | Evento HWND-only, filtro, coalescing, distruzione e stress |
| M13.4 | Capability AppMenu, renderer locale OFF e relayout; shell fixture | Stesso frame esterno, client più alto, GetMenu invariato, ripristino dopo OFF/switch/crash |
| M13.5 | Menu bar globale, tracking owner con anchor, menu dinamici, input e comandi | Test end-to-end con comandi veri e messaggi Win32, no focus stealing |
| M13.6 | Harden, parità, regressioni, documentazione e consolidamento | Definition of Done completa, profilo normale, nessun compositor modificato per logica menu |

Parallelizzabili da M13.0: fixture Windows/LuceOS, audit geometria/painting, audit trasporto/lifetime, sviluppo shell fixture e test di sicurezza. La registrazione handle precede le query; notifica e layout possono procedere in parallelo dopo il congelamento dei contratti. Il tracker globale dipende dal corretto routing e dal lifecycle. Un solo integratore coordina file condivisi e gli esiti dei test.

Commit locali consigliati, ognuno funzionale e verificato:

```text
test(user32): establish cross-process menu compatibility fixtures
refactor(user32): separate HMENU identity from private menu storage
feat(user): register menu identities and HWND associations
feat(user32): resolve and query foreign menu handles
feat(user32): notify registered shells of changed menu HWNDs
feat(user): add revocable global menu presentation capability
fix(user32): reclaim non-client menu space in global mode
feat(shell): consume foreground menus through canonical Win32 APIs
feat(user32): track owner menus at global bar anchors
fix(user32): preserve dynamic menu and positional command semantics
test(appmenu): cover WoW64, invalidation, focus and crash fallback
docs(appmenu): record compatibility and acceptance evidence
```

I nomi dei file e dei commit sono proposte; rispettare le convenzioni effettive del repository. Non cambiare branch o riscrivere cronologia senza autorizzazione; non pushare automaticamente se non richiesto. Mantenere `docs/luceos/aquashell/APPMENU_STATUS.md` con commit, ambiente, comandi, risultati e limiti effettivi. Proseguire fino al gate, senza confondere compilazione o presenza di API con completamento.

## 11. Piano di test

### 11.1 Fixture minima a due processi

Proporre `menuproducer.exe` e `menuobserver.exe` in `tests/tools/fixtures/`, più una fixture shell Win32 o un'estensione della shell di test M7. Il producer crea due finestre con menu distinti, più sottomenu annidati, stati checked/disabled, Unicode, separatori, voci dinamiche e `MNS_NOTIFYBYPOS`; registra la sequenza dei messaggi e gli effetti dei comandi. L'observer è un processo distinto, non carica codice del producer e non accede alla sua memoria. Conosce l'HWND mediante normale enumerazione/foreground e usa le API pubbliche. Il controllo della fixture (pipe/eventi/test harness) può coordinare le azioni, ma non fornire al lettore i dati che dovrebbe ottenere via USER32.

Eseguire lo stesso programma di test su Windows autorizzato e LuceOS con AppMenu OFF, registrando build esatta, architettura, integrità e sessione. Confrontare valori di ritorno, `GetLastError` dove definito, stato, stringhe, semantica della distruzione e ordine dei messaggi dove significativo. In modalità ON, le differenze di NCA e presentazione globale sono una funzionalità LuceOS intenzionale, non una caratteristica Windows da pretendere dalla fixture di riferimento.

### 11.2 Matrice minima obbligatoria

| ID | Test | Esito |
|---|---|---|
| AM-01 | Producer/observer x64→x64, x86→x86, x64→x86, x86→x64 | Medesimo HMENU logico, query canoniche e A/W corrette |
| AM-02 | Due HWND nello stesso processo, menu differenti | Il menu selezionato segue HWND, non PID |
| AM-03 | Append/modify/insert/enable/check/remove/destroy, root e submenu | Evento dopo commit con il solo HWND; query restituisce stato corrente |
| AM-04 | Menu non associato, associazione alla creazione/SetMenu, detach | Nessun evento prima dell'associazione; notifica con HWND anche quando si rimuove il menu |
| AM-05 | Condivisione/reparent di sottomenu, se consentiti | Tutte e soltanto le finestre interessate; lifetime coerente |
| AM-06 | Mutazione di menu in background | La shell ignora il messaggio senza query/repaint della barra; al focus legge ultimo stato |
| AM-07 | Burst di mutazioni e coda satura | Producer non si blocca; stato finale visibile; nessuna notifica persa definitivamente |
| AM-08 | Cambio foreground durante query, destroy/handle reuse | Nessun risultato obsoleto pubblicato, nessun comando al nuovo oggetto |
| AM-09 | OFF→ON→OFF, una e più righe, DPI 96/192 | Stesso frame, client recupera esattamente spazio menu; hit test e coordinate coerenti |
| AM-10 | Interazione barra, Alt/F10, mnemonic, Esc e sottomenu | Focus applicativo corretto; niente apertura del menu invisibile; comandi al thread owner |
| AM-11 | `WM_INITMENU`/`WM_INITMENUPOPUP` mutano o distruggono voci | Modello aggiornato prima dell'apertura; no use-after-free |
| AM-12 | Comando ordinario e `MNS_NOTIFYBYPOS`, voci disabilitate | Messaggio e destinatario corretti; niente comandi invalidi o duplicati |
| AM-13 | Menu custom, owner-drawn, bitmap non supportati, modal/MDI | Fallback locale utilizzabile; nessuna sparizione del menu |
| AM-14 | Shell termina, si blocca o viene sostituita con Explorer | Revoca e ripristino locale senza riavviare compositor/app |
| AM-15 | Owner si blocca, termina o risponde tardi | Shell resta responsiva; timeout e annullamento; nessun oggetto dangling |
| AM-16 | Sessione differente, secure desktop, medium/high, richieste malevole | Nessun accesso o invocazione non autorizzati; fallback locale |
| AM-17 | HWND/HMENU falsi, buffer piccoli, Unicode lungo, overflow, cicli | Rifiuto sicuro, esiti API coerenti, nessun crash/deadlock |
| AM-18 | Più monitor, negativo origin, cambio DPI e tema | Anchor e popup corretti; superfici e relayout validi |
| AM-19 | AppMenu OFF, suite USER/menu/GDI/applicazioni native e Win32 | Nessuna regressione rispetto alla baseline M13.0 |
| AM-20 | Audit link del compositor e processi runtime | Nessun codice AppMenu o menu applicativo nel compositor; nessun nuovo servizio |

Integrare test reali con Notepad, File Explorer e Device Manager se espongono menu HMENU standard; scegliere un'app alternativa o fixture se usano menu custom. Non assumere che ogni app nativa utilizzi una barra standard solo perché è Win32.

Test geometrico: registrare `GetWindowRect`, `GetClientRect`, client origin via `ClientToScreen`, esiti hit test, `GetMenu(hwnd)` prima/dopo e screenshot QMP. Verificare che il contenuto client inizi subito dopo la caption in modalità globale, senza striscia vuota, che il click nell'area recuperata raggiunga il client e che il menu tradizionale torni con le metriche originali. Confrontare la modalità OFF con la baseline a DPI/tema uguali, mascherando solo elementi non deterministici giustificati.

Test prestazioni: misurare latenza mutazione→evento→refresh, numero di richieste per refresh, uso CPU durante burst, occupazione code, latency UI sotto owner lento. Stabilire budget riproducibili nel ledger; evitare polling continuo e refresh di ogni app inattiva. Non dichiarare la feature zero-copy o a latenza trascurabile senza misure. Eseguire build e suite QEMU sul medesimo commit candidato, conservando log, exit status e screenshot; distinguere limiti host e regressioni introdotte.

## 12. Definition of Done

M13 è completata solo quando:

- [ ] L'intero modello menu autorevole rimane nel processo proprietario; il broker contiene soltanto metadati e routing.
- [ ] HMENU ha identità cross-process stabile e verificata; `GetMenu` e i lettori canonici funzionano nei quattro accoppiamenti x64/WoW64, senza accessi a indirizzi remoti.
- [ ] Le applicazioni continuano a usare Append/Insert/Modify/SetMenuItemInfo e tutte le operazioni locali senza codice AppMenu-specifico.
- [ ] `WM_NOVAMENUCHANGED` ha esattamente `wParam=HWND`, `lParam=0`; notifiche asincrone, accorpate e correttamente inoltrate per submenu, attach e detach.
- [ ] La shell aggiorna soltanto il menu dell'HWND selezionato; cambio foreground e risultati tardivi sono gestiti.
- [ ] La barra locale non viene disegnata e la sua altezza è zero quando AppMenu è realmente disponibile; `GetMenu` rimane invariato.
- [ ] Quando AppMenu è OFF o non disponibile, le metriche, l'input e il rendering del menu locale sono preservati; ripristino dopo crash/switch verificato.
- [ ] Un comando reale percorre il tracker owner con lifecycle, inizializzazione dinamica, stati, `WM_COMMAND` / `WM_MENUCOMMAND` corretti.
- [ ] Menu non rappresentabili rimangono utilizzabili localmente; nessuna promessa di supporto universale ai menu custom.
- [ ] Sessione, integrità, lifetime, timeout, reentrancy, sicurezza e stress test sono superati.
- [ ] Nessun nuovo processo AppMenu, nessuna duplicazione del renderer/Theme Engine, nessun painter o modello AppMenu nel compositor.
- [ ] Test differenziali Windows per la modalità standard, replay LuceOS per quella globale e regressioni del candidato sono documentati.
- [ ] Commit incrementali revisionati e documentazione finale allineata al codice.

Se un caso Windows resta non verificato o un backend non è disponibile, registrarlo esplicitamente: non dichiarare parità completa senza evidenze. Questa specifica non certifica alcuna implementazione o risultato runtime.

## 13. Riferimenti e decisioni da confermare in M13.0

### Sorgenti LuceOS ispezionati (revisione fissa)

- [USER32 menu.c](https://github.com/luca-saggese/LuceOS/blob/2dc8afb35e6cef93bd7db567628f156b9817d475/userland/user32/menu.c)
- [USER32 win.c](https://github.com/luca-saggese/LuceOS/blob/2dc8afb35e6cef93bd7db567628f156b9817d475/userland/user32/win.c)
- [USER32 defwnd.c](https://github.com/luca-saggese/LuceOS/blob/2dc8afb35e6cef93bd7db567628f156b9817d475/userland/user32/defwnd.c)
- [USER32 paint.c](https://github.com/luca-saggese/LuceOS/blob/2dc8afb35e6cef93bd7db567628f156b9817d475/userland/user32/paint.c)
- [USER32 xproc.c](https://github.com/luca-saggese/LuceOS/blob/2dc8afb35e6cef93bd7db567628f156b9817d475/userland/user32/xproc.c)
- [GUI broker um_gui.c](https://github.com/luca-saggese/LuceOS/blob/2dc8afb35e6cef93bd7db567628f156b9817d475/kernel/um/um_gui.c)

### Documentazione pubblica Win32

- **R1:** [User Objects — scope e accessibilità degli handle](https://learn.microsoft.com/en-us/windows/win32/sysinfo/user-objects)
- **R2:** [GetMenu](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmenu)
- **R3:** [GetMenuItemInfoW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmenuiteminfow)
- **R4:** [Event Constants — EVENT_SYSTEM_FOREGROUND](https://learn.microsoft.com/en-us/windows/win32/winauto/event-constants)
- **R5:** [SetWindowPos — SWP_FRAMECHANGED](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
- **R6:** [WM_MENUCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-menucommand)
- **R7:** [WM_INITMENU](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-initmenu)
- **R8:** [WM_INITMENUPOPUP](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-initmenupopup)
- [About Menus — tracking, comandi, messaggi](https://learn.microsoft.com/en-us/windows/win32/menurc/about-menus)
- [SendMessageTimeoutW — timeout e terminazione](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagetimeoutw)

### Decisioni implementative ancora da validare

Le decisioni vincolanti sono ownership privata, lettura con API canoniche, evento HWND-only e soppressione completa della barra locale con fallback. La scelta del token HMENU, l'opcode/ID numerico del messaggio, l'endpoint per menu non associati, le soglie di timeout, il meccanismo di revoca shell e il nome delle API interne del tracker sono dettagli progettuali proposti: verificarli sul codice effettivo al momento di M13.0. In particolare, Windows è il riferimento per i casi cross-process non documentati; i risultati differenziali non sono stati eseguiti durante la redazione.

**Principio finale:** l'applicazione modifica il menu; USER32 rende possibile leggerlo e notifica soltanto l'HWND modificato; la shell rappresenta il menu attivo. Il compositor non deve sapere che AppMenu esiste.
