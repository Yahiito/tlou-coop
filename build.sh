#!/bin/sh
# Cross-compile the plugin from Linux (needs mingw-w64)
set -e
x86_64-w64-mingw32-gcc -O2 -Wall -shared -static-libgcc -s -o tlou-coop.asi src/tlou_coop.c -lm
echo "built tlou-coop.asi"
