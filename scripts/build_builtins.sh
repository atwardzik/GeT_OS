#!/bin/bash

set -e

cd builtins

cd sdk
make -j4
cd ..

cmake -B build && cmake --build build

mkdir -p initramfs/bin initramfs/lib
cp sdk/liblibc.so initramfs/lib/
find initramfs | cpio -o -H newc > initrfs.cio
