# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
CC=gcc
CFLAGS=-O2 -Wall
STD=-std=c89 -Wextra -Wno-unused-parameter
SRC=src/cpu86.c src/textpage.c src/hostcon.c src/video.c src/hostfs.c frontends/linux/render.c frontends/linux/hostfs_linux.c frontends/linux/main_linux.c
TP=third_party
# 下載的檔案，不收進 repo / downloaded, not in the repo
DL=$(TP)/download
all: build/epocdos build/bios build/font9.bin build/fd.img build/c/CGATEST.COM build/c/BENCH.COM
build/c/CGATEST.COM: tests/cgatest.asm
	mkdir -p build/c; nasm -f bin -o $@ $<
build/c/BENCH.COM: tests/bench.asm
	mkdir -p build/c; nasm -f bin -o $@ $<
# 組語核心由程式產生，產生的檔案也收在 src / the ARM core is generated; the result is kept in src
src/cpu86arm.c: tools/mkarm.py
	python3 tools/mkarm.py $@
$(DL)/ok: tools/fetch.sh
	sh tools/fetch.sh $(DL) && touch $@
build/bios.asm: tools/patch_bios.py
	mkdir -p build; python3 tools/patch_bios.py $(TP)/bios.asm $@
build/bios: build/bios.asm
	nasm -f bin -o $@ $< 
build/font9.bin: tools/mkfont9.py $(DL)/ok
	mkdir -p build; python3 tools/mkfont9.py $(DL)/BoutiqueBitmap9x9_1.93.ttf $(DL)/BoutiqueBitmap7x7_1.71.ttf $@
build/epocdos: $(SRC) src/*.h frontends/linux/*.h
	mkdir -p build; $(CC) $(CFLAGS) $(STD) -D_DEFAULT_SOURCE -Isrc -o $@ $(SRC)
# 開機片：FreeDOS ＋ 測試檔 / boot floppy with the test files
build/fd.img: tools/mkdosimg.py tests/BIG5.TXT tests/BOX.TXT $(DL)/ok
	mkdir -p build; python3 tools/mkdosimg.py $(DL)/fd.img $@ tests/BIG5.TXT tests/BOX.TXT
clean:
	rm -rf build out
# 核心對真實晶片測試；SST = 8088 的 v2 目錄 / CPU core against real-chip tests; SST = the v2 directory
# git clone --depth 1 https://github.com/SingleStepTests/8088
SST=
cputest:
	mkdir -p build; $(CC) $(CFLAGS) $(STD) -o build/ssttest tests/ssttest.c src/cpu86.c
	python3 tools/sst2bin.py $(SST)/metadata.json build/sst.bin 1000 $$(ls $(SST)/*.gz | grep -v -E '/(0F|6[0-9A-F]|C0|C1|C8|C9|D[0-3][.]6)[.]')
	build/ssttest build/sst.bin
# 組語核心的測試：需要 ARM 交叉編譯器和 qemu-arm；先執行過 cputest 才有晶片測試的資料
# Tests of the ARM core: an ARM cross compiler and qemu-arm; run cputest first for the chip-test data
ARMCC=arm-linux-gnueabi-gcc -O2 -marm -march=armv4t -mfloat-abi=soft
CNAMES=-Dcpu_run=c_cpu_run -Dcpu_init=c_cpu_init -Dcpu_setseg=c_cpu_setseg -Dcpu_flags=c_cpu_flags -Dcpu_setflags=c_cpu_setflags -Dcpu_int=c_cpu_int -Dcpu_jump=c_cpu_jump -Dcpu_ip=c_cpu_ip
armtest: src/cpu86arm.c
	mkdir -p build; $(ARMCC) -DCPU86_C $(CNAMES) -c -o build/ccore.o src/cpu86.c
	$(ARMCC) -static -o build/armtest tests/armtest.c src/cpu86.c src/cpu86arm.c build/ccore.o
	qemu-arm build/armtest 500000
	$(ARMCC) -static -o build/ssttest-arm tests/ssttest.c src/cpu86.c src/cpu86arm.c
	test ! -f build/sst.bin || qemu-arm build/ssttest-arm build/sst.bin
# 用快取模型估算實機成本；CORE=-DCPU86_C 可改量 C 核心 / estimated cost with the cache model
cachesim: all
	sh tools/cachesim/run.sh
test: all
	$(CC) -O2 -std=gnu89 -o build/boxtest tests/boxtest.c src/textpage.c
	build/boxtest
	$(CC) $(CFLAGS) $(STD) -o build/movstest tests/movstest.c src/cpu86.c
	build/movstest
	python3 tools/run.py tests/demo.txt out
	python3 tools/run.py tests/smartbs.txt out
	python3 tools/run.py tests/cga.txt out C=build/c
	python3 tests/hostfs.py
