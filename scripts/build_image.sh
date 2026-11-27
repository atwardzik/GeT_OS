#!/bin/bash

set -e

echo "[!] Configuring environment"
./scripts/config.sh -DARCH_RP2350=1

echo "[!] Building Kernel"
./scripts/build.sh

echo "[!] Building builtins"
./scripts/build_builtins.sh

echo "[!] Creating disk image"
dd if=/dev/zero of=sdcard.img bs=1M count=100

echo "[!] Mounting disk image"
loc="$(diskutil image attach --noMount sdcard.img)"

echo "[!] Partitioning disk image"
diskutil partitionDisk "$loc" MBRFormat \
        "MS-DOS FAT16" DISK0 32M \
        "MS-DOS FAT16" BOOT 8M \
        "MS-DOS FAT16" DATA R

echo "[!] Copying files"
cp builtins/bin/* /Volumes/DISK0
cp builtins/initrfs.cio /Volumes/BOOT
cp bin/kernel.img /Volumes/Boot

echo "[!] Ejecting disk image"
diskutil eject "$loc"

echo "[!] Build done"
