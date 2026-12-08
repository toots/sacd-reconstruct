# TARGET selects the kernel: armv6 and armv7-smp for 2.6.35, 2.6.27, or
# 3.10.26. Compiler and flags are those of each kernel's modules; COMPID is
# the decryption unit the daemon of those players uses.
CROSS  ?= arm-none-linux-gnueabi-
TARGET ?= 2.6.27

COMMON := -nostdinc -mlittle-endian -Wall -Wundef -Wstrict-prototypes \
          -Wno-trigraphs -fno-strict-aliasing -fno-common \
          -Werror-implicit-function-declaration -Os -marm \
          -mabi=aapcs-linux -mno-thumb-interwork -msoft-float -Uarm \
          -fno-stack-protector -Wdeclaration-after-statement \
          -Wno-pointer-sign -fno-strict-overflow

CC_armv6     ?= $(CROSS)gcc
CFLAGS_2.6.35 := -Wno-format-security -fno-delete-null-pointer-checks \
                 -funwind-tables -fomit-frame-pointer -fconserve-stack \
                 -fno-dwarf2-cfi-asm -DKERNEL_2_6_35 -DCOMPID=0 \
                 -DMODULE_INIT_OFFSET=188 -DMODULE_ALIGNMENT=4
CFLAGS_armv6 := $(CFLAGS_2.6.35) -D__LINUX_ARM_ARCH__=6 -march=armv6 \
                -mtune=arm1136j-s \
                -DMODULE_EXIT_OFFSET=312 -DMODULE_SIZE=328 \
                -DVERMAGIC_STRING='"2.6.35 preempt mod_unload ARMv6 "'

CC_armv7-smp     ?= $(CROSS)gcc
CFLAGS_armv7-smp := $(CFLAGS_2.6.35) -D__LINUX_ARM_ARCH__=7 -march=armv7-a \
                    -mtune=mpcore \
                    -DMODULE_EXIT_OFFSET=320 -DMODULE_SIZE=336 \
                    -DVERMAGIC_STRING='"2.6.35 SMP preempt mod_unload ARMv7 "'

CC_2.6.27     ?= /opt/sacd/gcc-4.5.1/bin/$(CROSS)gcc
CFLAGS_2.6.27 := -fno-omit-frame-pointer -mapcs -mno-sched-prolog \
                 -fno-optimize-sibling-calls -D__LINUX_ARM_ARCH__=6 -DCOMPID=1 \
                 -march=armv6 -mtune=arm1176jzf-s \
                 -DMODULE_INIT_OFFSET=180 -DMODULE_EXIT_OFFSET=260 \
                 -DMODULE_SIZE=320 -DMODULE_ALIGNMENT=32 \
                 -DVERMAGIC_STRING='"2.6.27 preempt mod_unload ARMv6 "' \
                 -DSRCVERSION='"501C0586A466AA1B31C67EB"'

CC_3.10.26     ?= /opt/sacd/gcc-linaro-4.8/bin/$(CROSS)gcc
CFLAGS_3.10.26 := -fno-delete-null-pointer-checks -fomit-frame-pointer \
                  -fconserve-stack -D__LINUX_ARM_ARCH__=7 -march=armv7-a \
                  -mtune=cortex-a9 -DKERNEL_3_10 -DCOMPID=1 \
                  -DMODULE_INIT_OFFSET=212 -DMODULE_EXIT_OFFSET=352 \
                  -DMODULE_SIZE=360 -DMODULE_ALIGNMENT=4 \
                  -DVERMAGIC_STRING='"3.10.26 SMP preempt mod_unload ARMv7 "' \
                  -DSRCVERSION='"9D61320E87F6564AC565B66"'

sacd_read.ko: sacd_read.o sacd_read_mod.o
	$(CROSS)ld -EL -r --build-id -o $@ $^

%.o: %.c kernel.h
	$(CC_$(TARGET)) $(COMMON) $(CFLAGS_$(TARGET)) -c -o $@ $<

clean:
	rm -f *.o *.ko

.PHONY: clean
