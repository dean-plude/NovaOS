#!/usr/bin/env bash
# Run a local NovaOS build in QEMU's native macOS window.
# Usage: tools/run-nova-qemu-macos.sh [build-directory]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${1:-$root/build}"

if [[ ! -f "$build_dir/nova.img" ]]; then
    printf 'Boot image missing: %s/nova.img\n' "$build_dir" >&2
    exit 1
fi
if ! command -v qemu-system-x86_64 >/dev/null; then
    printf 'Install QEMU with brew install qemu.\n' >&2
    exit 1
fi

cd "$build_dir"
firmware_dir="${QEMU_FIRMWARE_DIR:-$(brew --prefix qemu)/share/qemu}"
firmware_code="$firmware_dir/edk2-x86_64-code.fd"
firmware_vars="$firmware_dir/edk2-i386-vars.fd"
if [[ ! -r "$firmware_code" || ! -r "$firmware_vars" ]]; then
    printf 'QEMU UEFI firmware missing in %s\n' "$firmware_dir" >&2
    exit 1
fi

if [[ ! -e nova-uefi-vars.fd ]]; then
    cp "$firmware_vars" nova-uefi-vars.fd
fi
# NovaOS mounts a NOVADATA NTFS volume directly as C:.
data_disk=nova-ntfs.img
if [[ ! -f "$data_disk" ]]; then
    data_disk=nova-data.img
    if [[ ! -e "$data_disk" ]]; then
        qemu-img create -f raw "$data_disk" 1G
    fi
fi

# Place the window on a display that can show 1920×1080 at native scale.
# The shell PID becomes QEMU's PID after exec.
osascript -l JavaScript - "$$" <<'JXA' >/dev/null 2>&1 &
function run(argv) {
    ObjC.import('AppKit');
    const screens = $.NSScreen.screens;
    const desktopTop = screens.objectAtIndex(0).frame.size.height;
    let target;
    for (let i = 0; i < screens.count; i++) {
        const screen = screens.objectAtIndex(i);
        const frame = screen.visibleFrame;
        if (screen.backingScaleFactor === 1 && frame.size.width >= 1920 && frame.size.height >= 1112) {
            target = frame;
            break;
        }
    }
    if (!target) return;

    const events = Application('System Events');
    const process = events.applicationProcesses.whose({unixId: Number(argv[0])})[0];
    for (let attempt = 0; attempt < 80; attempt++) {
        if (process.exists() && process.name() === 'qemu-system-x86_64' && process.windows.length) {
            const window = process.windows[0];
            const [width, height] = window.size();
            window.position = [
                Math.round(target.origin.x + (target.size.width - width) / 2),
                Math.round(desktopTop - target.origin.y - (target.size.height + height) / 2)
            ];
            return;
        }
        delay(0.1);
    }
}
JXA

# An absolute USB pointer lets the cursor leave the Cocoa window freely.
umask 077
exec qemu-system-x86_64 \
    -name NovaOS \
    -machine q35 -accel tcg \
    -cpu qemu64,+rdtscp,+ssse3,+sse4.1,+sse4.2,+popcnt,+xsave,+xsaveopt,+avx,+f16c \
    -m 4G -smp 4 \
    -display cocoa,zoom-to-fit=off -vga none -device VGA,vgamem_mb=8,xres=1920,yres=1080 \
    -drive "if=pflash,format=raw,unit=0,readonly=on,file=$firmware_code" \
    -drive if=pflash,format=raw,unit=1,file=nova-uefi-vars.fd \
    -drive format=raw,file=nova.img \
    -drive "format=raw,file=$data_disk" \
    -chardev file,id=serial,path=nova-serial.log,append=on -serial chardev:serial \
    -qmp unix:nova-qmp.sock,server=on,wait=off \
    -device qemu-xhci,id=xhci -device usb-tablet,bus=xhci.0 \
    -audiodev coreaudio,id=snd0 -device intel-hda -device hda-output,audiodev=snd0
