# Builds ds5k.bin and ds5p.bin (raw, position independent LV2 kernel payloads)
# and nex.bin (PS2 emulator hooks, linked at 0x5000) with PSL1GHT.
PREFIX ?= $(PS3DEV)/ppu/bin/ppu-
CC := $(PREFIX)gcc
OBJCOPY := $(PREFIX)objcopy
OBJDUMP := $(PREFIX)objdump
CFLAGS := -O2 -fno-unroll-loops -fno-peel-loops -fno-tree-vectorize -fno-align-functions -fno-align-loops -fno-align-jumps -fno-align-labels -mcpu=cell -m64 -ffreestanding -fno-builtin -nostdlib -fno-jump-tables -fno-tree-loop-distribute-patterns \
          -fno-asynchronous-unwind-tables -fno-stack-protector -mtraceback=no -Wall -Wextra -Werror

all: ds5k.bin ds5p.bin nex.bin check ds5k_hen.bin ds5k_auto.bin xk.bin check-hen

ds5k.elf: start.S ds5k.c ds5k.h kcommon.h payload.ld
	$(CC) $(CFLAGS) -T payload.ld -Wl,--no-dynamic-linker -o $@ start.S ds5k.c

# PS3HEN (unpatched hypervisor): writes nothing below DS5K_HASHED_END.
# Loaded on its own through webMAN's kernel plugin page: no plugin, no ds5p.bin.
# -Os: -O2 does not fit into 8 KB (fine with GCC 14; PSL1GHT's GCC crashes on it).
ds5k_hen.elf: start.S ds5k.c ds5k.h kcommon.h payload.ld
	$(CC) $(CFLAGS) -Os -DDS5K_HEN -T payload.ld -Wl,--no-dynamic-linker -o $@ start.S ds5k.c

ds5k_hen.bin: ds5k_hen.elf mkpad.py
	$(OBJCOPY) -O binary -j .text $< $@.code
	python3 mkpad.py $@.code $@ DS5K_HEN_TAIL

# automatic start with a safety switch: guard code, then ds5k_hen.bin
guard.elf: guard.S guard.c guard.h ds5k.h kcommon.h payload.ld
	$(CC) $(CFLAGS) -DDS5K_HEN -T payload.ld -Wl,--no-dynamic-linker -o $@ guard.S guard.c

ds5k_auto.bin: guard.elf ds5k_hen.bin
	$(OBJCOPY) -O binary -j .text $< $@.code
	python3 -c "g=open('$@.code','rb').read(); h=open('ds5k_hen.bin','rb').read(); assert len(g)<=0x1000 and len(h)==0x2000; open('$@','wb').write(g.ljust(0x1000,b'\0')+h); print('$@: guard code %#x' % len(g))"

# for the Xbox plugin (xbox/), HEN 4.93 only
xk.elf: xkstart.S xk.c xk.h ds5k.h kcommon.h payload.ld
	$(CC) $(CFLAGS) -Os -DDS5K_HEN -T payload.ld -Wl,--no-dynamic-linker -o $@ xkstart.S xk.c

xk.bin: xk.elf
	$(OBJCOPY) -O binary -j .text $< $@.code
	python3 -c "c=open('$@.code','rb').read(); assert len(c)<=0x800, len(c); open('$@','wb').write(c.ljust(0x1000,b'\0')); print('$@: code %#x' % len(c))"

ds5p.elf: pstart.S ds5p.c ds5k.h kcommon.h payload.ld
	$(CC) $(CFLAGS) -T payload.ld -Wl,--no-dynamic-linker -o $@ pstart.S ds5p.c

nex.elf: nexstart.S nex.c nex.ld
	$(CC) $(CFLAGS) -T nex.ld -Wl,--no-dynamic-linker -o $@ nexstart.S nex.c

# linked into the PS2 emulator by ps2_netemu/netemu_patch.py (raw code at 0x5000)
nex.bin: nex.elf
	$(OBJCOPY) -O binary -j .text $< $@

ds5k.bin: ds5k.elf mkpad.py
	$(OBJCOPY) -O binary -j .text $< $@.code
	python3 mkpad.py $@.code $@ DS5K_CTX_OFF

ds5p.bin: ds5p.elf mkpad.py ds5_bt_record.bin
	$(OBJCOPY) -O binary -j .text $< $@.code
	python3 mkpad.py $@.code $@ DS5P_TPL_OFF DS5P_TPL_OFF ds5_bt_record.bin

# Refuse a payload that touches its own TOC/.rodata/.data (r2 is the kernel TOC at runtime).
check: ds5k.elf ds5p.elf nex.elf
check-hen: ds5k_hen.elf guard.elf xk.elf
check check-hen:
	@for e in $^; do $(OBJDUMP) -h $$e | awk '$$2 ~ /^\.(rodata|toc|got|data|bss)$$/ && strtonum("0x"$$3) > 0 {print "non-empty section " $$2; bad=1} END {exit bad}' || exit 1; \
	  ! $(OBJDUMP) -d $$e | grep -E '\(r2\)' | grep -v '80 02 00 00' || { echo "$$e uses r2 (TOC)"; exit 1; }; done
	@echo "payload check OK"

clean:
	rm -f xk.elf xk.bin xk.bin.code nex.elf nex.bin ds5k.elf ds5k.bin ds5k.bin.code ds5k_hen.elf ds5k_hen.bin ds5k_hen.bin.code guard.elf ds5k_auto.bin ds5k_auto.bin.code ds5p.elf ds5p.bin ds5p.bin.code
