# Build su macOS

Il metodo consigliato è compilare in un container Ubuntu. Installa Docker
Desktop o OrbStack, apri il Terminale nella cartella del repository ed esegui:

```sh
docker run --rm -it -v "$PWD":/src -w /src ubuntu:24.04 bash -c '
  apt-get update &&
  DEBIAN_FRONTEND=noninteractive apt-get install -y \
    ca-certificates git cmake make nasm python3 clang lld llvm libc++-dev \
    gcc-mingw-w64-x86-64 mtools dosfstools xorriso p7zip-full dosbox &&
  scripts/build.sh
'
```

L'immagine risultante è `build/nova.img`; i file principali sono
`build/kernel.elf` e `build/bootx64.efi`. Il container scarica alcune
dipendenze, quindi serve una connessione Internet. Per riusare i download tra
build, aggiungi al comando Docker:

```sh
-v "$HOME/.cache/novaos":/root/.cache/novaos
```

La build nativa macOS è possibile ma ha limiti documentati e può fallire nella
compilazione KMDF/UMDF. Per prerequisiti, build nativa e avvio in QEMU vedi
[`docs/macos.md`](docs/macos.md).
