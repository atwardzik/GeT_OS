#!/bin/bash

set -e

cd builtins

make clean
make all
make initramfs
find initramfs | cpio -o -H newc > initrfs.cio
