# Build di LuceOS su macOS

Esegui i comandi dalla radice del repository. Avvia Docker Desktop o OrbStack
e installa gli strumenti host con `brew install mtools qemu`.

## Compilazione e QEMU

```sh
./scripts/build-macos.sh --jobs 8
./scripts/run-qemu.sh build/nova.img
```

Per compilare soltanto kernel e bootloader, usa
`./scripts/build-macos.sh --no-disk --jobs 8`. Gli artefatti originali sono
`build/kernel_build/kernel.elf` e `build/bootloader_build/bootx64.efi`.
La build completa produce anche `build/nova.img`, il disco per QEMU.
Per scegliere esplicitamente il firmware UEFI di Homebrew:

```sh
./scripts/run-qemu.sh build/nova.img "$(brew --prefix qemu)/share/qemu/edk2-x86_64-code.fd"
```

Ogni build dalla radice incrementa la patch a partire da `0.1.9`, poi
`0.1.10` e così via. Il contatore locale `.nova-build-version`
sopravvive a `--clean`. Bootloader e kernel ricevono la stessa versione,
che compare nel framebuffer, nel primo checkpoint di `loader.log` e nella riga
`Boot build` di `bootlog.txt`. Creare un'immagine usa la versione degli
artefatti già compilati.

## Live e USB diagnostica per il MacBook

Parti da un'immagine GPT Mac già avviabile e mai usata come chiavetta, ad
esempio `build/nova-live-macbook-wddm-recovery-usb.img`. Lo script conserva GPT,
file aggiuntivi e lo spazio preallocato per il log. Poi sostituisce kernel
e loader con quelli appena compilati.

```sh
./scripts/build-macos.sh --no-disk --jobs 8
template=build/nova-live-macbook-wddm-recovery-usb.img
python3 scripts/create-mac-usb.py live "$template" build/nova-live-macbook.img
python3 scripts/create-mac-usb.py diagnostic "$template" build/nova-macbook-diagnostic.img
```

La live apre l'installer. La diagnostica aggiunge `EFI/NOVA/desklog.on` e
avvia il desktop del sistema installato su SSD, con i driver abilitati.
Flasha il file `.img` con Etcher. Sul Mac tieni premuto Option e scegli
**EFI Boot**. Dopo la prova copia `EFI/NOVA/bootlog.txt` e `EFI/NOVA/loader.log`
dalla chiavetta e confronta il numero di build con quello atteso.

## ISO live da zero

`create-iso.sh` usa le utility GNU. Dopo la build macOS, eseguilo nel
container già preparato dallo script:

```sh
docker run --rm -v "$PWD:/src" -w /src luceos-builder:latest \
  bash scripts/create-iso.sh build/nova-live.iso \
  build/bootloader_build/bootx64.efi build/kernel_build/kernel.elf
```

Per il MacBook usa l'immagine GPT dedicata quando hai il modello avviabile.
