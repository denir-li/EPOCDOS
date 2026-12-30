#!/bin/sh
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
# 在專案根目錄執行；需要 arm-linux-gnueabi-gcc，先 make / run from the project root after make
set -e
B=build/cachesim; D=tools/cachesim; mkdir -p $B
python3 - > $B/data.c <<'P'
b=open('build/bios','rb').read(); f=open('build/EPOCDOS.FNT','rb').read()[2304:]
j=lambda x: ','.join(map(str,x))
print('const unsigned char bios_data[]={%s};const unsigned bios_len=%d;const unsigned char font_data[]={%s};'%(j(b),len(b),j(f)))
P
gcc -O3 -fwrapv -w -o $B/armsim $D/armsim.c
arm-linux-gnueabi-gcc -O2 -marm -march=armv4t -mfloat-abi=soft -w -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie \
  -fno-tree-loop-distribute-patterns -nostartfiles -nostdlib -static -Isrc $CORE -o $B/epocdos.elf $D/work.c $B/data.c $D/hfstub.c \
  src/cpu86.c src/cpu86arm.c src/textpage.c src/hostcon.c src/video.c
r() { echo "$4"; for p in 12 20; do PEN=$p $B/armsim $B/epocdos.elf build/fd.img $1 $2 $3 "$4"; done; }
r 0 300000 0 'dir|'
r 0 400000 0 'edit autoexec.bat|'
r 1000000 300000 0 'mem|'
r 0 200000 0 'copy autoexec.bat x.y|'
