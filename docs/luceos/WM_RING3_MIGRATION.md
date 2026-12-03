# NovaOS — Migrazione del Window Manager in Ring 3

**Specificazione tecnica di implementazione · v2.0 · 30 novembre 2026**
**Milestone:** `WM-RING3` — parità funzionale, non redesign
**Stato:** migrazione in corso, Definition of Done di M7 aggiornata
**Baseline analizzata:** NovaOS `main`, [`ed7fc701269677ea8d45e93420690d93eac9edb8`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8)

## 0. Decisione architetturale

Separare la composizione desktop, la shell, le applicazioni native e il sottosistema Win32 in un'architettura modulare coerente con Windows NT. `nova-wm.exe` compone le superfici in Ring 3, `explorer.exe` gestisce la shell e ciascuna app nativa ordinaria ha il proprio eseguibile PE. Il sottosistema USER e il broker GUI del kernel custodiscono lo stato Win32 autorevole. Layout, asset, interazioni, algoritmi di rendering e compatibilità restano quelli di NovaOS.

L'attuale compositor con painter integrati costituisce una tappa della migrazione. Il lavoro esistente rimane nella cronologia e fornisce il codice da estrarre. La Definition of Done della sezione 8.2 governa la chiusura di M7.

## 1. Perimetro e non-obiettivi

### 1.1 In scope

- Window Manager: geometrie, z-order, hit testing, focus, capture, popup, owner, snap, minimizzazione, massimizzazione, sessione attiva.
- Composizione software, decorazioni, clipping, ombre, backdrop blur, cache e dirty rectangles esistenti, cursore, overlay della shell.
- Desktop, wallpaper, icone, dock, Start, ricerca, Alt+Tab, app native integrate, mantenendone la resa e le interazioni.
- Trasferimento delle necessarie primitive di rendering GDI native; continuità dei client Win32 x64 e WoW64 x86.
- Mapping e lifetime delle superfici, sincronizzazione, presentazione, gestione dei monitor/DPI, recupero dal crash, continuità dei percorsi GPU.
- Isolamento di login e consenso privilegiato, senza indebolire le garanzie attuali. Un percorso di bootstrap o desktop sicuro distinto può restare nel kernel, se esplicitamente delimitato e non usato per comporre il desktop ordinario.

### 1.2 Fuori scope (vincolante)

Niente WhiteSur, nuovi temi, Liquid Glass, nuove animazioni, nuovo dock, nuovi widget, nuovi font, rebranding, CSS, nuova shell estetica, GPU compositor globale, nuovi formati di tema, sostituzione di DXVK/Mesa, redesign di DirectComposition o ampliamento di DWMAPI. Niente migrazione generale del kernel NT, scheduler, VFS, driver o ABI Win32. Non ottimizzare il rendering oltre ciò che serve per evitare regressioni causate dal trasferimento.

Non implementare contemporaneamente un secondo desktop indipendente. L'eventuale modalità legacy serve soltanto alla transizione e alla diagnosi; non è la soluzione finale. Non dichiarare completata la migrazione perché esiste un processo `wm.exe`, una DLL compilata o un frame di prova: la sessione reale deve usare quel processo.

## 2. Baseline: cosa esiste realmente

Le osservazioni seguenti derivano dai sorgenti del commit indicato, non da un'esecuzione autonoma. I nomi delle nuove API, strutture, file e test nelle sezioni successive sono **proposte**, non simboli già presenti nel repository. Prima di iniziare, confermare la baseline con build e test effettivi; se si adotta un commit più recente, aggiornare l'inventario.

| Sorgente NovaOS | Evidenza e responsabilità attuale |
|---|---|
| [`kernel/wm/wm.h`, `WND` e API `Wm*`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/wm/wm.h#L70-L135) | Struttura in kernel con frame, restore, stile, stato, z-order, owner, sessione, cursore, puntatore `user` e callback `on_paint`, `on_mouse`, `on_key`, `on_tick`, ecc. |
| [`kernel/wm/wm.c`, `draw_window`, `with_backdrops`, `WmComposite`, `compose`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/wm/wm.c#L973-L1153) | WM software: sfondo cached, finestre in z-order, decorazioni e painter, overlay, `GdiPresent`, cursore, `GdiFlip`. Damage globale o parziale ed espansione per blur. |
| [`kernel/wm/desktop.c`, shell e loop](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/wm/desktop.c#L2300-L2441) | Input, desktop, timer, tick, foreground boost, process rundown, login e consenso. Il rendering avviene con desktop lock e rilascio del big kernel lock; i painter possono riacquisire lock. |
| [`kernel/gdi/gdi.c`, display e present`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/gdi/gdi.c#L469-L535) | Backbuffer software, mapping delle coordinate monitor, scaling, damage e page flipping; il renderer desktop non coincide con `gdi32.dll` delle app. |
| [`kernel/gdi/gdi.c`, blur`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/gdi/gdi.c#L1085-L1221) | Blur separabile e cache dei backdrop. Preservare algoritmi, parametri e arrotondamenti. |
| [`kernel/um/um_gui.c`, `sys_gui_create`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/um/um_gui.c#L780-L895) | Crea `GuiWin`, bitmap nell'address space dell'app, `WND` e callback. WoW64 usa VA accessibile a 32 bit. |
| [`kernel/um/um_gui.c`, `gui_paint`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/um/um_gui.c#L379-L418) | Legge righe visibili della bitmap con `um_read()` dal processo proprietario e le disegna via `GdiBlitBGRAScaled`; gestisce scala e embedding. |
| [`kernel/um/um_gui.c`, `present_damage`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/um/um_gui.c#L2229-L2251) | `CTL_PRESENT` invalida la regione, convertita da pixel bitmap a coordinate logiche; fallback a invalidazione globale in alcuni casi. |
| [`kernel/um/um_gui.c`, direct present`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/um/um_gui.c#L2724-L2976) | Overlay GPU diretto con controllo di owner, monitor, occlusioni, popup, ombre, dock e cursore; ripristino GDI quando il percorso diretto non è applicabile. |
| [`kernel/apps/`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/apps) | App native e relativi painter/callback: Explorer, Notepad, Terminal, Settings, Calendar, Photos, Store, Setup e altri. Sono dipendenze reali della migrazione. |
| [`userland/user32/`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/user32), [`gdi32`](https://github.com/dean-plude/NovaOS/tree/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/gdi32) | Mantengono ABI pubblica Win32, controlli e painting delle app, inclusi x64 e x86; non sostituirli. |
| [`userland/dcomp/dcomp.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/userland/dcomp/dcomp.c), [`kernel/um/um_gpu.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/um/um_gpu.c) | DirectComposition e percorso GPU da preservare. Il desktop software non è l'unico produttore del display. |
| [`kernel/wm/logon.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/wm/logon.c), [`consent.c`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/kernel/wm/consent.c) | Percorso di autenticazione/consenso e routing protetto dell'input; non trasferire indiscriminatamente privilegi al WM ordinario. |

### 2.1 Dipendenze che rendono impossibile un semplice spostamento di `wm.c`

1. `GuiWin` conserva un `WND*` in kernel; le syscall chiamano `Wm*` in modo sincrono e usano lo stesso stato sotto `DesktopLock`.
2. Le bitmap sono indirizzi virtuali del processo client, non automaticamente indirizzi validi nel nuovo WM.
3. I painter nativi usano puntatori, callback, stato, file e servizi kernel; non possono essere invocati da Ring 3.
4. `GdiPresent`, cursore e overlay GPU condividono ordinamento e accesso alle pagine di scanout.
5. Login, consenso e session switching condividono oggi il loop di input/rendering: il processo WM non deve ottenere credenziali o il diritto di simulare input privilegiato.

L'unità di migrazione è quindi **la responsabilità**, non il singolo file. Si deve separare il rendering dalle operazioni privilegiate prima di cambiare privilege level.

## 3. Architettura target

Il nome `nova-wm.exe` è provvisorio. Usare il processo nativo e la toolchain PE già esistenti in NovaOS. Nessuna dipendenza da POSIX, ELF, Toykit o GTK; nessun cambio di architettura NT.

```text
RING 3 — sessione interattiva

  App Win32 x64/x86                  App native / shell NovaOS
  USER32 + GDI32 + DComp              stessi painter / stessi asset
             |                                  |
             | bitmap + GUI ABI esistente       | API user-mode / servizi
             v                                  v
  +-------------------------------------------------------------+
  | nova-wm.exe                                                 |
  |                                                             |
  | WM policy: geometria, focus, z-order, hit test, snap, popup   |
  | Shell: desktop, dock, Start, menu, switcher                    |
  | Renderer: GDI software, decorazioni, blur, damage, cursore    |
  | Scene: metadati coerenti + superfici mappate/copiabili         |
  +-----------------------------+-------------------------------+
                                | IPC privato versionato
========================= confine Ring 3 / Ring 0 =========================
                                v
  +-------------------------------------------------------------+
  | GUI broker kernel                                           |
  | validazione GUI ABI, identità/handle, ownership e lifetime    |
  | routing messaggi Win32, sessioni, input, controllo accessi    |
  | mapping/revoca superfici, display grant e present            |
  | autorizzazione e arbitraggio overlay GPU, recovery           |
  +-----------------------------+-------------------------------+
                                v
       HAL / display / GPU / input drivers / scanout

  Desktop sicuro e bootstrap: percorso separato, arbitrato dal kernel.
```

Lo schema rappresenta responsabilità, non un call graph definitivo. Le app continuano a invocare la GUI ABI esistente (`NtNovaGui*`) e non devono conoscere il nuovo protocollo. Il broker traduce richieste e notifiche verso il WM. USER32 e il window server non acquisiscono nuove semantiche pubbliche.

### 3.1 Ownership: un solo proprietario per ogni stato

| Stato | Owner target | Regola |
|---|---|---|
| Identità di processo/thread, HWND/GUI ID pubblici, accessi e sessione | Kernel + USER32 secondo i contratti attuali | Identificatori verificati; nessun puntatore kernel esportato. |
| Stato autorevole del WM ordinario (frame, z-order, focus visuale, capture, snap, popup, relazioni di owner) | WM Ring 3 | Il kernel mantiene soltanto gli identificatori e i riferimenti necessari a validazione, routing e sicurezza; non un secondo WM. |
| Code messaggi, hotkey autorizzate, foreground boost, process teardown | Kernel/USER32 esistenti | Le decisioni del WM vengono validate e applicate senza accedere alle sue strutture private. |
| Bitmap client e relativi oggetti di memoria | Client + memory manager kernel | Lifetime e permessi sotto controllo kernel; WM può leggere solo il grant valido. |
| Scene graph, cache, font, decorazioni, damage, backbuffer software | WM Ring 3 | Una sola pipeline ordinaria; niente painter kernel invocati da `compose`. |
| Scanout, framebuffer reale, GPU resource, fence, modeset | Kernel/driver | Accesso mediato da grant, epoch e validazione. |
| Login, consent, credenziali, scelta della sessione attiva | Autorità privilegiata esistente | Un WM ordinario non può leggere input sicuro né autorizzare escalation. |

Una cache kernel di dati necessari al routing/overlay non deve diventare una seconda implementazione delle policy. Usare aggiornamenti atomici versionati, invalidare la cache su teardown e fail closed in caso di divergenza. L'owner delle policy Win32 che già risiedono in USER32 non cambia.

## 4. Contratto kernel ↔ WM

### 4.1 Trasporto: riusare prima di inventare

Valutare section/shared memory, event e primitive IPC già funzionanti in NovaOS; verificare timeout, reset, permessi, supporto x86/x64 e rundown. Implementare un piccolo broker privato usando le primitive effettivamente disponibili. Non clonare TWP/UCHAN e non implementare una nuova infrastruttura IPC generale come prerequisito.

Distinguere **piano di controllo** (create/destroy/geometry/focus, modalità video, ecc.) e **piano dati** (pixel e damage). Le operazioni asincrone come present/damage non richiedono una round trip sincrona per ogni frame; le operazioni Win32 che hanno risposta sincrona attendono una risposta con timeout e rundown. Mantenere l'ordine per finestra e le semantiche di create/show/resize/destroy.

Una prima implementazione può utilizzare richieste copiate e una coda bounded; shared memory per i dati ad alta frequenza è preferibile se già supportata in modo sicuro. Le notifiche devono essere event-driven oppure riprodurre il tick esistente dove necessario. Niente busy polling.

### 4.2 Messaggi proposti

Nomi illustrativi; non aggiungere nuove API Windows pubbliche. Eventuale syscall privata `NtNovaWmCtl` solo dopo audit delle primitive esistenti e dell'assegnazione dei numeri. Conservare la tabella ABI esistente e le modalità WoW64.

| Operazione privata | Direzione | Esito / vincolo |
|---|---|---|
| `REGISTER_WM` / `UNREGISTER_WM` | WM → kernel | Ruolo autorizzato, unico per sessione; nuova epoch; mapping revocabile. |
| `GET_BOOTSTRAP` | WM → kernel | Versione ABI, sessione, monitor, DPI, stato iniziale e limiti. Nessuna memoria kernel esposta. |
| `WAIT_EVENTS` / `GET_EVENTS` | WM ↔ kernel | Create/destroy, proprietà, input, mode change, process exit; ordinamento e wakeup senza perdite. |
| `WINDOW_REQUEST` / `WINDOW_REPLY` | Broker ↔ WM | Create/query/show/move/resize/activate/capture; correlazione della richiesta, esito validato. |
| `SURFACE_ACQUIRE` / `SURFACE_RELEASE` | WM → kernel | Grant read-only, generazione, validazione di dimensioni/stride, lifetime. |
| `SURFACE_UPDATE` | Kernel → WM | ID, generation, present sequence, damage; niente copia di pixel nel messaggio. |
| `INPUT_EVENT` | Kernel → WM | Input grezzo ammesso per la sessione; seriale, tipo, coordinate e timestamp. |
| `DISPATCH_GUI_EVENT` | WM → kernel | Consegna ai client di eventi ammessi, destinazione e sessione verificati. Non consente l'invio arbitrario di messaggi privilegiati. |
| `PUBLISH_STATE` | WM → kernel | Commit coerente dei soli dati richiesti al broker/driver, con generation. |
| `DISPLAY_GRANT` / `DISPLAY_PRESENT` | WM → kernel | Buffer autorizzato, damage validato, generation modalità; conferma distinta dalla richiesta. |
| `OVERLAY_POLICY` / `OVERLAY_REVOKE` | WM ↔ kernel | Autorizzazioni coerenti con scena, occlusioni, monitor, epoch e fence. |
| `FRAME_ACK` | Kernel → WM | Conferma del risultato di present secondo le garanzie del backend; non inventare un vblank non esistente. |
| `RESYNC` / `SESSION_REVOKE` | Kernel ↔ WM | Recupero perdita di coerenza e revoca del grant; non perdere create/destroy o input discreto. |

### 4.3 Wire format: requisiti minimi

Formato a dimensioni fisse, con padding esplicito, campi riservati zero e `static_assert` su layout. Esempio di header da affinare nel primo patchset:

```c
/* PROPOSTA: ABI privata, non è un export Windows. */
typedef struct NovaWmHeader {
    uint32_t size;              /* dimensione totale validata */
    uint16_t version;           /* versione del protocollo */
    uint16_t opcode;
    uint64_t wm_epoch;          /* istanza del WM */
    uint64_t sequence;          /* correlazione/ordinamento */
    uint64_t window_id;         /* ID broker; 0 per operazioni globali */
    uint64_t window_generation;
} NovaWmHeader;
/* Layout proposto: 40 byte; verificare sizeof/offset x86 e x64. */
```

Un descrittore superficie contiene `surface_id`, generazione, identificativo owner, dimensioni, stride in **byte**, lunghezza mappata, formato pixel effettivo, rettangolo sorgente, scala e present sequence. Un descrittore display contiene monitor ID, mode generation, risoluzione fisica, origine logica, DPI/scala, stride e identificativi dei buffer. Gli identificatori non devono essere interpretabili come VA kernel.

Validare enum, dimensioni, overflow, coordinate negative, bounds, offset, ownership, PID/handle reuse, stato della sessione e delle generazioni. Una richiesta fallita non deve mutare parzialmente lo stato. Definire massimi misurati per finestre, buffer, eventi, regioni e byte mappabili; evitare array o ring non limitati.

### 4.4 Lock, reentrancy e backpressure

- Nessuna attesa del WM mentre sono detenuti `DesktopLock`, big kernel lock, spinlock, filesystem lock o lock del processo necessari al WM o al driver. Separare validate/capture, enqueue, unlock, wait, revalidate/commit.
- Non invocare callback client o codice user mode sotto lock kernel. Il WM non attende in modo sincrono un client che è già bloccato su una risposta del WM. Tracciare i casi `SendMessage`, message box, resize, process exit, cross-process embedding, popup e modal loop.
- Eventi di geometria/input discreto e lifecycle affidabili; damage e mouse move coalescibili soltanto dove la semantica esistente lo consente. In caso di overflow: backpressure o resync esplicito, mai perdita silenziosa di destroy, key-up o button-up.
- Timeout e cancellazione per richieste sincrone; uscita del client o del WM sveglia gli attori in attesa. Il kernel non può rimanere bloccato su un WM guasto.
- Evitare inversione di lock tra GUI, MM, display, GPU e filesystem. Documentare la lock order e testare i cicli di attesa con fault injection.

## 5. Superfici: migrazione senza regressione GDI

### 5.1 Prima mantenere l'ABI esistente

`sys_gui_create` restituisce al client bitmap VA, stride e dimensioni con il contratto attuale. Non cambiare gli indirizzi attesi da USER32, il formato delle bitmap, il clipping, il resize o il modello WoW64. `CTL_PRESENT` continua a rappresentare la pubblicazione del contenuto/damage; i casi embedded devono mantenere source offsets, clipping e proprietà cross-process. Auditare anche `CTL_SET_BACK`, `CTL_XBLIT`, `gui_grow_bitmap`, `CTL_SET_SCALE`, i cursori e tutti i percorsi che modificano o leggono le bitmap.

### 5.2 Due backend transitori, una sola API di superficie

**A — snapshot/copia bounded (iniziale):** il broker legge in modo validato la regione del client e la rende disponibile in una superficie controllata. Usare le stesse regole di scala/clipping del `gui_paint()` attuale. Non duplicare l'intero framebuffer per ogni richiesta. È un percorso conservativo per dimostrare il porting prima di introdurre mapping cross-process. Misurare costo e memoria; non dichiararlo zero-copy.

**B — superficie condivisa (target preferito):** oggetto kernel referenziato, mappato R/W nel produttore e read-only nel WM, con grant limitato al backing della superficie. Adottarlo dopo aver provato la corretta vita delle pagine lazy-committed, dei mapping sostituiti e dell'accesso x86. Se le primitive section non sono sufficienti, migliorare il backing solo nella misura richiesta. Un VA del produttore non è un handle.

La protezione read-only del WM **non** impedisce al produttore di modificare la sua bitmap. Non promettere snapshot atomico o assenza di tearing senza sincronizzazione del produttore. Per i percorsi che possono pubblicare un buffer stabile, usare front/back e release; per le bitmap legacy, preservare la semantica corrente, oppure usare copia pubblicata al present con una verifica specifica. Documentare dove resta la race già esistente e verificare che la migrazione non la peggiori. Non trasformare indiscriminatamente `GetDC`, `BitBlt`, rendering in background o `CTL_XBLIT` in una nuova semantica di commit.

### 5.3 Lifetime e generazioni

```text
ALLOCATED → PUBLISHED → ACQUIRED → RETIRED → FREE
                  ↑          |          |
                  +-- release+          +-- dopo ultima ref / fence
```

- Create: il kernel alloca/riferisce backing, associa owner e dimensione, pubblica ID+generation. Il WM acquisisce soltanto il grant associato.
- Present: pubblica nuova sequence e damage; invalidazioni coalescibili preservano la regione complessiva necessaria.
- Resize/DPI: nuovo backing o nuova generation se cambiano geometry/stride/mapping; il vecchio rimane valido finché esistono lettori legittimi. Il WM non può utilizzare un descriptor di generation vecchia con un backing nuovo.
- Destroy/process exit: rimuovere dalla scena, ritirare grant, impedire nuovi acquire, liberare solo dopo rundown e release (o revoca sicura dell'address space).
- WM exit: revocare mapping e grant dell'istanza, drenare fence, chiudere riferimenti, annullare richieste e avviare recovery. Non riutilizzare sequence/handle vecchi in una nuova epoch.

Per l'app Win32, HWND, messaggi, dimensioni e ritorni delle API non devono cambiare salvo bugfix necessario e separatamente documentato.

## 6. Display, GPU e input

### 6.1 Presentazione

Trasferire il rendering della scena e il suo backbuffer nel WM, non il controllo privilegiato dei driver. Inizialmente usare un buffer condiviso autorizzato e un servizio kernel di presentazione; non mappare MMIO, VRAM arbitraria, RAM fisica o page tables. La prima soluzione può copiare le regioni valide verso il backend esistente. In seguito il grant può mappare esclusivamente i buffer di scanout appropriati, solo se necessario e sicuro.

Riprodurre il comportamento di `GdiPresent`/`GdiFlip`: coordinate logiche e fisiche, pitch, monitor, scaling, conversione, page-flip e ripristino del damage precedente. Conservare i parametri blur, font, blending e arrotondamento. Confermare i pixel con screenshot QEMU. Un ack di present deve dichiarare che cosa certifica il backend; non confondere accettazione con visualizzazione fisica/vblank.

Mode set, hotplug e DPI: il kernel sospende l'uso della vecchia mode generation, revoca o sostituisce i grant, notifica il WM, attende il nuovo frame validato. Le richieste stale vengono rifiutate. Conservare anche safe mode, monitor con origine negativa e coordinate miste; verificare che i client x86 vedano la stessa ABI.

### 6.2 Percorso GPU diretto: requisito, non optional

NovaOS usa `UmGuiGpuPresent`, `VgpuOverlayPresent`, monitor e controllo delle occlusioni per alcune applicazioni GPU. Non confondere questo meccanismo con il direct scanout fullscreen a lease di SaunaOS: sono modelli diversi.

Durante le fasi intermedie il fallback GDI può essere usato come modalità di debug e per portare il software path. **Non è consentito disabilitare permanentemente il direct presentation esistente e chiamare la migrazione completa.**

Target:

- Il WM pubblica una decisione di visibilità/eligibility basata sulla stessa regola di `overlay_alone`, `WmRectUncovered` e copertura shell/cursore della baseline, con scene sequence e mode generation.
- Il broker kernel verifica risorsa GPU, owner, HWND e grant, e conserva soltanto lo stato necessario alla sincronizzazione; il driver mantiene fence e controllo di scanout.
- Cambio di geometria, z-order, popup, cursore, dock, monitor, secure desktop, sessione o morte WM revoca l'autorizzazione pertinente prima di mostrare la nuova scena.
- Invalidare present tardivi usando epoch/generation e rispettare `UmGuiGpuStop`/`Start`: un frame vecchio non deve riapparire sopra il desktop appena composto.
- Gestire ordine tra page flip, overlay e present worker; riusare il fallback GDI già funzionante quando la finestra non è più eleggibile. Non sostituire DComp, DXGI, Mesa, DXVK o VKD3D.

Verificare i percorsi GPU disponibili nel profilo QEMU di baseline; quelli non disponibili vanno registrati come non validati, non dichiarati funzionanti.

### 6.3 Input e sicurezza della sessione

Il kernel conserva l'acquisizione e l'arbitraggio dell'input privilegiato. Il WM riceve soltanto eventi ammessi per la sessione corrente e applica le regole esistenti di hit test, mouse capture, focus, z-order e routing. Il broker verifica il destinatario e la provenienza prima di consegnare gli eventi a USER32. Conservare Raw Input, touch/pen, wheel orizzontale, X1/X2, hotkey, tastiera, layout, key-up, modal dialog e foreground boost.

Durante login, blocco, cambio utente e consenso, il kernel deve sospendere il grant ordinario e l'inoltro dell'input protetto, impedire overlay GPU e ripristinare il percorso autorizzato. Riprendere il WM soltanto nella sessione corretta con un nuovo stato coerente. Preservare la logica di `g_secure_keys` / `g_secure_stale` contro la propagazione di key-up e repeat attraverso la transizione. Non esportare al WM credenziali, token privilegiati o buffer appartenenti ad altre sessioni.

Non è richiesto spostare login/consenso in Ring 3 in questa milestone; se rimane un renderer privilegiato minimale per questi schermi, deve essere separato, esplicitamente autorizzato e non utilizzato per il desktop normale. Auditare screenshot/capture, secure desktop e ritorno dalla sospensione per evitare leak e contenuto stale.

## 7. Painter nativi e shell: il vero blocker

NovaOS non ha soltanto applicazioni Win32 esterne: una parte della shell e molte applicazioni native è implementata in `kernel/apps` e viene dipinta tramite callback `WND.on_paint`. Non è possibile trasferire un puntatore `WND*`, un `void* user`, un `RamNode*` o una funzione kernel a Ring 3.

### 7.1 Regola di porting

Portare la parte grafica e la logica UI usando lo stesso sorgente per quanto possibile. Sostituire le sole dipendenze kernel: allocazione, file, registry, clock, process launch, network/status, power/display e input. Per file e processi preferire API Win32/NT native già esistenti; se un'operazione richiede privilegi, introdurre una richiesta specifica validata, non un servizio generico che esegua codice kernel per conto del WM.

### 7.2 Sequenza

1. Separare i painter puri e le strutture locali del WM dalle dipendenze kernel; definire un `RenderTarget` e un adattatore di piattaforma minimale.
2. Estrarre primitive GDI desktop, font/icon/PNG e asset. Preservare layout e resa esatti. Non confonderle con l'implementazione di `gdi32.dll` usata dai programmi.
3. Portare la shell (`shell_background`, `shell_overlay`, dock, Start, ricerca, desktop icons, switcher, wallpaper) con gli stessi asset e regole; non cambiarne design.
4. Durante la transizione un'app nativa non ancora portata può dipingere in una superficie offscreen tramite un adattatore Ring 0 esistente, indipendente dalla composizione. Il WM riceve solo pixel e metadati; non chiama una funzione kernel arbitraria. Questa eccezione deve essere inventariata, bounded e temporanea.
5. Estrarre ogni app nativa ordinaria come client PE indipendente con finestre Win32 e message loop propri. Un painter nel compositor è ammesso solo durante la transizione. I servizi privilegiati restano nel kernel o nel servizio autorizzato.

### 7.3 Checklist dipendenze applicative

| Area | Integrazione da verificare |
|---|---|
| Explorer / desktop icons | Enumerazione directory, metadati, icone, drag/drop, apertura file, context menu. |
| Notepad / Photos / Calendar | File, decoding, testo, input, clock, dialoghi. |
| Terminal | Console, job/process launch, I/O, scrollback, keyboard; nessun blocco del loop WM su processi. |
| Settings | Config, display/DPI, rete, input e preferenze; accesso privilegiato solo via broker. |
| Store / Setup / Welcome | Installazione, rete, disco, operazioni privilegiate, modalità live; preservare flusso e sicurezza, non dare privilegi kernel alla UI. |
| Wallpaper / iconset / font | Decode, cache, file changes e persistenza; stessi asset e rendering. |

Il rendering ordinario deve funzionare senza painter kernel a fine milestone. Le eventuali UI di recovery, login/consenso e setup privilegiato su percorsi esplicitamente separati vanno dichiarate nel report; il desktop normale e le app che vi appartengono non possono essere lasciati indefinitamente nel bridge. Non eliminare app non ancora portate per far passare i test.

## 8. Roadmap di implementazione e gate

Ogni fase deve compilare e avviarsi da sola. Patch piccole, testate, reviewable; aggiornare un evidence ledger dopo ogni fase. Non passare alla successiva con regressioni irrisolte. Non stimare durata prima dell'audit dei call site e dell'effettiva baseline.

| Fase | Risultato richiesto | Gate di uscita |
|---|---|---|
| **M0 — Baseline** | Build pulita del commit scelto; QEMU profili software/GPU disponibili; inventario call site, lock, `WND`, bitmap, `Gdi*`, servizi e painter. | Screenshot di riferimento, report test (pass/fail/skip), metriche e riproducibilità. Nessun cambio funzionale. |
| **M1 — Seam del renderer** | Introdurre adattatori per superficie, input/display, allocazione e risorse. `wm.c`/GDI ancora in Ring 0, stessi algoritmi. | Pixel parity e suite baseline; stesso desktop. Nessun nuovo owner dello stato. |
| **M2 — Processo e grant** | Avvio controllato di `nova-wm.exe`; registrazione, IPC, grant display, revoke, death/rundown. Test pattern su display autorizzato in profilo esplicito. | CPL3 verificato, grant a processo non autorizzato negato, crash/restart e mode change senza panic. Questo **non** è il desktop migrato. |
| **M3 — Superfici e compositor software** | Estrarre compositor/renderer reale in Ring 3; snapshot/copy o mapping bounded delle bitmap; frame e cursor ordering; il WM kernel può essere ancora authority transitoria. | Due processi Win32 indipendenti, finestre sovrapposte, move/resize, clipping, DPI e present coerenti; screenshot parity. Un solo presenter attivo. |
| **M4 — Shell e painter** | Portare shell, decorazioni, risorse e app native al percorso Ring 3. Bridge offscreen per app non ancora portate, con inventario. | Start/dock/search/Alt+Tab/desktop/tema corrente e app native visibili e interattive; niente painter kernel nella composizione. |
| **M5 — Policy e stato Window Manager** | Separare le decisioni di composizione dalle responsabilità canoniche di USER e del broker. Adattare `NtNovaGui*` e i call site `Wm*` e `GuiWin.wnd`, mantenendo uno stato Win32 autorevole. | Semantica Win32 x64/x86, popup/modal, focus/capture, embedding, z-order, process teardown, shell e input invariati. Nessun doppio WM autorevole. |
| **M6 — Parità completa** | Completare porting painter ordinari, monitor/DPI/modeset, GPU direct present, sessioni e secure desktop, sospensione/recovery. | Tutti i test pertinenti esistenti e nuovi; comportamento GPU e desktop verificato contro baseline. Nessun bypass permanente. |
| **M7 — Desktop modulare e ritiro del legacy** | Compositor dedicato, Explorer e app native PE indipendenti, superfici Win32 condivise e ritiro del compositor ordinario Ring 0. | Tutti i requisiti e i test della sezione 8.2 superati. M8 resta subordinata a questo gate. |

### 8.1 Strategia di commutazione

Le nuove build standard selezionano `NOVA_WM_SCENE_TEST=ON` e `NOVA_WM_SURFACES_ONLY=ON`. Il PE dedicato interpreta superfici USER e metadati generici. `-DNOVA_WM_SURFACES_ONLY=OFF` seleziona esplicitamente il profilo di transizione con replay dei painter. `-DNOVA_WM_SCENE_TEST=OFF` mantiene disponibile la baseline Ring 0 nelle configurazioni diagnostiche. Una cache CMake esistente conserva le opzioni già selezionate. Il broker serializza la proprietà della presentazione per sessione e display.

La build usata dai job CI esistenti seleziona esplicitamente il profilo di transizione, richiesto dal protocollo seriale del relativo Terminale. La suite core completa e la pubblicazione automatica usano ancora quell'immagine, mentre i replay del compositor dedicato agiscono sulle finestre native.

Per evitare due codebase, estrarre il nucleo condiviso e compilare/adattare la stessa logica. Il flag non deve diventare una soluzione permanente. Se il WM fallisce, il kernel revoca il ruolo e recupera una console o un percorso recovery noto; durante la transizione può ripristinare la modalità legacy solo dopo revoca completa. A fine milestone non riattivare un secondo desktop normale in kernel come fallback silenzioso.

Durante la transizione documentare eventuali limiti del recupero. Il gate M7 richiede che il riavvio del compositor mantenga vive le app e ristabilisca correttamente le loro superfici.

### 8.2 Definition of Done vincolante di M7

1. `nova-wm.exe` è un processo PE Ring 3 dedicato alla composizione. La sua build esclude la logica e i painter di Start, Explorer, Settings, Photos, Notepad, Terminal e App Store. Un solo compositor attivo per sessione gestisce composizione, clipping, decorazioni di sistema, dirty regions e presentazione.
2. La shell predefinita `explorer.exe`, un PE nativo Ring 3 sostituibile, possiede desktop, wallpaper, icone, menu Start, dock e relative interazioni. Il suo lifecycle è indipendente dal compositor e dalle applicazioni.
3. Le applicazioni native ordinarie sono eseguibili PE Ring 3 indipendenti, con PID, address space, finestre, message loop e lifecycle propri. La shell e le app usano USER32, GDI32, COMCTL32, GDI+ e Direct2D dove appropriato. Le funzionalità mancanti si aggiungono alle API esistenti. I produttori pubblicano le superfici attraverso il contratto di composizione condiviso. Il compositor consuma superfici, danno e metadati validati senza invocare callback di painting delle app.
4. Il sottosistema USER e il broker GUI del kernel conservano l'autorità canonica sugli HWND, i controlli di sicurezza, le code dei messaggi, l'ownership delle superfici e l'isolamento. Le decisioni del compositor riguardano la composizione. Le responsabilità proprie di Win32k restano nel sottosistema USER.
5. UI, temi, geometrie, interazioni e funzionalità mantengono la parità visiva e funzionale. Restano operativi DirectComposition, DXGI, presentazione GPU diretta, WoW64, multi-monitor, DPI e secure desktop.
6. Il compositor ordinario Ring 0 e i bridge temporanei vengono ritirati progressivamente. Il kernel conserva i meccanismi privilegiati e i percorsi delimitati di bootstrap, sicurezza e recupero. L'attuale PE monolitico è una fase intermedia. I 14 commit già realizzati e il codice funzionante restano in cronologia e vengono riutilizzati nei rispettivi processi.
7. Estrazione delle app, shell e contratti di composizione procedono in parallelo con interfacce condivise coordinate e commit funzionali verificati. L'integrazione avviene su macOS e il gate M7 precede l'avvio di M8.

### Shell sostituibile

- Il compositor conosce superfici, Z-order applicato al rendering, composizione, clipping, decorazioni di sistema, invalidazione, effetti e presentazione. Start, taskbar, Dock, Launchpad e AppMenu sono contenuti della shell.
- La sessione avvia una shell Ring 3 configurabile. `explorer.exe` è la scelta predefinita e usa le API Win32 canoniche. La sessione ammette shell indipendenti di terze parti e, in milestone future, `aquashell.exe`. Avvio e vita delle app e del compositor sono indipendenti dalla presenza, terminazione, sostituzione o ripartenza della shell.
- Il file manager è avviabile con qualsiasi shell e anche in sua assenza. Il broker USER valida sessione, ownership e durata delle registrazioni generiche di superfici desktop, finestre di sistema, aree riservate per monitor, popup e overlay. Le shell usano le API Windows comuni, tra cui AppBar per le riserve di area applicabili.
- `HKCU\Software\NovaOS\Desktop\Shell` accetta il nome di un PE GUI distribuito con il sistema oppure il percorso assoluto di una shell installata sotto `C:\Programs`. La stringa vuota avvia la sessione senza shell. Il supervisore verifica il token ordinario e la registrazione autorizzata del desktop nella sessione attiva.
- Shell, tema, compositor e applicazioni hanno confini indipendenti. Il futuro motore MSStyles+ sarà condiviso fra shell e app. Aqua Shell, Global AppMenu, menu bar, Dock di Aqua, Launchpad, Control Center e nuovi temi sono fuori perimetro di M7.
- Il gate esegue una seconda shell contenente soltanto desktop e launcher. La prova avvia la shell minima al posto di Explorer, apre app Win32 ed esercita finestre, input e focus. Termina poi la shell minima e ripristina Explorer nella stessa sessione. Verifica la continuità dei PID del compositor e delle app, il rendering, il file manager indipendente e l'avvio di un'app mentre la shell è assente.

Nel profilo `NOVA_WM_SURFACES_ONLY`, il compositor continua a ricevere superfici USER anche con la shell assente. Presenta uno sfondo neutro fino alla pubblicazione di una superficie desktop. Le schermate protette, il setup e il recupero conservano i propri percorsi. I target di presentazione non idonei e le finestre senza superfici USER possono ancora attivare il renderer di compatibilità. Il loro ritiro dal percorso ordinario resta parte del gate M7.

La scoperta di finestre e processi avviene attraverso `EnumWindows` e `GetWindowThreadProcessId`. Il broker valida la sessione e la proprietà degli HWND pubblicati. App e shell leggono il foreground con `GetForegroundWindow`. Per attivare un HWND esterno, il broker verifica l'autorità del chiamante. Il clic sulle AppBar concede al thread proprietario un'autorizzazione breve e monouso. Il compositor non partecipa a queste decisioni.

Ogni monitor può avere una superficie della shell. `SetShellWindow` identifica la radice e l'estensione USER32 `RegisterDesktopWindow` registra gli HWND di sfondo aggiuntivi. Il broker riserva il backing entro i limiti di una singola superficie agli HWND della shell attiva. La durata della registrazione coincide con quella dell'HWND.

La pagina Schermo usa `ChangeDisplaySettingsExW` per disposizione e modalità. NovaOS estende questa API con una richiesta `DM_LOGPIXELS` separata per la scala. USER32 inoltra la richiesta al broker, che valida la sessione, applica il valore e pubblica le notifiche DPI. [ChangeDisplaySettingsExW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexw)

| Test obbligatorio | Esito richiesto |
| --- | --- |
| Terminare Explorer e riavviarlo | Il compositor e le app conservano i rispettivi PID e rimangono operativi. Start, dock e desktop tornano utilizzabili nella stessa sessione senza riavviare il sistema. |
| Terminare Photos, Settings e Notepad, uno per volta | Il desktop e le altre app rimangono utilizzabili. Si revocano solo le risorse del processo terminato. |
| Terminare e riavviare il compositor | Le app mantengono i PID e le finestre. Le superfici vengono preservate o ristabilite correttamente e riprendono a essere presentate. |
| Aprire due applicazioni native | Due PID e address space distinti, con HWND associati ai rispettivi processi e message loop indipendenti. |
| Ispezionare la build del compositor | Il grafo di compilazione e di link esclude i painter e la logica delle app e della shell. |
| Verificare shell e app | Import e comportamento runtime attestano l'uso effettivo delle API Win32 canoniche e della pubblicazione ordinaria delle superfici. |
| Eseguire nuovamente parità e regressione | Rieseguire tutti i test di parità e regressione applicabili, inclusi i percorsi GPU, WoW64, multi-monitor, DPI e secure desktop. Registrare artefatti e risultati nel ledger. |

## 9. Piano di test e acceptance criteria

### 9.1 Baseline riproducibile

Usare gli strumenti QEMU e la CI upstream, non creare un harness parallelo. Il README descrive build `cmake ..`, `make` e target `run`; seguire [`docs/building.md`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/docs/building.md) per opzioni reali. Registrare commit, compiler, ISO/image, QEMU, KVM o TCG, vCPU, RAM, risoluzione, GPU, monitor, input, modalità video, asset, versioni delle app e risultati. Non comparare KVM con TCG o macchine/configurazioni diverse.

Test upstream direttamente individuati:

| Test | Fonte |
|---|---|
| GUI di base | [`080-guitest.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/core/080-guitest.py) |
| Input | [`082-inputtest.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/core/082-inputtest.py) |
| Display persistence | [`128-save-display-mode.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/core/128-save-display-mode.py) |
| DComp | [`159-dcomptest.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/core/159-dcomptest.py) |
| OpenGL present / monitor | [`112-gltest-present.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/graphics/112-gltest-present.py), [`113-gltest-monitors.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/graphics/113-gltest-monitors.py) |
| D3D present | [`212-d3dtest-present.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/graphics/212-d3dtest-present.py) |
| DComp GPU / lifecycle / direct | [`217-dcomptest-dxvk.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/graphics/217-dcomptest-dxvk.py), [`218-dcomptest-life.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/graphics/218-dcomptest-life.py), [`219-dcomptest-direct.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/graphics/219-dcomptest-direct.py) |
| Monitor hotplug | [`010-hotplug.py`](https://github.com/dean-plude/NovaOS/blob/ed7fc701269677ea8d45e93420690d93eac9edb8/tests/selftest/devices/monitors/010-hotplug.py) |

Eseguire inoltre l'intera suite core e le suite grafiche pertinenti disponibili nel profilo. Smoke test del corpus applicativo upstream (ad es. Notepad++, Firefox, VLC, un'app x86 e un'app DComp) con le stesse versioni della baseline. Non dichiarare supporto a un'app o a hardware non provati. Un test già fallito sulla baseline è una condizione nota da registrare, non un pass. Non disabilitare test per ottenere un esito favorevole.

### 9.2 Nuovi test necessari (nomi proposti)

| Test proposto | Assert reale |
|---|---|
| `wm-ring3-boot` | Process image, CPL3 verificato con tracing kernel; frame composto dal processo, ack reale; nessuna chiamata al compositor legacy nel desktop ordinario. |
| `wm-ring3-pixel-parity` | Screenshot di scene identiche legacy/Ring 3; maschere soltanto per dati dinamici documentati (clock, cursore, contenuti non deterministici). Stesse coordinate, colori, font, alpha, ombre, sfondi, menu. |
| `wm-ring3-damage` | Frame parziale vs full reference render della stessa scena immutabile, con cache/overlay gestiti coerentemente; nessun pixel stale dopo move, popup, minimize, wallpaper, blur. |
| `wm-ring3-surfaces` | Due processi indipendenti, create/destroy/resize in loop, `CTL_XBLIT`, embedding, generazioni stale, morte produttore, invalid mappings e stride/overflow. Nessun UAF/leak. |
| `wm-ring3-input` | Focus, capture, key-up, mouse/touch/pen, raw input, hotkey, modal, Alt+Tab; nessun input di altra sessione. |
| `wm-ring3-overlay` | GPU direct → occlusione → GDI → direct, popup/cursore, monitor switch, fence tardiva, stop/start, revoca alla morte WM. Verifica pixel, non solo HRESULT/log. |
| `wm-ring3-death` | Kill, fault, uscita normale e timeout del WM durante present, resize, input e GPU; kernel vivo, grant revocato, nessuna attesa pendente, recovery/restart o console. |
| `wm-ring3-security` | Processo non autorizzato tenta claim, mapping di superficie altrui, grant display, ID stale/forged, input privilegiato, present fuori bounds. Tutti negati e kernel stabile. |
| `wm-ring3-session` | Login, lock/unlock, consent, fast user switching, shutdown, suspend/resume e display recovery; assenza di pixel/input protetti nel WM ordinario. |
| `wm-ring3-stress` | Cicli create/resize/destroy, crash e restart, cambi risoluzione; coda bounded, memoria e handle ritornano a livello stabile, niente deadlock. |

### 9.3 Parità visiva e performance

Verificare il rendering presentato e le interazioni nei replay concordati. Per le prove di danno, revoca e passaggio tra presenter, usare i campioni RGB deterministici previsti dalle fixture. Conservare schermate e log dell'output mostrato tramite QMP, SPICE o un percorso equivalente.

Ispirandosi al damage verifier di SaunaOS, mantenere un full reference render opzionale solo per test: stessa scena, stessi asset, stessi contenuti e timestamp congelati; disabilitare soltanto il percorso parziale. Confrontare risultato e regioni danneggiate. Non costruire un secondo compositor produttivo.

Misurare su profili identici almeno boot-to-desktop, memoria idle e con finestre, byte copiati/mappati, frame time full/partial (mediana e p95), latenza input e costo present, stabilità idle, durata delle attese. Non fissare target numerici arbitrari prima di M0. Concordare i budget di regressione alla baseline e motivare ogni delta; nessuna regressione significativa non spiegata o accettata. Nessun falso claim di 60 FPS, zero-copy, GPU acceleration o memoria ridotta.

### 9.4 Gate finale obbligatorio

- [ ] Build e boot riproducibili; branch/commit e configurazioni registrati.
- [ ] Il WM ordinario e compositor sono effettivamente in Ring 3, con prova di CPL3 e origine dei frame.
- [ ] Un solo WM autorevole e un solo presenter per display/sessione; nessun renderer desktop ordinario nel kernel.
- [ ] Shell, app native ordinarie e temi originali funzionano senza nuove funzionalità o redesign.
- [ ] App Win32 x64 e x86, messaggi, GDI, resize, cross-process e rendering originali senza nuove regressioni note.
- [ ] Percorsi GPU della baseline disponibili e verificati, fallback e revoca funzionanti.
- [ ] Multi-monitor, DPI, cursore, input e sessioni preservati.
- [ ] Login/consenso non indeboliti; mapping, ownership, lifetime, epoch e bounds validati.
- [ ] Crash WM e client gestiti senza kernel panic, deadlock o grant persistenti.
- [ ] Pixel parity/damage, suite upstream e test nuovi superati nelle configurazioni concordate.
- [ ] Rimosso il percorso legacy ordinario e i bridge temporanei; eccezioni privilegiate documentate e isolate.
- [ ] Report finale con risultati osservati, limiti, test falliti/non eseguiti e eventuali deviazioni approvate.

## 10. Organizzazione del codice proposta

Non creare tutte le directory in anticipo. La struttura deve emergere dal seam verificato e dalle convenzioni del repository.

```text
kernel/
  um/um_gui.c             # ABI GUI esistente, broker, ownership/routing
  wm/                     # solo servizi privilegiati ancora necessari
  hal/                    # display/scanout/mode set esistenti
userland/
  programs/...            # nova-wm.exe secondo le convenzioni build esistenti
  ...                     # WM + shell + raster estratti, senza dipendenze kernel
  user32/                 # ABI e comportamento preservati
  gdi32/                  # ABI e comportamento preservati
  dcomp/                  # percorso GPU e lifecycle preservati
shared ABI header         # posizione da scegliere dopo audit delle convenzioni
 tests/selftest/...       # test di regressione integrati nell'harness esistente
 docs/WM_RING3_MIGRATION.md
```

Non importare interamente `tools/compositor_app.cpp` di MicaNT: dipende dalla sua Win32k ABI e da un differente protocollo di superfici. Non importare interamente ToyWM: dipende da ELF, syscall, UCHAN, toolkit e layout specifici di SaunaOS. Riutilizzare eventualmente soltanto algoritmi o contratti generali quando indispensabili, nel rispetto delle licenze.

## 11. Rischi principali e contromisure

| Rischio | Gravità | Mitigazione |
|---|---|---|
| Callback/painter kernel inseparabili | Alta | Audit completo, adattatore di piattaforma, porting per app, bridge temporaneo offscreen. |
| Deadlock syscall ↔ WM ↔ client | Critica | No wait sotto lock condivisi; request/reply con timeout e cancellation; test reentrancy. |
| Doppio stato `GuiWin`/`WND` | Alta | Authority unica dopo ogni cutover; mirror minimo versionato per broker/driver. |
| UAF, stale HWND, mapping revocato durante resize | Critica | Riferimenti, generation/epoch, acquire/release, teardown dopo rundown. |
| Overlay GPU tardivo sovrascrive scena | Critica | Revoca sequenziata, fence e generation; test direct→GDI→direct. |
| Login/consenso perde isolamento | Critica | Grant e input separati, fail closed, autorità privilegiata conservata. |
| Regredire screenshot per DPI, font o alpha | Alta | Stesso algoritmo, stessa pipeline matematica, pixel diff e scene deterministiche. |
| Copie eccessive dopo passaggio Ring 3 | Media/alta | Misurare M0; copy bounded transitoria, mapping sicuro come target quando necessario. |
| Fork diverge da upstream | Alta | Patch piccoli, API pubbliche stabili, CI ereditata, niente cambi estetici nella milestone. |
| Crash WM senza recovery | Alta | Role revocation e rundown kernel; console/restart espliciti e test kill/fault. |

## 12. Governance e istruzioni per l'agente implementatore

- Leggere le convenzioni e i file di istruzioni effettivamente presenti nel checkout; non inventare comandi o path di build.
- Usare una branch dedicata a partire dall'upstream selezionato (es. `migration/wm-ring3`); conservare i test e la storia upstream. Nessun push o modifica remota senza autorizzazione.
- Prima patch: esclusivamente M0, nessun redesign. Produrre inventario dei call site `Wm*`, `Desktop*`, `Gdi*`, `GuiWin.wnd`, `WND.on_*`, `um_read`, lock, input, display e GPU; associare ownership attuale/target e percorso dei test.
- Per ogni fase: definire il comportamento da preservare, scrivere/aggiornare test, implementare il minimo seam, compilare, bootare in QEMU, acquisire screenshot e log, registrare regressioni. Commit selettivi e leggibili.
- Non dichiarare test superati in base al codice del test o all'esistenza di un log marker. Eseguire i test quando l'ambiente lo consente; altrimenti riportare `NOT RUN` e il blocker. Non sostituire una build reale con stub, metriche hardcoded o output simulato.
- Non avanzare una milestone se il relativo gate non è soddisfatto. Se un test richiede una funzionalità mancante, ripristinare la semantica esistente, non eliminare il test o cambiare l'obiettivo.
- Niente ottimizzazioni speculative. Le sole modifiche ammesse sono quelle indispensabili al trasferimento, alla parità o all'isolamento e recupero del processo.

**Formato evidence ledger per patch:**

```text
Phase / commit:
Scope:
Source paths and symbols changed:
Owner before / owner after:
Build command / result:
QEMU profile:
Tests: PASS / FAIL / SKIP / NOT RUN (reason)
Screenshots / pixel diff:
Performance / memory vs baseline:
ABI or security changes:
Known limitations and rollback:
Gate decision: GO / NO-GO
```

## 13. Riferimenti architetturali e licenze

**SaunaOS (MIT)** — commit analizzato [`b7eabc66a0d4f4faa636fda414f6e00d796c3371`](https://github.com/eveningworks/saunaos/tree/b7eabc66a0d4f4faa636fda414f6e00d796c3371). La migrazione del WM in Ring 3 è dichiarata conclusa il 18 agosto 2026, quella del window server il 9 settembre 2026. Usare le lezioni di sequenziamento, shared surfaces, revoca del ruolo, input e test. La vecchia documentazione `wm-ring3-design.md` è storica: la successiva `winserver-ring3-design.md` spiega le interfacce rimosse e la separazione finale.

- [wm-ring3-design.md](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/docs/wm-ring3-design.md)
- [winserver-ring3-design.md](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/docs/winserver-ring3-design.md)
- [wm_render.c](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/userland/apps/system/toywm/wm_render.c), [uapp_surface.c](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/userland/libs/ui/uapp_surface.c)
- [compositor_death_test.py](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/tools/tests/gui/compositor_death_test.py), [glass_test.py](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/tools/tests/gui/glass_test.py)

**MicaNT (MIT)** — commit analizzato [`fb64d3a5e78c9af514d4766a9d06d765b63fef86`](https://github.com/luca-saggese/MicaNT/tree/fb64d3a5e78c9af514d4766a9d06d765b63fef86). Riferimento per separazione Win32k/compositor, surface lease generation-checked e frame acknowledgement, non per imporre la sua ABI a NovaOS. Non assumere che tutta l'architettura DWM/DComp sia già completa.

- [WINDOWING_COMPOSITION_AUDIT.md](https://github.com/luca-saggese/MicaNT/blob/fb64d3a5e78c9af514d4766a9d06d765b63fef86/docs/graphics/WINDOWING_COMPOSITION_AUDIT.md)
- [compositor_surface.h](https://github.com/luca-saggese/MicaNT/blob/fb64d3a5e78c9af514d4766a9d06d765b63fef86/include/micant/shared/compositor_surface.h)
- [composition_protocol.h](https://github.com/luca-saggese/MicaNT/blob/fb64d3a5e78c9af514d4766a9d06d765b63fef86/include/micant/shared/composition_protocol.h)

**NovaOS (Apache 2.0)** — preservare licenza, attribuzioni ed eventuale NOTICE. Qualunque codice MIT realmente riutilizzato mantiene copyright e testo della licenza; font, asset e dipendenze possono avere licenze separate. Questa milestone non richiede il porting di codice di terze parti: le idee architetturali possono essere integrate nel sorgente NovaOS esistente.

## 14. Primo passo operativo

Iniziare da M0. Non creare ancora `nova-wm.exe` come processo vuoto, né una nuova implementazione di `WmComposite`. Ottenere una baseline QEMU riproducibile e un inventario delle dipendenze. Poi introdurre il seam M1, verificando che il desktop originale, ancora in Ring 0, produca gli stessi pixel. Solo dopo passare al processo Ring 3.

**La milestone non serve a rendere NovaOS più bello. Serve a rendere il desktop attuale un componente user-mode, preservando tutto ciò che già funziona.**

---

*Limiti e assunzioni della specificazione:* analisi statica mirata dei sorgenti e dei documenti dei tre repository. Non sono state eseguite build, test QEMU, misure di performance o audit esaustivi di tutti i call site. Nomi del processo, flag, wire format, moduli, test, ordine dei patch e policy di recovery sono decisioni progettuali proposte, da confermare in M0. Le primitive IPC/memory mapping effettivamente disponibili, i profili hardware e il comportamento di startup/riavvio devono essere verificati prima di fissare l'implementazione. Nessun repository è stato modificato.
