# Migrazione del Window Manager in Ring 3

Checkpoint del 30 novembre 2026. Revisione NovaOS di riferimento
`ed7fc701269677ea8d45e93420690d93eac9edb8`, verificata contro
`upstream/HEAD`. Il checkout iniziale era `main`, allineato a
`origin/main`. L'integrazione iniziale è avvenuta su `migration/wm-ring3`.
Il checkout principale `LuceOS`, sul branch locale `main`, è avanzato con
fast-forward fino a `f8ac30a6` ed è la base del lavoro successivo. La
specifica è in `docs/luceos/WM_RING3_MIGRATION.md`.

Il checkout iniziale conteneva modifiche in `tools/kmdf/inc/telemetry/MicrosoftTelemetry.h`
e file locali in `.vscode/`, `docs/luceos/` e `tools/run-nova-qemu-macos.sh`.
Entrambe le grafie di `MicrosoftTelemetry.h` sono versionate, con contenuti
diversi. Sul volume APFS locale insensibile al case, anche un worktree nuovo
mostra questa modifica. Per la build di M0 si usa l'archivio Git estratto su
un volume case-sensitive.

## Definition of Done aggiornata di M7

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
- Shell, tema, compositor e applicazioni hanno confini indipendenti. Il futuro motore MSStyles+ sarà condiviso fra shell e app. Aqua Shell, Global AppMenu, menu bar, Dock di Aqua, Launchpad, Control Center e nuovi temi sono fuori perimetro di M7.
- Il gate esegue una seconda shell contenente soltanto desktop e launcher. La prova avvia la shell minima al posto di Explorer, apre app Win32 ed esercita finestre, input e focus. Termina poi la shell minima e ripristina Explorer nella stessa sessione. Verifica la continuità dei PID del compositor e delle app, il rendering, il file manager indipendente e l'avvio di un'app mentre la shell è assente.

| Test obbligatorio | Esito richiesto |
| --- | --- |
| Terminare Explorer e riavviarlo | Il compositor e le app conservano i rispettivi PID e rimangono operativi. Start, dock e desktop tornano utilizzabili nella stessa sessione senza riavviare il sistema. |
| Terminare Photos, Settings e Notepad, uno per volta | Il desktop e le altre app rimangono utilizzabili. Si revocano solo le risorse del processo terminato. |
| Terminare e riavviare il compositor | Le app mantengono i PID e le finestre. Le superfici vengono preservate o ristabilite correttamente e riprendono a essere presentate. |
| Aprire due applicazioni native | Due PID e address space distinti, con HWND associati ai rispettivi processi e message loop indipendenti. |
| Ispezionare la build del compositor | Il grafo di compilazione e di link esclude i painter e la logica delle app e della shell. |
| Verificare shell e app | Import e comportamento runtime attestano l'uso effettivo delle API Win32 canoniche e della pubblicazione ordinaria delle superfici. |
| Eseguire nuovamente parità e regressione | Rieseguire tutti i test di parità e regressione applicabili, inclusi i percorsi GPU, WoW64, multi-monitor, DPI e secure desktop. Registrare artefatti e risultati nel ledger. |

I commit del compositor monolitico sono nella base `7463b167`. Avvio, rendering e riavvio di quel compositor documentano la fase intermedia. La Definition of Done completa resta aperta sul checkout principale `main`. [Specifica M7](luceos/WM_RING3_MIGRATION.md)

### Ripresa da `d5aec842`

Il codice dei cinque stream risiede nello stesso checkout. Le compilazioni si eseguono sul Mac e QEMU avvia il solo guest NovaOS per i replay.

| Stream | Perimetro ancora aperto |
| --- | --- |
| A | Target di presentazione e finestre che impediscono la pubblicazione delle superfici USER. Verifica del ritiro del renderer ordinario senza perdere il supporto display. |
| B | `dbfa097d` porta il trasporto dei test su Terminal Win32 e ConPTY. L'immagine `nova-m7-b.img` verifica output, stato di uscita, timeout recuperabile, riavvio e programmi di console x64 e WoW64. Restano i comandi diagnostici legacy e le suite complete. |
| C | CI, nightly e release selezionano lo stesso profilo dedicato delle build locali nuove. Il manifest verifica commit, profilo e digest dei file testati e pubblicati. Rimane il gate integrale sul candidato finale. |
| D | Lifetime della registrazione e del payload AppX condiviso tra utenti, installazione e aggiornamento, parità delle app native. |
| E | Confronto individuale degli esiti core, parità con la baseline e replay delle suite sul candidato finale. |

`settings check` verifica le 14 pagine con `WM_PAINT` e GDI32 alle tre dimensioni previste dalla suite. Controlla contenuto dipinto, sidebar, fine dello scroll, URI e ricerca. Su `nova-m7-b.img` con i PE della prova inseriti nel disco dati i replay x64 e WoW64 riportano entrambi 157 controlli superati. Artefatti in `m7-shell-preview-integration/settings-check/run.log`.

- `2141fe42` verifica da Ring 3 un desktop software misto Bochs e VirtIO 2D con trasferimento, flush e screenshot di ciascuna uscita. WDDM Display Only ha cambiato modalità e ripreso la presentazione con Notepad attivo. Entrambi i replay usano `nova-m7-abd.img`. Artefatti in `m7-standalone-terminal-smoke/m7-software-mixed-2d-abd*` e `m7-software-wddm-abd*`.
- `9f46811c` serializza il deployment AppX e traccia gli owner per SID. Il replay su `nova-m7-abd2.img` supera 15 controlli tra due account, compresi upgrade isolato e recupero dei file dopo l'ultimo owner. La prova AppX esistente sulla precedente immagine con il kernel corretto supera 39 controlli. I pacchetti storici con ownership indimostrabile conservano il payload. Artefatti in `m7-appx-user-remove/`.
- `26254e89` acquisisce il PCM della scheda HDA su macOS tramite il backend D-Bus di QEMU e alimenta il microfono virtuale con il tono della suite. Nei replay separati sulla baseline upstream `ed7fc701` e sulla transizione `291ae984` passano `soundtest record`, `capture`, `volume`, `dsound`, `dscapture`, `mme`, `xa2test` x64 e WoW64, `miditest` x64 e WoW64 e `prioritytest x86`. `sleeptest timer` fallisce su entrambe le immagini. `xamlpagetest` passa sulla baseline e nella precedente riprova isolata della transizione, mentre nel replay con audio la transizione perde due notifiche di testo e un controllo di disegno. La prova mirata del tono Godot richiede anche il comando x64 che produce il primo tono. Artefatti con digest, seriale, JUnit e WAV in `m7-shell-preview-integration/m7-e-dbus-{baseline,transition}/`.

Il replay mirato su `nova-m7-abd4.img` passa 9 prove su 10, inclusi `proctest`, console x64 e WoW64, report di crash e Settings. Rimane il difetto XAML delle notifiche e del rendering del testo. Il confronto visivo con `ed7fc701` a 1920×1080 è in `m7-shell-preview-integration/m7-visual-comparison/summary.png`. Mostra differenze nelle icone di Start, nella posizione iniziale delle finestre e nella ricerca di File Explorer. Il checkpoint include la correzione della ricerca. Le suite complete, la parità residua e il ritiro del renderer ordinario restano aperti.

### Bordi delle finestre e aggiornamento della scena

La prova manuale di `ff6c4139` a 1920×1080 mostra il colore chiaro
del client sui bordi laterali e inferiori di File Explorer e Calendar.
Il bordo delle finestre con barra del titolo usa ora la palette della
barra del titolo. Durante trascinamento e ridimensionamento si invalida
l'area occupata dalla finestra e dalla sua ombra prima e dopo lo
spostamento, insieme alle variazioni dell'anteprima di aggancio. Il
compositor controlla il danno ogni 20 ms anziché 50 ms quando non
riceve altri eventi. Il raster a scala uguale evita il ricampionamento
e il broker copia in blocco quando l'area trasferita è contigua.

## Estrazione modulare in corso

- `0f48101f` e `8d334d9b` separano la composizione delle superfici USER dalla riproduzione dei painter transitori e dalle loro strutture. La build predefinita conserva ancora la riproduzione durante il porting.
- `ad256b24` aggiunge Notepad PE x64 e x86. Usa finestre e message loop USER32, disegna con GDI32 e riutilizza modello del documento e geometrie esistenti. L'eseguibile è stato compilato su macOS. Restano la parità visiva e il passaggio dei punti di avvio.
- `c330a348` aggiunge la shell minima con superficie desktop e launcher Win32. Il replay verifica PID, address space, riavvio e sostituzione della shell in `tests/tools/wm_process_isolation.py`. La compilazione del PE e della fixture non sostituisce il gate runtime.
- `a0e76515` legge `HKCU\Software\NovaOS\Desktop\Shell` (`REG_SZ`). Valore assente o non valido seleziona Explorer. Stringa vuota disattiva la shell. Un nome valido identifica un PE GUI di sistema incluso nel pacchetto. Il supervisore riavvia o sostituisce la shell durante la sessione e verifica HWND e ownership nella registrazione USER32.
- `4462b465` e `17e7c517` attivano il percorso condiviso di superfici USER quando tutte le finestre visibili hanno una superficie canonica e la shell ha registrato il desktop, oppure è disattivata. La configurazione nativa `NOVA_WM_SURFACES_ONLY` esclude i sorgenti di painting transitori dal link del compositor. Il profilo predefinito conserva il passaggio transitorio per il vecchio desktop. L'Explorer separato registra al momento una finestra radice nascosta. La UI di Explorer resta da estrarre.
- Notepad x64 ha salvato un documento nel guest NovaOS e la build WoW64 lo ha riaperto nello stesso profilo macOS. Resta la parità visiva. GDI32 oggi usa DejaVu Sans Mono per la richiesta di Cascadia Mono. Artefatti in `m7-standalone-notepad-smoke/`.
- `5ff44f5c` aggiunge il file manager autonomo `fileexplorer.exe`, separato dalla shell selezionata. Il guest macOS ha aperto `C:\Documents` con entrambi i PE x64 e WoW64 e ha composto File Explorer insieme a Notepad. Restano anteprima, icone, interazioni di shell e parità. Artefatti in `m7-standalone-explorer-smoke/`.
- `7f3f5332` esclude dal PE dedicato anche la policy USER e i planner transitori. Entrambe le varianti x64 sono state collegate su macOS. L'immagine di integrazione per la sostituzione della shell è in compilazione.
- `3b60b33b` aggiunge registrazione, negoziazione, riserva e rimozione delle aree AppBar per HWND autorizzati. Mac ha compilato le parti kernel e PE x64/WoW64. I test x64 e WoW64 nel guest hanno confermato riserva, stacking, notifica e rilascio dell'area. Artefatti in `m7-appbar-smoke/` e `m7-appbar-wow64/`.
- `b51a91e4` aggiunge Photos con USER32, GDI32 e GDI+. Il guest macOS ha mostrato un PNG e la terminazione di Photos ha lasciato vivi Notepad e lo stesso PID del compositor. `7e640721` aggiunge Terminal con ConPTY e libvterm. Il guest ha avviato `cmd.exe` nel terminale autonomo, eseguito il comando digitato e verificato il contenuto del file risultante. Artefatti in `m7-standalone-photos-smoke/` e `m7-standalone-terminal-smoke/`.
- `03cb03d4` estrae la pagina Storage di Settings. `b1104608`, `d04bb6cd` e `2dde9e4c` aggiungono anteprime di wallpaper, dock e Start in Explorer con HWND e API Win32 canoniche. Le altre pagine, le funzioni residue della shell e la parità restano aperte. Anteprime compilate e collegate su macOS.
- Il replay sull'immagine macOS `b1104608` ha commutato Explorer (PID 104) a `testshell.exe`, verificato il launcher e l'input di WinHello via screenshot e osservato tre superfici USER nello stesso frame. Dopo la chiusura della shell minima, `fileexplorer.exe` si è avviato con la shell disattivata. Explorer è ripartito con PID 224 mentre WinHello e il compositor PID 100 sono rimasti attivi. Artefatti in `m7-shell-switch-unicode/`.
- `4bdf46c9` estrae il catalogo locale di App Store e l'avvio delle app installate. Aggiornamento del catalogo, installazione, elevazione e aggiornamenti di sistema restano sul percorso transitorio. Il guest ha avviato Notepad da una scheda del catalogo nello stesso desktop con PID distinti (`m7-standalone-appstore-smoke/`).
- La build macOS `4bdf46c9` include le app PE e le anteprime della shell. Gli import dei PE di Explorer, shell minima, Notepad, File Explorer, Photos, Terminal, Settings e App Store superano `tests/tools/wm_pe_boundary.py`. `4b1ea6be` rende disponibile Cascadia Mono in GDI32, usando il font di riferimento del renderer legacy.
- L'isolamento è verificato sulla build macOS `4bdf46c9`. Notepad, Photos e Settings hanno PID distinti. La prova ha scritto valori diversi allo stesso indirizzo virtuale in due processi. Explorer è ripartito da PID 104 a 224. Il compositor è ripartito da PID 108 a 232 e ha pubblicato i frame delle finestre sopravvissute. La terminazione individuale delle app ha preservato shell, compositor e app rimanenti. Il replay inietta l'arresto dalla console diagnostica, mantenendo la protezione contro la terminazione da un processo ordinario. Artefatti in `m7-process-isolation-supervised/`.
- `4ae86864` porta scrollback e selezione con clipboard Win32 nel Terminale PE. `738e6570` estrae Calendar riutilizzando la geometria e il painter del mese, con clock e finestre Win32. `8036e727` estende l'anteprima Aurora di Explorer a più monitor entro i limiti correnti delle superfici USER. Start e dock usano il monitor primario (`e7d689a1`). Questi blocchi sono compilati su macOS e attendono la verifica visiva integrata.
- Il replay della shell minima è passato anche con il PE dedicato. La sostituzione ha preservato il PID del compositor e delle app e ha aperto il file manager a shell disattivata. Artefatti in `m7-surface-only-switch-smoke/`.
- `071eae9f` ripristina aggiornamento del catalogo, risoluzione di percorsi con wildcard e installazione da pacchetto già scaricato in App Store PE. Nel guest macOS sono verificati l'avvio di Notepad da un percorso wildcard, il rifiuto del canale HTTP sia x64 sia WoW64 e il token elevato del setup x64 dopo il consenso UAC. Artefatti in `m7-appstore-installed-package/`.
- `415b6032` scarica i pacchetti in un worker WinHTTP e pubblica il file in Downloads al completamento. Nel guest macOS il replay HTTPS x64 ha verificato redirect, retry dopo HTTP 503 e integrità del payload. WoW64 ha annullato uno scaricamento senza file parziali. Installazione e avvio richiedono una seconda azione. Artefatti in `m7-appstore-get-https/`.
- Sulla nuova immagine di transizione macOS passano 10 test mirati. `windowenumtest`, `appbartest`, `comtest`, `rawtest` e `dcomptest` sono eseguiti sia x64 sia WoW64. L'immagine contiene il broker di enumerazione e le scorciatoie `ShellExecute`. Artefatti in `m7-shell-preview-integration/focused/`.
- `619ff64f` attiva le superfici di Explorer per impostazione predefinita nella build dedicata, conserva un target neutro senza shell e inoltra il lancio ordinario delle app estratte ai rispettivi PE. Explorer, la shell minima e le app passano il controllo degli import canonici. Il replay della shell alternativa avviata direttamente da Start usa il colore del client per confermare input e rendering nel guest.
- Nell'immagine dedicata macOS `149cbfd8` la tastiera di Start avvia il replay. `testshell.exe` sostituisce Explorer, lancia WinHello e ne esercita input e focus. Dopo la chiusura della shell minima, File Explorer apre una finestra nell'intervallo senza shell. Il compositor PID 100 presenta entrambe le finestre e mantiene il PID fino alla ripartenza di Explorer. Artefatti in `m7-shell-preview-integration/native-shell-switch/`.
- Sull'immagine di transizione aggiornata, il replay termina separatamente Explorer e il compositor. Explorer riparte da PID 104 a 224 e il compositor da 108 a 232, con ripubblicazione delle superfici ancora vive. La verifica di address space e le chiusure di Notepad, Photos e Settings sono passate. Artefatti in `m7-shell-preview-integration/process-lifetime/`.
- Il profilo dedicato con `e133e0ce` ha superato il replay a due monitor con DPI misti e secondario a sinistra. Il compositor ha presentato le due finestre Win32 e lo sfondo su entrambi gli output. Artefatti in `m7-shell-preview-integration/native-multimon/`.
- `149cbfd8` espone la scheda Updates di App Store PE attraverso un device Win32. Le prove macOS x64 e WoW64 verificano la lettura dello stato condiviso, Check e l'errore DNS offline nel guest. Lo staging richiede un token elevato e un aggiornamento disponibile. Firma, staging e rollback rimangono nel servizio esistente. Artefatti in `m7-appstore-updates-offline/`.
- Settings PE espone Sistema, Informazioni, Storage, Personalizzazione, Schermo, Rete, Suono, Data e lingua e Stampanti. File Explorer PE rende le anteprime di cartelle, immagini e selezione vuota. I PE sono sviluppati per x64 e WoW64 sul Mac.
- Schermo ora modifica la scala dal PE tramite USER32. Le fixture hanno superato 12 controlli ciascuna su x64 e WoW64. La UI ha applicato 96 → 192 → 96 DPI, con aggiornamento persistente e continuità del PID del compositor. Artefatti in `m7-settings-dpi/`.
- Il profilo dedicato macOS ha qualificato il primo upload VirGL e mostrato il desktop completo a 1920×1080 via SPICE. Sulla stessa connessione, Win+L ha revocato la presentazione Ring 3 prima della schermata protetta. Il probe ha catturato il lock screen e verificato l'assenza di una nuova concessione al compositor durante il blocco. Artefatti in `m7-shell-preview-integration/native-virgl-secure/`.
- L'immagine dedicata macOS `ff9a02d5` ha ripetuto la sostituzione della shell, il lancio di File Explorer a shell assente e il ripristino di Explorer. Un secondo replay ha eseguito un comando dalla directory ricevuta dal Terminale PE e usato Start per aprire Personalizzazione tramite parola chiave e un documento in Notepad. Artefatti in `m7-shell-preview-integration/native-shell-latest/` e `m7-shell-preview-integration/native-apps-latest/`.
- Sullo stesso profilo dedicato, il replay ha confermato HWND visibili, PID e address space distinti, poi ha terminato Explorer da Win32 preservando le app. Il debugger del guest ha fatto scadere il watchdog del compositor. Il broker ha revocato il PID 100, mostrato la schermata di recupero e avviato il PID 232, che ha presentato sei superfici USER. Notepad, Photos e Settings sono stati chiusi separatamente mantenendo gli altri PID. Artefatti in `m7-shell-preview-integration/native-life/`.
- `a3398c08` lascia al compositor la prima presentazione e le successive quando target e superfici USER sono idonei. Setup, recupero e desktop protetti continuano a usare i percorsi privilegiati. Un desktop con finestre ancora prive di superfici USER o con un target non idoneo può ancora usare il percorso di compatibilità.
- `1f4f5f0b` ammette una shell PE ordinaria installata sotto `C:\Programs`. Il replay ha avviato la shell minima da `C:\Programs\Alternative Shell\testshell.exe`, dopo aver scartato una selezione che usciva dalla directory tramite `..`. Input, lancio Win32, finestra senza shell, continuità del compositor e ripristino di Explorer sono passati. Artefatti in `m7-shell-preview-integration/m7-install/`.
- `a705c285` mostra il selettore Alt+Tab con una superficie Win32 di Explorer. Le prove x64 e WoW64 verificano popup, selezione inversa, Esc senza cambio di focus e attivazione al rilascio di Alt. Artefatti in `m7-shell-preview-integration/native-alt-tab/`.
- `2bce8ab9` ripristina tramite ShellExecute le associazioni per documenti, foto, cartelle e pacchetti. Nella build integrata x64 e WoW64 hanno aperto gli HWND previsti e avviato AppX con il percorso quotato nel Terminale elevato. La fixture ha anche verificato il rifiuto di Reset con flag non validi o da token ordinario. Artefatti in `m7-shell-preview-integration/m7-assoc/`.
- `1c412c42` ripristina l'editor IPv4 e DNS di Ethernet. Su x64 e WoW64 il backend ha verificato configurazione statica, DHCP con DNS manuale, ripristino e lettura da IP Helper, inclusi i controlli di sessione e UAC. Artefatti in `m7-settings-ethernet/`.
- Il replay della UI Ethernet ha annullato una prima richiesta UAC, applicato DNS `192.0.2.53` dopo l'elevazione e ripristinato il resolver DHCP `10.0.2.3`. Artefatti in `m7-settings-ethernet/ui-complete/`.
- `e09d3918` delega le nuove console ordinarie al Terminale PE con ConPTY. Il replay x64/WoW64 verifica gli handle del figlio, directory, quoting, ereditarietà esplicita, più di 64 KiB di output e uscita di host e client. Il broker blocca l'elevazione tardiva dei client collegati all'host ordinario (`89e1f95b`). Artefatto in `m7-standalone-terminal-smoke/console-host-guarded-x64-wow64.log`.
- `2e11f2b6` espone Data e lingua. Il replay ha selezionato il tedesco e verificato il valore della lingua nel profilo. Nello stesso guest, Reset ha chiesto l'elevazione, riavviato il sistema, mantenuto un documento e rimosso il payload di prova installato (`0506b531`). Artefatti in `m7-shell-preview-integration/m7-time/`.
- `55485b9a` ripristina la scelta dell'endpoint audio predefinito. Entrambe le architetture hanno verificato il cambio su due dispositivi reali esposti al guest, HDA e USB, attraverso MMDevice. Artefatti in `m7-shell-preview-integration/m7-sound/`.
- `06a8871f` inoltra `ABN_FULLSCREENAPP` all'AppBar del monitor. Due entrate e uscite dallo schermo intero sono passate, inclusi ridimensionamento, cambio di focus e continuità della riserva. Artefatti in `m7-shell-preview-integration/native-fullscreen-dock/`.
- `087b5a70` ripristina `store` nel Terminale PE e nelle altre shell Win32. La prova offline x64/WoW64 ha conservato PID e HWND passando a Updates e aggiornando il catalogo. Ha verificato chiusura e rifiuto di un pacchetto inesistente tramite WinGet. Artefatto in `m7-standalone-terminal-smoke/store-command-probe.log`.
- `525210fd` usa Winspool per Stampanti. Il test x64 ha aggiunto una coda IPP, impostato la coda predefinita e rimosso la coda dopo consenso, con lo stesso compositor. Artefatti in `m7-shell-preview-integration/m7-print/`.
- `2ebf9ec1` apre la richiesta di individuazione rete dal tray in Settings PE. Il replay x64 ha mantenuto il profilo Public con No. Il replay WoW64 ha applicato Private dopo consenso. Entrambi rifiutano GUID diversi da quello della rete attiva e richieste di scrittura senza elevazione. Artefatti in `m7-network-discovery/`.
- Sull'immagine dedicata `2f51436c`, Firewall in x64 e WoW64 ha lasciato invariato il profilo Domain col rifiuto UAC, applicato la modifica a policy e interruttore dopo consenso e ripristinato il valore originale. Wi-Fi ha ripetuto scansione, associazione e disconnessione da Settings con reti WPA2-PSK e WPA2-Enterprise PEAP/MS-CHAPv2. La prova Wi-Fi copre il dispositivo WDI simulato. Bluetooth ha verificato il rendering in assenza di radio e il pairing, input HID e rimozione con btpeer. Artefatti in `m7-shell-preview-integration/native-firewall/`, `m7-standalone-terminal-smoke/wifi-settings-native.log` e `m7-settings-bluetooth/`.
- Sul candidato dedicato `55485b9a`, DirectComposition, AppBar, enumerazione HWND, COM e Raw Input passano tutti in x64 e WoW64. VirGL presenta il desktop completo e Win+L revoca la presentazione Ring 3 anche dopo i cambiamenti al percorso di recupero. Artefatti in `m7-shell-preview-integration/modular-regression-final.log` e `m7-shell-preview-integration/m7-gl/`.
- `1d4c44c8` rende ripetibile il replay GPU diretto sul candidato dedicato. Su `2f51436c` un writer Win32 lanciato da Explorer ha presentato il riquadro magenta direttamente. Dopo F8, un nuovo bitmap ciano è passato al compositor dedicato, che ha ripreso le superfici USER con lo stesso PID e una nuova generazione. Artefatti in `m7-shell-preview-integration/m7-native-handoff-final/`.
- La verifica degli import sull'immagine dedicata comprende 16 PE delle app x64 e WoW64. `nova-wm.exe` passa il controllo del grafo di link e del PE per l'esclusione del replay dei painter transitori. Artefatto in `m7-shell-preview-integration/native-modular-imports.log`.
- La cache macOS è stata recuperata in `LuceOS/build/wm-baseline/`. Il lavoro sorgente prosegue nel checkout `main`. Tutti i blob staged trovati negli indici dei checkout rimossi sono già nella cronologia di `main`. La suite core sull'immagine precedente ha riportato 250/266. Due casi aggiunti dopo la build sono passati sull'immagine di transizione aggiornata. Quattro casi di acquisizione richiedono PulseAudio sul Mac. Gli altri fallimenti riguardano audio, temporizzazione e priorità. Artefatti in `m7-modular-core/main-replay.log`.
- Core sul precedente profilo standard di transizione `291ae984`, 251/266. Quattro prove di acquisizione richiedono PulseAudio e undici hanno fallito durante l'esecuzione o la verifica dei WAV. XAML e priorità WoW64 sono passati nei replay isolati della stessa immagine. Il test dei timer continua a fallire anche isolatamente, come sulla baseline precedente. Start, AppX, UAC, Account, DirectComposition e Raw Input sono passati nella suite completa. Artefatti in `m7-shell-preview-integration/current-core-summary.md`, `xaml-retest.log` e `timing-retest.log`.
- `7750d3bd` e `2dc8afb3` rimuovono la registrazione AppX esatta dell'utente autenticato tramite il suo token. La verifica del guest copre anche il rifiuto di un altro account, una registrazione con percorso forgiato o un link con target estraneo. Il percorso di disinstallazione per utente conserva i file condivisi e i dati applicativi. Il repository di deployment precedente non identifica in modo attendibile tutti i proprietari della copia condivisa. Artefatti in `m7-appx-user-remove/guest-links/`.
- `f1b66ce7` porta App installate, Account e Icone in Settings PE, con geometrie e painter condivisi. Start usa l'attivazione COM dei pacchetti. Su x64 e WoW64 passano avvio dal menu, annullamento della conferma, rimozione per utente e ricerca Settings con più parole. Account verifica creazione, modifica ruolo, rimozione e cambio della password propria. I probe x64 e WoW64 proteggono l'ultimo amministratore e rifiutano percorsi e immagini invalidi. La revisione con correzione ABI ha confermato selezione e ripristino della foto senza elevazione. Artefatti in `m7-shell-preview-integration/m7-int64.log`, `m7-int32.log` e `m7-standalone-terminal-smoke/accounts-{native-full,photo-ui}.log`.
- La stessa estrazione ha verificato importazione PNG, set Built-in e aggiornamento del Dock con Explorer già attivo. File Explorer PE x64 mostra icone EXE, ICO e PNG e il set selezionato per cartelle e documenti. App Store e Photos reagiscono al cambio di set sia in x64 sia in WoW64. Artefatti in `m7-shell-preview-integration/native-icon-packs/`, `native-file-icons/` e `m7-stock-app-icons/`.
- `f321ff82` completa il cambio account dal menu Start. Il replay ha rifiutato la password errata, autenticato il secondo account, ristabilito la prima sessione e confermato la sopravvivenza del processo di prova. Dopo il logout ha rimosso anche il profilo realmente creato. Il test riporta 17 controlli passati. Artefatto in `m7-shell-preview-integration/m7-switch/`.
- Sul candidato integrato sono passati di nuovo isolamento dei processi, riavvio del compositor con le superfici superstiti, sostituzione di Explorer con una shell installata e avvio del file manager a shell assente. La verifica del PE esclude i painter dal compositor e controlla gli import Win32 di 16 eseguibili. VirGL ha ripetuto l'handoff diretto e il ritorno alle superfici USER con lo stesso PID. Artefatti in `m7-shell-preview-integration/m7-life3/`, `m7-shell4/`, `m7-gpu4/` e `native-candidate-imports.log`.
- Le nuove build standard selezionano il compositor dedicato con superfici USER. La build macOS con entrambe le opzioni azzerate nel cache ha scelto automaticamente il profilo dedicato. Questa immagine ha superato boot VirGL e Win+L su SPICE e tutte le dieci prove di AppBar, enumerazione HWND, COM, DirectComposition e Raw Input in x64 e WoW64. Artefatti in `m7-shell-preview-integration/native-default-options.log`, `m7-default-lock.log` e `native-default-regressions.log`.
- Setup, ripristino e desktop protetto conservano i percorsi privilegiati. Il renderer di compatibilità può ancora servire target non idonei e finestre prive di superfici USER. Restano aperti il ritiro di quel percorso dal desktop ordinario, la parità residua del deployment AppX e la copertura regressiva completa del profilo dedicato. Build e pubblicazione CI conservano il profilo di transizione per l'harness esistente, che usa il protocollo della console legacy.

## Milestone e dipendenze

| Fase | Stato | Dipendenza o criterio di uscita |
| --- | --- | --- |
| M0 | Baseline macOS registrata | Build esatta, boot e screenshot riprodotti. Il report conserva i fallimenti core e i limiti dei profili grafica e audio |
| M1 | Renderer comune integrato | Parità QMP rilevata nelle quattro scene di riferimento. Restano le verifiche del profilo a più monitor e il confronto con la suite completa |
| M2 | Gate del grant superato | PE in Ring 3, grant dedicato e scrittura autorizzata verificati in QEMU. Il desktop di default usa ancora il WM legacy |
| M3 | Gate software superato nel profilo VGA a un monitor | Scene Win32 x64/x86 sovrapposte, spostate e ridimensionate a 1×/2×. Aggiornamento parziale a 2× con ACK e parità QMP |
| M4 | Shell e app native ordinarie renderizzate dal processo WM | Restano casi limite che richiamano il compositor di compatibilità e UI di setup/recovery delimitate |
| M5 | Policy ordinarie di geometria, attivazione e focus delegate per Win32 x64/x86 e finestre native ammesse | Restano lifecycle, relazioni speciali e altri stati di input mantenuti dal broker del kernel |
| M6 | VGA, VirtIO 2D, avvio VirGL e handoff da GPU diretta al compositor dedicato verificati | Restano le configurazioni di uscita che richiedono il percorso di compatibilità e la parità funzionale residua |
| M7 | Profilo dedicato shell-agnostic selezionato dalle build standard nuove. Verificati sostituzione della shell, avvio senza shell e riavvio del compositor con client vivi | Restano ritiro del renderer ordinario di compatibilità, parità residua del deployment AppX e regressione completa sul profilo dedicato |
| M9 | In corso: branch `performance/wm-ring3`; contatori M9.0, quick wins DIB/HTHEME M9.1, scratch copy M9.2 e wake coalescente scene M9.6 implementati | Baseline prestazionale e verifica idle/QEMU ancora mancanti. Shared surfaces restano bloccate da ownership backing, protezione RO effettiva e semantica uniforme delle callback di release; nessun gate M9 è dichiarato completo. Dettagli: [`WM_RING3_PERFORMANCE.md`](luceos/WM_RING3_PERFORMANCE.md) |

## Inventario e ownership

I numeri di riga si riferiscono alla revisione di riferimento. I gruppi
indicano l'ownership dei componenti per l'integrazione delle patch.

| Area | Call site e ownership attuale | Confine previsto |
| --- | --- | --- |
| Raster e compositor | `kernel/wm/wm.c:973–1153` ordina e disegna finestre, backdrop, shell e cursore. `WmComposite` è chiamato in `kernel/wm/desktop.c:2248,2423,2439`. `kernel/gdi/gdi.c:469–535` scala, copia e presenta | Raster e damage nel WM. HAL, modeset, scanout, flip e arbiter GPU nel kernel. Conservare conversioni, arrotondamenti e la regione sporca della pagina precedente |
| Stato delle finestre | `kernel/wm/wm.h` espone `WND`, stato, callback e puntatore `user`. `kernel/um/um_gui.c` conserva `GuiWin.wnd`. `userland/user32` possiede albero, controlli e menu locali del client | Stato visivo autorevole nel WM. Identità, accessi, code e teardown nel broker. Semantica USER32 locale al client |
| Bitmap client | `gui_paint`, `gui_grow_bitmap`, `sys_gui_create`, `xblit`, `present_damage` e i controlli `CTL_SET_BACK` e `CTL_SET_SCALE` in `kernel/um/um_gui.c`. `um_read` accede al VA del produttore | Conservare la GUI ABI x64/x86. Grant limitato al backing e alla generazione, con rilascio riferito al backing originario anche dopo resize |
| Shell e app | `shell_background` e `shell_overlay` in `kernel/wm/desktop.c:1437–1463`. `kernel/apps` usa `WND.on_*`, `RamNode`, clipboard, file, RTC, registro e servizi. `kernel/wm/wallpaper.c` decodifica in background | UI e raster in Ring 3. File, registro e lancio tramite API disponibili. Conservare output seriale e `[TERM-DONE]` del Terminal per l'harness |
| Presentazione GPU | `kernel/um/um_gpu.c`, `overlay_alone`, `shown_thread`, `UmGuiGpuPresent/Stop/Start` e hook Display in `kernel/um/um_gui.c:2769–2990`. `shown_thread` aspetta la fence prima del desktop lock | Eligibility dalla stessa scena che decide occlusioni. Kernel valida risorsa, fence, modalità e grant dopo le attese. Conservare ripristino GDI e ordine cursore/flip |
| Input e sessione | `DesktopRun` raccoglie eventi, gestisce hotkey, login e consenso, e richiama `UmPoll`. `kernel/wm/logon.c`, `consent.c` e `desktop.c:2381–2400` gestiscono schermi e tasti protetti | Kernel conserva acquisizione e filtro privilegiato, incluse transizioni, rilascio dei tasti e sessione attiva. Il WM riceve input della sessione ordinaria autorizzata |
| Trasporto e lifetime | `kernel/um/um_thread.c` offre wait, event, NT section e mapping. `um_exit_thread` segnala la chiusura, `UmPoll` distrugge finestre e poi libera le view. `UmSpawnService` è un precedente di boot PE | Identità di lancio e revoca all'uscita, prima del rilascio dei mapping. Verificare che i grant read-only restino tali attraverso le operazioni di protezione e remap |
| Lock | `kernel/ke/smp.h` documenta desktop → FS → file → processo. `DesktopLock` acquisisce desktop e FS. Il loop rilascia il BKL per comporre, mentre alcuni painter lo riacquisiscono | Validare e accodare, rilasciare i lock coinvolti, attendere con timeout e rivalidare prima del commit |

Per ripetere l'inventario, usare `rg -n '\b(Wm[A-Z]\w*|Desktop[A-Z]\w*|Gdi[A-Z]\w*)\(' kernel`
e integrare le occorrenze di `GuiWin`, `on_paint`, `um_read`,
`WmComposite`, `DisplaySetDamageHook` e `DisplaySetFlipHook`. I chiamanti
esterni principali includono `kernel/apps`, `kernel/fs/{drives,reset}.c`,
`kernel/ke/{main,sleep,scheduler}.c` e `kernel/nt/dxgkrnl.c`.

### Decisioni

- Il primo confine di M1 è tra rasterizzazione GDI e i servizi HAL. Il test
  deve usare le medesime formule, asset, modalità e ordine di presentazione,
  includendo clipping, blur, cursore e damage della pagina precedente.
- Per M2 esaminare il trasporto esistente prima di introdurre un'ABI privata.
  `shmtest`, `chrometest` e `waitmigrationtest` coprono primitive
  sottostanti. I grant del WM avranno test dedicati.
- Il verifier di SaunaOS confronta un redraw parziale con un full redraw
  della stessa scena. Le referenze devono seguire l'oggetto mappato anche
  se lo slot viene sostituito. La scanout lease fullscreen di SaunaOS
  ha un modello diverso dall'overlay NovaOS.
  [Design WM SaunaOS](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/docs/wm-ring3-design.md)
  [Design window server SaunaOS](https://github.com/eveningworks/saunaos/blob/b7eabc66a0d4f4faa636fda414f6e00d796c3371/docs/winserver-ring3-design.md)
- In MicaNT la lease copre l'intero frame fino alla presentazione. L'ack
  NovaOS dovrà descrivere il risultato garantito dal backend.
  [Audit MicaNT](https://github.com/luca-saggese/MicaNT/blob/fb64d3a5e78c9af514d4766a9d06d765b63fef86/docs/graphics/WINDOWING_COMPOSITION_AUDIT.md)
  [Compositor MicaNT](https://github.com/luca-saggese/MicaNT/blob/fb64d3a5e78c9af514d4766a9d06d765b63fef86/tools/dwm_app.cpp)

## Evidenze M0

La cache di build e le evidenze sono state recuperate dal Cestino in
`LuceOS/build/wm-baseline/`. Il mirror case-sensitive e gli strumenti
macOS si trovano sotto `build/`. Il codice versionato e il ledger sono
nel checkout principale su `main`.

### Build e suite host

| Verifica | Risultato osservato |
| --- | --- |
| Asset e decodifica PNG | `python3 tests/tools/test_boot_files.py -v`: 5 PASS |
| Controlli CI senza build | PASS per conflitti, import driver, manifest/WinMD, catalogo self-test e regioni generate |
| `python3 -m unittest discover -s tests/tools` con strumenti macOS di sistema | 100 test, 1 failure, 11 errori, 1 skip. Tra i problemi figurano dipendenze GNU di `create-disk.sh`, Bash 3 senza `mapfile` e macro degli header Darwin nei test C host |
| Build Debug, sorgente della baseline su APFS case-sensitive, macOS arm64, CMake 4.4.4, LLVM 23.1.5, MinGW-w64 14 con GCC 16.2.0 | Configurazione e bootloader PASS. Build kernel FAIL nel PCH di `Windows.UI.Xaml` per dichiarazioni in conflitto con gli header MinGW. Log in `clean-src-volume/src/build/kernel_build-prefix/src/kernel_build-stamp/kernel_build-build-err.log` |
| Tentativo Linux precedente alla correzione del perimetro | Interrotto durante la preparazione della VM. Nessuna immagine Linux prodotta |

### Smoke su immagine preesistente

Il file già presente `build/nova.img` nel checkout iniziale è stato
copiato e aperto in modalità snapshot. SHA-256
`cecb22bd2e175d62cd7caae216deddbb60a6606e03fc404eff1bf478db63da53`.
La copia è evidenza esplorativa finché la build dalla revisione esatta
non produce un'immagine verificata.

- Homebrew QEMU 11.1.3, q35, TCG, CPU `qemu64` con RDTSCP, SSSE3,
  SSE4.1/4.2, POPCNT, XSAVE/XSAVEOPT, AVX e F16C. 2 vCPU, 2048 MiB,
  EDK II, VGA standard, nessuna NIC e disco dati FAT creato per il test.
- Boot fino a `Entering kernel main loop`, desktop Aurora catturato via
  QMP (`preexisting-desktop.png`), Terminal nativo aperto con Start e
  output seriale osservato. Il guest riporta 2560×1600, scala 2× e double buffering.
- Terminal aperto, `mem`: 1702 MiB fisici visibili al guest, 543 MiB
  utilizzati, 1159 MiB liberi. Drive C: 907 file per 711 MiB. Le due
  misure provengono da contatori distinti.
- `profile on 0 200` con apertura e chiusura di Start: 2 frame,
  1 full redraw, 292 ms totali di disegno e massimo di 259 ms. Campione
  singolo esplorativo, insufficiente per p95 o budget di regressione.
- Smoke core con stock `selftest.py`: PASS per `guitest`, `inputtest`,
  `dpitest`, `wndthreads x64`, `dcomptest x64`, `dcomptest x86` e
  `accounttest`. Esecuzione interrotta durante `uactest` al cambio di
  perimetro. Log e screenshot in `preexisting-core/`.
- Smoke GPU via wrapper di UTM, precedente alla correzione del
  perimetro: `gltest present` x64 ha riportato 5 pass, direct
  355/355 da solo, 0/166 occluso e 188/188 di nuovo esposto. I quattro
  colori attesi sono stati verificati sullo screendump QMP. La prova
  separata di OpenGL ha riportato GL 2.1 e 1 failure sul requisito
  GL ≥ 3.0. Le altre prove UTM sono state interrotte; nessun esito
  attribuito al percorso Vulkan.

### Compilazione macOS richiesta

La build è terminata con codice 0. Configurazione Debug con CMake 4.4.4
e Ninja, sorgenti e header su APFS case-sensitive, compilazione su macOS
arm64 con Clang/LLVM/LLD 18.1.8, NASM 3.02 e MinGW-w64 11.0.1. Il
bootloader usa il GCC MinGW Homebrew. La differenza tra `Pathcch.h` e
`pathcch.h` richiede che anche gli header MinGW risiedano sul volume
case-sensitive. Gli header sono stati
estratti da pacchetti di dati su macOS. In precedenza Clang 23 ha
incontrato anche incompatibilità con la costante COLR di XAML e
con le dichiarazioni delle intrinseche CR8 in KMDF.

La ricetta locale è `native-toolchain/build-macos.sh`. L'adattatore di Clang
rimuove `-arch arm64` aggiunto da CMake quando il target richiesto è
x86-64 ELF. Per il link ELF il driver Clang 23 seleziona `ld.lld` 18.
L'adattatore di `llvm-rc` prepone `--` all'input per preservare i percorsi
macOS assoluti. La patch `native-toolchain/local-build.patch` è applicata
soltanto alla copia estratta. Seleziona l'archiviatore LLVM in formato
GNU per gli oggetti ELF, usa gli stessi header MinGW nel WDF e permette di
incorporare il payload MS-DOS esistente con la sua licenza senza eseguire
DOSBox. Il payload proviene dalle risorse incorporate in `build/kernel.elf`
nel checkout iniziale. SHA-256 di `MSDOS.IMG`
`117b2210865bc0cd43d448dc2d11b72714403f37fb631705cabe609c1576b6a1`.
I download di Firefox e Mesa hanno superato le verifiche SHA upstream.

La build ha prodotto 869 file di userland e completato il link kernel
con la verifica della tabella simboli. Gli artefatti copiati in
`build/wm-baseline/macos/` sono `nova.img` (640 MiB), `kernel.elf` e
`bootx64.efi`. I due file nell'immagine FAT32 corrispondono byte per byte
agli output standalone. `SHA256SUMS` è stato verificato. I log finali sono
`macos-build.log` e `macos-kernel-final.log`. Nessuna VM è stata avviata
per questa compilazione. Le prove successive usano QEMU su macOS
per NovaOS x86, con dischi dati di prova.

### Boot della build macOS

Homebrew QEMU 11.1.3, q35/TCG, due vCPU, 2048 MiB, VGA 1920×1080,
Aurora a scala 1×, RTC virtuale a partire dal 30 novembre 2026 alle
10:00 e disco FAT di prova. In `scenes/`, il seriale registra un boot
al desktop in 108,43 s. Il Terminal aperto riporta 1698 MiB di RAM
disponibile al guest, 520 MiB occupati e 1178 MiB liberi. Una misura
di profilazione durante apertura/chiusura di Start registra 3 frame
(2 full redraw) e 150 ms di disegno totali, massimo 95 ms. Il test non
stima p95 e il Mac eseguiva altre prove QEMU in parallelo.

Screenshot QMP di desktop, Explorer, Start sopra Explorer, Explorer
dopo la chiusura di Start. Explorer prima e dopo è pixel-esatto
nella singola esecuzione. `capture-scenes.py` usa il normale harness
`novarun`. Il comparatore ammette soltanto le due regioni dei glifi
dell'orologio circoscritte nel profilo 1920×1080, coordinate
`(26,63)-(150,86)` e `(1823,1023)-(1897,1037)`.

La suite core ha prodotto 252 PASS e 5 FAIL sul commit di riferimento.
I cinque esiti riguardano volume audio, timing di sleep, MIDI x64/x86
e rilascio della memoria del RAM disk. Il riepilogo automatico si è
interrotto nel controllo audio finale perché l'header RIFF della
registrazione aveva le lunghezze a zero. Il file originale e il log
sono conservati. L'analisi WAV con le due lunghezze ripristinate
nella sola copia è in `core/wav-finalized-postprocess.log`. Il
profilo macOS non espone PulseAudio per i test microfono. Hotplug VirtIO 2D ha superato 1 test su 1.
Il profilo GPU, QEMU del bundle UTM con il guest NovaOS x86, ha
superato 11 dei 23 test selezionati. Sono passati monitor multipli,
llvmpipe x64/x86 (inclusi i colori), presentazione diretta OpenGL
x64/x86 e ritorno al fallback con occlusione. I quattro campioni RGB
delle finestre nel percorso diretto sono esatti. I test virgl generali
falliscono il requisito GL ≥ 3.0 su questo backend GL 2.1. Venus
rifiuta l'allocazione del primo blob host 3D sulla baseline e lo fa
anche dopo aver caricato le librerie Vulkan del bundle. Le prove
DXVK/DComp hardware falliscono di conseguenza. Nel profilo software
separato, `d3dtest` x64/x86 riporta 17 pass e 0 fallimenti interni
con llvmpipe. Il verdict upstream di quei due casi richiede Venus.
Passano inoltre i quattro casi D3D9 e shared texture via DXVK software.
I report sono in `core/`, `monitors/` e `gpu/`.

## Checkpoint M1

| Commit o task | Area responsabile | Build e test |
| --- | --- | --- |
| `c8ea50da` | Risorse raster, allocator per PNG e ICO | Build kernel e immagine macOS PASS. 5 test di decodifica e asset PASS. PNG compilato come COFF x64. Quattro scene QMP identiche salvo le cifre dell'orologio |
| `b199e783` | Scanout, copia 1× e media 2× dei pixel | Build incrementale macOS da baseline PASS. Test host di copia parziale e ASan/UBSan PASS. Quattro scene QMP identiche salvo le cifre dell'orologio |
| `8933cdf8` | Cornici, decorazioni e geometria comune al hit test | Build macOS, COFF x64 e quattro scene QMP PASS |
| `fd7b47e9` | Servizi di painting, timer e snapshot file | Build macOS e quattro scene QMP PASS |
| `dcca0476` | Raster GDI, target RAM e adattatore HAL | Build macOS, COFF x64, host e ASan/UBSan PASS. Il confronto host produce 208.954.025 byte identici con origine negativa, DPI misti, redraw parziale, cache e cursore. Quattro scene QMP PASS |
| `f0e8d155` | Sequenza delle operazioni di composizione | Build incrementale macOS, COFF x64 e quattro scene QMP PASS |
| `9e537412` | Painter del bitmap Win32 | Stessi ritagli, righe, stride, offset di embedding e scala dell'originale. Test host, ASan/UBSan e build macOS PASS. In QEMU passano i sei casi GUI, DPI, DComp x64/x86 e thread delle finestre x64/x86 |

I nove self-test core mirati del raster integrato sono passati,
inclusi GUI, input, DPI, thread delle finestre x64, DComp x64,
account, UAC e Settings. Passano anche thread delle finestre e DComp
x86. I confronti pixel M1 misurano le build Ring 0.

## Checkpoint M2

| Commit | Funzione | Evidenza |
| --- | --- | --- |
| `f067e09e` | Avvio di `nova-wm.exe` dal kernel e controllo privato `NtNovaWmCtl` | `m2-role/run.log`. Registrazione Ring 3, handshake in epoch 1, accesso negato alla stessa immagine avviata dal Terminale. Il nuovo PID registra epoch 2 dopo la terminazione forzata |
| `1d72a83b` | Grant di staging software da 32×32 pixel | `m2-display/run.log`. QMP verifica tutti i pixel RGBW a 2× e a 1× dopo il modeset, sequenza obsoleta e metadati invalidi rifiutati, revoca al cambio modalità, al crash e alla schermata di blocco |
| `cbcc4caa` | Rasterizzazione del pattern nel PE con il renderer condiviso | `pe-raster/run.log`. Ripetuti gli stessi confronti e i controlli di revoca con la build macOS del PE |
| `95beac88`, `af2a5702` | Snapshot limitato dei bitmap client per M3 | Trasporto con generazione, sessione, stride e ritaglio verificati. Build macOS PASS. `m2-surfaces-replay/run.log` riporta quattro pixel COLORREF esatti di WinHello, richiesta ordinaria negata, generazione e slice invalidi rifiutati e revoca dopo la chiusura |

In M2 il grant è riservato alla configurazione
`NOVA_WM_DISPLAY_TEST=ON`. Il kernel conserva scanout, modeset
e revoca. L'unico mapping di prova contiene il pattern del peer.

## Checkpoint M3

`1bc34855` introduce la composizione della scena in `nova-wm.exe`
con `NOVA_WM_SCENE_TEST=ON`. Il peer ripristina lo sfondo salvato
prima delle finestre e rasterizza in ordine di pila cornici, icone e
bitmap. Il kernel verifica la sessione, il processo, le generazioni
della scena e della modalità, l'intervallo di danno e la sequenza
prima di copiare il risultato in scanout. La copia prende in carico
soltanto le righe danneggiate. Il kernel conserva l'autorità sulle
finestre, la shell, la composizione del cursore e i driver display.
L'apertura del Terminale nativo ha restituito il display al WM
legacy. Alla chiusura il peer ha acquisito un nuovo grant.

`5a6c3f0f` aggiunge il replay con QEMU e il confronto RGB. Usa due
PE Win32 indipendenti, uno x64 e uno WoW64 x86, e lo stesso harness
NovaOS per le due immagini. Il log esige un ACK per una scena di
entrambe le finestre e per il repaint parziale. Risultati osservati:

| Profilo | Scene | Risultato |
| --- | --- | --- |
| 1920×1080, 1× | Sovrapposizione, spostamento, ridimensionamento | 0 differenze fuori dalle due aree degli orologi. Confronto con baseline originale e build legacy dello stesso codice. Log in `m3-scene-replay/` |
| 2560×1600, 2× | Stesse tre scene e aggiornamento di un rettangolo da 32×24 pixel logici | 0 differenze fuori dalle due aree degli orologi. ACK parziale confermato. I pixel fuori da rettangolo e orologi sono identici al frame precedente. Log in `m3-scene-repaint-2x/` |

Le regioni mascherate sono i glifi dell'orologio di Aurora e del
tray. A 2× sono `(57,130)-(275,166)` e `(2383,1490)-(2503,1510)`.
Il formato ABI è privato. Il preset normale continua a usare il WM
legacy. Il profilo sperimentale copre una VGA software a un monitor
con finestre Win32 supportate. Popup, finestre native ancora da
portare e percorso GPU diretto continuano a usare il renderer
legacy.

`6e7fcc90` rende ripetibile il test di recupero. QEMU ha verificato
il passaggio al Terminale nativo e la ripresa in Ring 3, il cambio a
1024×768 con page flipping, il riavvio del peer con nuovo PID ed
epoch dopo `taskkill`, la revoca alla comparsa del consenso e al
blocco di sessione. Le catture verificano i colori del client dopo
la ripresa e i pixel attesi nelle schermate protette. Riproduzione
con `python3 tests/tools/wm_recovery.py RING3.img build/wm-recovery`.
Log del replay eseguito in `build/m3-recovery/run-v3.log` nella
worktree `LuceOS-wm-ring3-scene-test`.

## Avanzamento M4 e M5

- `89deb3c8` e `4e434e2c` separano i painter di Calendar e Notepad.
  I confronti host a 1× e 2× danno 36 frame Calendar e 40 frame Notepad
  pixel-esatti.
- `5b2cb186`, `54c76866` e `ba1b8429` separano dock, tray, menu
  contestuale, ricerca di Start e tile di Start Home. I replay host
  hanno verificato rispettivamente 72, 72 e 128 frame, incluse le
  aree interattive e l'ordine delle callback.
- `4b287fb6` e `434d13ff` spostano il painting di Calendar nel PE
  usando uno snapshot senza puntatori. QEMU ha confermato due ACK
  per il calendario aperto a novembre e dopo il passaggio a
  dicembre. Le catture sono esatte fuori dai tre campi di ora
  (`m4-calendar-replay/`). Il renderer ha superato anche 32
  confronti host con ritagli, scale e formati colore diversi.
- `bdc77d99` e `afeeed44` spostano rete, orologio e tooltip del
  tray nei fotogrammi completi quando il tray e le altre parti della
  shell possono essere disegnati in ordine indipendente. Il broker
  rivalida lo snapshot prima di omettere il tray kernel in quel
  frame. QEMU ha confermato l'ACK del tray e il replay a 1× con
  sovrapposizione, spostamento, resize e repaint parziale. Tutti e
  quattro i frame sono esatti fuori dalle due aree degli orologi
  (`m4-tray-replay/`).
- `45e5638a` e `a6c8dc8d` trasferiscono le righe visibili di
  Notepad in un pacchetto limitato a 64 KiB e legato alla
  generazione. Il primo confronto QMP ha rilevato 128 pixel
  discordanti nelle icone. `b82a3e6c` ripristina i due tratti
  mancanti. Il replay corretto verifica ACK e parità RGB per
  documento vuoto, testo su due righe e selezione, fuori dagli
  orologi (`m4-notepad-corrected/`). I test host coprono anche
  scroll, stato del caret, ritagli, DPI e pacchetti invalidi.
- `959a1bd9`, `18af6755` e `b9854b2f` aggiungono snapshot
  Alt+Tab, icone risolte e dock completo. Gli asset ARGB conservano
  il campionamento e l'alpha del painter GDI. Il peer ha inviato
  l'ACK del dock completo. Le quattro scene del replay a 1×
  coincidono fuori dagli orologi (`m4-dock-replay/`).
- `20b2e023` disegna la ricerca di Start e il footer a iniziali
  nel peer, con verifica degli asset e della scena prima dell'ACK.
  QEMU ha confermato l'apertura di Notepad dal risultato selezionato.
  Ricerca e finestra aperta coincidono fuori dagli orologi
  (`m4-start-search-replay/`). `23a08c91` e `269c5078` aggiungono
  la foto dell'account corrente, con copia limitata e rivalida
  alla presentazione. A 1× la foto Sunset configurata tramite
  un programma con manifest UAC coincide in Start Home e nella
  ricerca, con le sole maschere degli orologi
  (`m4-start-portrait-reference-ready/`, `m4-start-portrait-replay/`).
  Il replay ripetibile è `wm_shell.py capture start-portrait` (`55105004`).
- `2c041a45` e `023a6eda` spostano il viewport del Terminale nel
  peer mediante un pacchetto fino a 256 KiB. L'input e la shell
  rimangono nell'adattatore. Il replay QEMU riporta ACK prima e
  dopo `echo`, `[TERM-DONE]` invariato e due immagini esatte
  fuori dagli orologi (`m4-terminal-replay/`). I 48 confronti
  host verificano anche selezione, libvterm, scala e clipping.
- `f8c9da85` compone Alt+Tab insieme al dock che lo precede.
  QEMU ha confermato l'ACK e il focus restituito alla finestra
  selezionata. Le due immagini coincidono fuori dagli orologi
  (`m4-switcher-replay/`, `m4-switcher-reference-exact/`).
- `3dbcda73` disegna Start Home con tile, programmi, elementi
  recenti e footer ordinario. Il test apre Start, passa sul
  riquadro di Notepad e lo apre con un clic. Le tre catture
  sono esatte fuori dagli orologi (`m4-start-home-replay/`,
  `m4-start-home-reference/`). Il test ripetibile per Start e
  Alt+Tab è `tests/tools/wm_shell.py` (`c1c92c8f`).
- `dd61243d`, `206b9a91` e `562c3c53` spostano la vista
  Dettagli di Esplora file con viewport e asset limitati.
  Una verifica infruttuosa ha rilevato che il tentativo di
  catturare Alt+Tab azzerava la validazione di Esplora file.
  Il replay corretto conferma che l'anteprima Aurora a
  dimensione predefinita resta nativa. Dopo il resize di
  System32 a 888×560, il peer completa il frame e riceve
  l'ACK. Quattro catture con rotella, End e Home coincidono
  fuori dagli orologi (`m4-explorer-corrected/`).
- `ab3ef1ca`, `32a49abf`, `e918e30c` e `63ce69c4`
  condividono il raster di Impostazioni > Sistema. QEMU
  conferma l'ACK iniziale, il percorso nativo per Schermo
  e il ritorno al peer per Sistema. Le tre catture rispettano
  la parità fuori dagli orologi e dai soli valori dinamici
  della RAM in uso e del tempo di attività
  (`m4-settings-replay/`).
- `e3107d0b` fino a `35bd6fd8` spostano la composizione
  dello sfondo ordinario e delle icone della scrivania nel
  PE. Il broker lega texture, icone e layout dei monitor
  alla revisione indipendente dello sfondo. L'adattatore
  conserva i click target e i percorsi. Il replay QEMU
  ha verificato i quattro temi e il ritorno ad Aurora
  tramite l'azione del menu. Tutte e cinque le catture
  coincidono fuori dagli orologi (`m4-backdrop-replay/`).
  Gli sfondi con trasparenza conservano la composizione
  nativa perché campionano il framebuffer precedente.
- `4afaead9` e `0102331f` spostano i menu contestuali
  ordinari nel PE insieme al dock sottostante. Il menu
  aperto, l'hover e il tema scelto dal menu coincidono
  fuori dagli orologi (`m4-context-menu-replay/`).
- `93e7cfe0`, `026aac8a` e `c0a9fa28` migrano
  Foto con asset privati fino a 16 MiB per viewport.
  `Sunset.png` e il ritorno alla galleria producono
  gli stessi pixel nel client a 1× e 2×. Nell'intero
  schermo solo i campi dinamici degli orologi variano
  durante la vista del file a 2×
  (`photos/runtime.md`, `20f4b6a4`).
- `77a7d6a9` e `6a944fdf` portano Questo PC senza
  selezione. Il replay mostra due dischi, verifica l'ACK
  dopo il clic nell'area vuota e il percorso nativo
  quando C: viene selezionato. Il disco FAT di prova in
  sola lettura conserva gli stessi valori e gli stessi
  pixel. Il confronto maschera solo il valore dinamico
  della RAM libera di C: e gli orologi (`c984ed58`).
- `005d1ad7` e `a74e3ad0` estraggono le decisioni di geometria,
  stack, focus di sessione e routing modale. Oltre 51.000 casi di
  geometria e 99.000 scelte di stack corrispondono alle formule e
  ai selettori precedenti.
- `aaabdafa` delega il clic sul pulsante Massimizza/Ripristina
  delle finestre Win32 ordinarie al peer. QEMU ha verificato due
  decisioni distinte, la modifica visiva delle dimensioni e il
  ripristino pixel-esatto della scena, fuori dagli orologi. Il
  kernel valida sessione, epoch, geometria precedente e token.
  Il fallback usa la stessa transazione e il test host verifica
  scadenza, invalidazione e replay. Il test nel guest del
  particolare fallback per sospensione del thread non è concluso.
- `8b800ad9` riusa la stessa transazione per campioni di drag e
  ridimensionamento dalla cornice. QEMU ha attestato decisioni
  distinte e coordinate con pixel corretti (`m5-motion-replay/`).
- `25a4bef7` e `023a6eda` delegano il successore del focus al
  clic su Minimizza. Il peer sceglie da uno snapshot dello stack.
  QEMU ha osservato la minimizzazione della finestra 3, l'attivazione
  della 2 e la consegna del tasto F9 alla finestra 2
  (`m5-focus-replay/`). Le altre mutazioni Win32, il routing
  generale e lo stato persistente del WM restano in Ring 0.

- `b0cad9b4` e `978eabbb` delegano i piazzamenti x64 idonei
  di `SetWindowPos` tramite il broker privato. Il chiamante
  riprende dopo il commit e senza attendere con lock del
  desktop o del filesystem. Il replay conferma che la
  transazione peer precede il ritorno e confronta subito le
  coordinate client/esterne ottenute da Win32 con quelle
  registrate nel kernel. La finestra nascosta segue il percorso
  nativo e restituisce le coordinate corrette nello stesso
  test (`m5-position-replay/`, `4552d4ed`).

- `ea676d9b` e `2804dfaa` delegano l'ordine di salita
  delle finestre ordinarie idonee per le attivazioni
  Win32 esplicite. Nel replay la transazione precede
  il ritorno di `SetForegroundWindow`. Fuoco, ordine nella
  zona di sovrapposizione e input sono quelli attesi.
  `BringWindowToTop` con cattura mouse usa il commit
  sincrono nativo (`m5-activation-replay/`, `bdc59aee`).
- `3b65d941` e `911ff7e6` delegano `ShowWindow(SW_HIDE)`
  e la minimizzazione idonea. Il replay verifica token
  distinti, flags letti dal kernel prima di altri eventi
  e tasti raggiunti dalla finestra successiva. `SWP_HIDEWINDOW`
  resta sincrono nel percorso nativo (`m5-visibility-replay-f11/`,
  `d3a26669`, `91cd365f`).

- `b8c937ae` estende il piazzamento sincrono a WoW64.
  Il token arriva prima del ritorno Win32 sulla finestra
  visibile. Con la finestra nascosta il commit rimane
  nativo. Entrambe le varianti restituiscono subito le
  coordinate attese (`m5-position-wow-replay/`, `8e9b8655`).
- `f14f893d` e `82dce429` delegano la scelta della
  finestra modale quando si preme il tasto sinistro sulla
  cornice disabilitata del proprietario. Il test verifica
  il commit e la consegna del tasto alla finestra posseduta
  superiore. Una seconda pressione destra usa il percorso
  nativo dopo un riordino (`m5-modal-replay/`, `84595a27`).

- `f4e0de93` e `a7b60d77` trasferiscono anche l'anteprima di
  un'unità selezionata in Questo PC. Il broker conferma la
  lettura integrale dell'icona e rivalida la scena. Entrambe
  le scale hanno prodotto gli ACK unità → vuoto → unità
  senza rilascio della scena. Le sei catture coincidono
  fuori dagli orologi e dalla lettura RAM libera per C:.
  Il disco fisso di prova D: coincide byte per byte
  (`m4-explorer-drive-replay/`, `m4-explorer-drive-replay-2x/`).

- `7f76f3bf`, `7758e8c9` e `17bb9a15` spostano il painter
  di Impostazioni Display per il singolo monitor. A 1× e 2× il
  replay System → Display → System ha ricevuto tre ACK senza
  rilasciare la scena. Display coincide fuori dagli orologi.
  System richiede anche maschere per uso della RAM e uptime.
  Il fix del limite degli opcode ha corretto il rilascio
  osservato nel primo candidato (`settings-display/runtime.md`).
- `43d05f88` e `da915126` portano Intro e Nome di Welcome
  quando l'app è aperta dalla sessione normale. Otto frame
  verificano nome iniziale, vuoto, punto finale, nome valido,
  navigazione e ritorno. Tutti coincidono fuori dagli orologi.
  La pagina Fuso orario usa il renderer nativo e il peer riprende
  al ritorno. Primo avvio e installer continuano sul percorso
  privilegiato (`m4-welcome-reference/`, `m4-welcome-replay/`).
- `a0f3f1d9` delega Win+frecce. Il peer ha confermato sei decisioni
  di affiancamento, massimizzazione e ripristino. Il replay
  verifica la metà corretta e il ritorno ai pixel iniziali
  (`m5-keyboard-snap-display/`). `108bd45a` delega
  SetCapture e ReleaseCapture per finestre ordinarie. Client
  x64 e x86 hanno ricevuto il clic fuori dalla propria finestra
  mentre tenevano la capture, e il click è tornato al client sotto
  il puntatore al rilascio (`m5-pointer-capture-replay/`).

## Verifiche di compatibilità successive a M3

- `m4-prep-core/` registra 12 PASS su 13, inclusi GUI, input,
  DPI, thread delle finestre, DComp su x64/x86, account e Settings.
  Il primo `uactest` si è fermato a una richiesta di credenziali
  con Enter ripetuto. Il replay isolato con gli stessi assert e
  invio QEMU dei tasti distanziato a 140 ms ha superato il test
  completo (`m4-uac-replay/`).
- Il profilo virgl su macOS ha ripetuto i 11 test che erano passati
  sulla baseline, inclusi occlusione e ritorno al direct present
  x64/x86, colore llvmpipe e monitor multipli (`m4-gpu-check/`).
  In quel profilo il driver e il presenter GPU sono kernel.
  OpenGL 2.1 e il rifiuto del blob Venus restano limiti del profilo
  host registrati in M0.


- `088b946f` abilita il replay a due monitor software contigui.
  QEMU ha verificato il primario 1280×800 a 1× con page flipping
  e il secondario 2560×1600 a 2× sopra il primario. Il peer ha
  composto sul buffer 2560×3200 a 2×. I due screenshot coincidono
  pixel per pixel fuori dagli orologi del primario
  (`m6-multimon-replay/`). Il test ripetibile è in `19f7df3a`.

- `dbca58c6` e `521757ca` legano la notifica di presentazione
  alla fence e tracciano le scritture scanout inviate fino a
  completamento o reset verificabile. Gli stessi 11 test
  grafici del profilo primario Bochs con virgl secondario sono
  passati su questo codice (`m6-fence-virgl/`). Il passaggio
  esclusivo della scrittura GPU/CPU resta in sviluppo.
- `884da6cd` aggiorna il replay di recupero per la variante con
  Terminale Ring 3. QEMU conferma l'ACK a 1920×1080 e dopo il
  modeset a 1024×768, il riavvio del peer con nuovo PID/epoch,
  la revoca durante UAC e Win+L e il recupero dopo UAC con
  il colore atteso nel client (`m4-boot-recovery-exact/`).

- Il profilo con due uscite VirtIO annunciate usa realmente la
  RAM scanout VirtIO come primario. I test di present x64/x86
  riportano esito applicativo positivo, ma QMP cattura nero
  sia sulla baseline sia sul candidato. Anche `screendump` con
  `device=gpu,head=0` cattura nero sulla baseline a desktop
  attivo. L'uscita 1 indica invece la schermata di attesa del
  monitor. I risultati visuali di questo profilo restano aperti.
  Log in `m6-virtio-primary-baseline/`,
  `m6-virtio-primary-control/` e `m6-virtio-capture-probe/`.

- Nel profilo separato VirtIO 2D, QEMU Homebrew su macOS
  cattura il vero output primario a 1920×1080. Il pixel
  (960, 540) vale RGB (100, 93, 115) sia con la cattura
  predefinita sia con `device=gpu,head=0`
  (`m6-virtio-2d-visibility/`). Questa evidenza riguarda
  il percorso 2D. Il profilo virgl con scanout primario
  resta da verificare visivamente.

- `56628c1e` distingue i limiti logici del primario
  da quelli del raster virtuale. La prova a due monitor
  confronta su entrambi i monitor il desktop, Start Home e
  la ricerca. Il peer invia gli ACK di Start e le sei
  catture coincidono fuori dagli orologi (`48f5a6eb`,
  `m6-multimon-shell-replay/`).
- Il profilo diagnostico isolato `7d03d5e1` ha armato
  un solo output RAM VirtIO 2D. QEMU ha osservato la
  pubblicazione e il completamento dello stesso upload
  asincrono e il drain prima di Win+L. Il desktop
  coincide fuori dagli orologi. La schermata bloccata
  coincide integralmente (`m6-virtio-2d-active/`,
  `m6-virtio-2d-reference-lock/`).
- `53fdd0a8` integra l'arbitraggio dei writer VirtIO, il controllo
  delle fence, la quarantena su reset non confermato e il profilo
  diagnostico 2D. Sul candidato combinato sono passati gli stessi 11
  test Bochs con virgl secondario e il test hotplug stock
  (`m6-integrated-virgl/`, `m6-integrated-hotplug/`). Il passaggio
  effettivo dal compositor software al direct present del primario
  VirtIO 3D richiede una prova dedicata.
- La suite core sul candidato precedente ha riprodotto
  `cachetest.c:143`: il compositor riavviato dopo UAC
  consuma RAM tra le due letture di memoria libera del
  test. La prova stock separata passa con la baseline e
  riproduce il fallimento con il candidato
  (`m6-core-cache-reference/`, `m6-core-cache-candidate/`).
  `533b1cd8` ritira le autorizzazioni all'ingresso di UAC
  e conserva il processo già attivo. Le due ripetizioni di
  cachetest sono passate (`m6-warm-cache-1/`, `m6-warm-cache-2/`).
  Il replay ha verificato il cambio modalità, il nuovo PID dopo
  taskkill, lo stesso PID a epoch 2 → 3 dopo UAC, l'ACK aggiornato
  e la revoca completa a Win+L. Il colore del client al rientro
  e i campioni protetti di UAC e Win+L coincidono
  (`m6-warm-recovery-active/`). Gli esiti della nuova suite core sono descritti nei replay aggiuntivi.
- Il replay `005e5521` crea, ridimensiona e distrugge 80 finestre per
  ABI. Su NovaOS x64 con client x64 e WoW64, i quattro batch per ABI
  hanno verificato colore delle finestre e ACK con conteggi 1 → 3 → 1,
  poi 0 al termine (`m6-stress-64/`, `m6-stress-32/`). Il tempo per
  batch misura il lavoro del client. Il p95 della latenza di
  presentazione resta da misurare.

- `7531b623` abilita il compositor sul primario RAM VirtIO 2D
  in modalità scena. Due processi x64/x86 hanno confermato scene
  complete e parziali, con risposte esatte TRANSFER e FLUSH
  e quattro catture identiche fuori dagli orologi
  (`m6-virtio-2d-{scene-reference,full-replay}/`). Il replay di
  recupero ha osservato la sostituzione del binding 1 → 2 dopo
  modeset a 1024×768. Sono passati il restart, UAC e Win+L
  (`m6-virtio-2d-recovery/`).
- `f833f29f` aggiunge una cattura macOS via SPICE/IOSurface del
  primario VirtIO 3D. Sullo stesso avvio della baseline,
  QMP restituisce nero e il canale GL 0 contiene il desktop
  completo a 1920×1080, con 288.305 colori RGB distinti.
  La cattura legge l'IOSurface prima di confermare il draw
  (`LuceOS/build/m6-spice-primary-probe/`).
  Il confronto della migrazione su questo percorso resta aperto.
  [Architettura grafica di UTM](https://github.com/utmapp/UTM/blob/main/Documentation/Graphics.md)

### Replay aggiuntivi

- Esplora file compone in Ring 3 l'anteprima di una cartella, di una
  foto PNG e della selezione vuota. Il replay ha confrontato due volte
  le scene a 1× e 2×, con metriche e frame in
  `explorer-item-preview/`. I formati privi di uno snapshot dedicato
  continuano a usare il painter nativo.
- App Store ha mantenuto lo scorrimento e la categoria attiva durante
  la composizione Ring 3. Sei catture del client coincidono con il
  riferimento stock, compreso il messaggio di aggiornamento offline.
  Il coalescing della notifica di stato evita l'invalidazione continua
  del frame che deve mostrare il messaggio (`m4-store-offline-*/`).
- Suono e Archiviazione hanno dato parità a 1× e 2× con il ritorno a
  Sistema. I confronti escludono orologi, uptime e letture PMM come
  indicato dai replay. La scheda del disco è stata confrontata per
  intero e il profilo audio aveva ingresso e uscita HDA configurati
  (`m4-settings-sound-final/`, `m4-settings-sound-2x-replay/`,
  `settings-storage/`).
- Il riquadro di anteprima di ancoraggio segue la scena Ring 3 durante
  il trascinamento. Il popup Win32 con owner ha dato sei confronti
  RGB esatti durante apertura e annullamento, mantenendo ombra e
  ritaglio stock (`m5-popup-replay/`).
- La disposizione a due monitor 1×/2× è stata riprodotta anche con
  il secondario a sinistra. Desktop, Start e ricerca coincidono su
  entrambi gli output fuori dagli orologi
  (`m6-multimon-left-{reference,replay}/`).
- Sul vero primario VirGL a 1920×1080 la stessa connessione SPICE
  ha catturato il writer legacy, il riquadro magenta dopo il commit
  diretto e il riquadro ciano ridisegnato dal client su richiesta
  del kernel. Il profilo diagnostico combinato ha poi qualificato
  il trasferimento software dopo il drain dello stesso writer,
  verificato TRANSFER e FLUSH e ottenuto l'ACK del frame verde dal
  PID 100, generazione 2, scena 456. Win+L ha revocato lo stesso
  binding prima di presentare la schermata protetta. Il campione
  dell'avatar di blocco coincide e il verde del client scompare
  (`m6-virtio-gl-writer-kernel-repaint/`,
  `m6-virtio-gl-ring3-handoff/`).
  Il passaggio inverso e la policy ordinaria per i successivi writer
  diretti restano fuori dal profilo diagnostico.
- La suite core dopo il fix UAC ha verificato «let go of saved
  files» e ha stampato 251 PASS e 7 FAIL prima dei controlli
  differiti. Quattro FAIL corrispondono a quelli audio/timer della
  baseline. Inputtest e anitest hanno entrambi passato il replay
  isolato sul riferimento e sul candidato. Il test di
  disinstallazione appx ha aperto Apps, ma Down è passato a
  Storage prima che il primo paint caricasse l'elenco. Il fix
  carica l'elenco prima della navigazione da tastiera. L'analisi
  differita della suite ha trovato un WAV con le lunghezze RIFF e
  data a zero. Il runner ora attende il processo QEMU anche se
  QMP disconnette durante quit e registra l'errore WAV senza
  perdere i risultati degli altri test
  (`m6-core-warm/`, `m6-input-{reference,candidate}/`).

### Avvio predefinito e verifiche di rendering

- Le nuove configurazioni CMake selezionano la scena Ring 3 sui
  display supportati. La prima build macOS predefinita ha avviato
  `nova-wm.exe` e mostrato il desktop, Sistema, Data/ora e lingua,
  Informazioni e Stampanti. Il replay unico verifica commit e presenza
  del rendering senza confronti pixel per pixel
  (`m7-default-first-boot/`, `m7-default-first-smoke/`).
  Le cache CMake conservano le scelte esplicite. I profili diagnostici
  continuano a essere isolati.
- Il collaudo del porting precedente di Benvenuto ha raggiunto ogni
  pagina ordinaria, compresa l'immissione nella pagina Tastiera, usando
  il compositor Ring 3. Setup iniziale e ripristino hanno il percorso
  protetto (`m4-welcome-pages-replay/`).
- Sul primario VirtIO 2D QEMU ha raggiunto lo stato ACPI S3. Al
  risveglio la stessa sessione ha ottenuto un nuovo processo WM,
  il binding 1 → 2 e un nuovo upload confermato. La finestra Win32
  è tornata visibile (`m6-virtio-2d-suspend-final/`).
- Il replay mirato appx sul candidato e sul riferimento ha verificato
  installazione, avvio da Start e disinstallazione da Impostazioni
  dopo lo spostamento dell'enumerazione prima della navigazione
  (`m4-installed-apps-{reference,fixed}/`).
- I broker Win32 risolvono l'identità dello slot e l'ID della
  finestra senza conservare `GuiWin.wnd`. Il percorso comune di
  `CTL_PRESENT` conserva la lettura della regione con il lock GUI.
  Il peer può scegliere il successore di focus al nascondimento
  che precede `DestroyWindow` x64 e WoW64. La distruzione di
  risorse e la consegna dei messaggi restano native.
- Le prove di rendering sulla build predefinita hanno mostrato
  Rete, Wi-Fi, Firewall e App in Ring 3. La correzione della pagina App
  consuma una variazione dell'elenco prima di marcare il frame e
  instrada direttamente ogni pagina alla sua operazione di pittura
  (`m7-default-latest-smoke/`, `m7-clean-backdrop-default-smoke/`,
  `m7-render-integration-smoke/`). Una build successiva ha mostrato
  anche Bluetooth dopo la correzione dell'invalidazione ripetuta e
  Account con gli asset dedicati (`m7-ordinary-closure-smoke/`).
- Il renderer della scena ha acquisito le anteprime ordinarie di
  Esplora file, i ritratti e i moduli Account, le Icone di
  Personalizzazione e la disposizione degli schermi. Le scelte e le
  operazioni privilegiate restano nei broker che ne validano lo stato.
- Il peer produce lo sfondo dai dati dell'immagine e del tema.
  Per le immagini trasparenti, il desktop usa una base nera
  deterministica. Il broker ha ritirato l'esportazione del
  framebuffer dello sfondo nativo. I nuovi frame completi devono
  includere gli overlay visibili prima di essere ammessi.
- Nel profilo predefinito compilato su macOS (`09d0cc31`), VirGL
  ha qualificato il binding prima di scritture del writer legacy e
  ha confermato il primo frame software del PID 100 in Ring 3.
  Il desktop è visibile via SPICE a 1920×1080
  (`m7-virgl-default-smoke/primary-gl.ppm`). Il codice successivo
  consente di riprendere sullo stesso binding dopo lo sblocco
  quando la coda GPU è invariata e la fence precedente risulta ritirata.
  L'esercizio mirato sul modello host è riuscito. Un nuovo binding
  dopo un cambio d'uscita mantiene il percorso nativo. Per
  riqualificare un nuovo binding VirGL serve una ricevuta del
  driver che colleghi il ritiro della vecchia allocazione al
  SET_SCANOUT confermato della nuova. Il flush attuale avviene
  prima della pubblicazione della nuova allocazione.
- Il peer decide l'ordine di ripristino per Win+D e la prima
  attivazione passa dal broker anche per WoW64. Le scene complete
  già accettate ricostruiscono solo le aree interattive della
  shell nel kernel. Impostazioni può disegnare conferma e avvisi
  di ripristino con il painter Ring 3, con il riavvio e il reset
  effettivo gestiti nel kernel. Photos mantiene nella scena
  anche le righe parzialmente visibili della galleria.
- La build macOS `c632d3b7` ha mostrato Start Home in Ring 3 su
  VGA. Dopo la terminazione del PID 100 è apparsa la schermata
  di recupero. Il PID 184 ha confermato un nuovo frame completo
  nella sessione 1001 (`m7-native-recovery-smoke/`). La build
  `fa1879e7` aggiunge il rendering multi-monitor e multi-finestra
  e la delega delle policy ordinarie delle app native.
  Il replay su tre monitor software ha confermato Start,
  due finestre Esplora file, due finestre Foto e ripresa del
  compositor. Artefatti in `m7-final-render-smoke/`.
  Bootstrap, consenso e login mantengono i propri percorsi.
- `SetFocus` può delegare la promozione di un top-level ordinario
  su x64 e WoW64. WoW64 può usare la delega di foreground.
  Da Alt+Tab e dal dock la delega copre anche il ripristino
  delle finestre minimizzate ordinarie supportate.
- Le scene software accettano fino a quattro uscite Bochs
  con regioni fisiche disgiunte. Il broker confronta le modalità
  fisiche e i rettangoli logici di tutte le uscite prima di
  applicare un frame. Esplora file e Foto conservano un
  contratto e risorse limitate per finestra nella stessa scena.
  Per Foto il budget complessivo degli asset resta 16 MiB.
  Il doppio clic sulla barra del titolo usa la stessa delega
  di massimizzazione o ripristino delle finestre Win32 ordinarie.
- Restano policy di lifecycle e delle relazioni fra finestre nel
  kernel, con percorsi di compatibilità per scene e uscite ancora
  fuori dal contratto Ring 3. La rimozione di questi percorsi
  ordinari è il criterio ancora aperto per M7.
