# The compiler flags are those of the players' kernel build. TARGET selects
# the kernel: armv6 (single core) or armv7-smp.
TARGET ?= armv6
ARCH_armv6     := -D__LINUX_ARM_ARCH__=6 -march=armv6 -mtune=arm1136j-s
ARCH_armv7-smp := -D__LINUX_ARM_ARCH__=7 -march=armv7-a -mtune=mpcore -DCONFIG_SMP
CROSS  ?= arm-none-linux-gnueabi-
CFLAGS := -nostdinc -mlittle-endian -Wall -Wundef -Wstrict-prototypes \
          -Wno-trigraphs -fno-strict-aliasing -fno-common \
          -Werror-implicit-function-declaration -Wno-format-security \
          -fno-delete-null-pointer-checks -Os -marm -mabi=aapcs-linux \
          -mno-thumb-interwork -funwind-tables $(ARCH_$(TARGET)) \
          -msoft-float -Uarm \
          -fno-stack-protector -fomit-frame-pointer -g \
          -Wdeclaration-after-statement -Wno-pointer-sign \
          -fno-strict-overflow -fconserve-stack -fno-dwarf2-cfi-asm

sacd_read.ko: sacd_read.o sacd_read_mod.o
	$(CROSS)ld -EL -r --build-id -o $@ $^

%.o: %.c mt8560_kernel.h sacd_read.h
	$(CROSS)gcc $(CFLAGS) -c -o $@ $<

clean:
	rm -f *.o *.ko

.PHONY: clean
