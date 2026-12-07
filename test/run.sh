#!/bin/sh
# Build and run the drawing test.  Needs the cross compiler and
# qemu-sparc (qemu-user); see ../README.md.
set -e
: ${CC:=sparc-sun-solaris2.9-gcc}
cd "$(dirname "$0")"
$CC -O2 -Wall -Wno-unused-function -Wno-unknown-pragmas -ffreestanding -nostdlib -static \
    ${SUN4M_INCLUDE:+-I$SUN4M_INCLUDE} -o blit_test blit_test.c -lgcc
qemu-sparc ./blit_test
