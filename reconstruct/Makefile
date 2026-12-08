# Reconstructed build for sacd_extract_160 (Sony Mediatek BDP SACD server)
#
# Era-correct toolchain: GCC 4.4.1 / glibc 2.9 ARM soft-float
# (CodeSourcery Sourcery G++ Lite 2009q3-67, arm-none-linux-gnueabi —
#  the public twin of the MTK gnuarm-4.4.1 toolchain the original used).
#
# The original was compiled at -O0 (frame pointers everywhere, -O0-style
# stack spills — verified by instruction-level calibration).
#
# Usage (see ../build/README.md):
#   make CROSS=/path/to/arm-none-linux-gnueabi- [SYSROOT=/path/to/sysroot]
#
# sacd_read.ko must be present in this directory; ../module builds it.

CROSS   ?= /tc/arm-2009q3/bin/arm-none-linux-gnueabi-
SYSROOT ?=
CC      := $(CROSS)gcc $(if $(SYSROOT),--sysroot=$(SYSROOT))
LD      := $(CC)
OBJCOPY_LD := $(CROSS)ld

# ENABLE_HUD=1 builds the ONE HUD into the daemon (reconstruct/tool/hud_state.c
# + -DENABLE_HUD). Default OFF: the parity/verify build is byte-shape-identical
# to the no-HUD lineage. See docs/HUD.md "Architecture: where the HUD lives".
ifeq ($(ENABLE_HUD),1)
HUD_FLAG := -DENABLE_HUD
# the panel renderer uses sqrt/floor/ceil (the fx effects) — -lm at link
HUD_LDFLAGS := -lm
HUD_OBJS := tool/hud_state.c tool/hud.c
# panel renderer: the proven sacd_hud core compiled INTO the daemon
# (HUD_IN_DAEMON excludes its main()s; HUD_PANEL_RENDERER enables the
# hud.c call sites). Paths: ../../tools relative to reconstruct/tool/.
HUD_FLAG += -DHUD_PANEL_RENDERER -DHUD_IN_DAEMON -I../tools
HUD_OBJS += ../tools/bx510_sacd_hud.c
# the renderer core needs C99 (its own file's contract); per-object flag so the
# daemon's other TUs keep the era default
CFLAGS_SACDHUD := -std=gnu99 -Wno-pragmas
else
HUD_FLAG :=
HUD_OBJS :=
endif

# PARITY=1 leaves out the corrections listed in ../build/README.md and gives
# the build that is compared with the original.
ifeq ($(PARITY),1)
PARITY_FLAG := -DSACD_PARITY
else
PLAYER_OBJS := tool/player.c tool/takeover.c tool/http.c
VERSION ?= unknown
VERSION_FLAG := -DDAEMON_VERSION=\"$(VERSION)\"
endif

CFLAGS  := -O0 -marm -march=armv6z -Wall -fno-unwind-tables -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE \
           -Itool -Ilibsacd -Ilibcommon -Ilibcommon/sys -Ilibid3 -Ilibdstdec \
           -DLIBSACD_INTERNAL $(HUD_FLAG) $(PARITY_FLAG) $(VERSION_FLAG)
LDFLAGS := -lpthread $(HUD_LDFLAGS)

BUILD   := build
TARGET  := sacd_extract_160

# The original was built from a tree rooted at /root/sacd-ripper (its __FILE__
# strings in assert-failure paths embed that prefix). Compile lib* sources
# through that root so __FILE__ matches byte-for-byte. tool/ files never
# materialize __FILE__. Set BUILDROOT=. to build without the prefix.
BUILDROOT ?= /root/sacd-ripper/libs

SACD_SRCS := \
	libsacd/sacd_reader.c \
	libsacd/sacd_input.c \
	libsacd/sacd_read.c \
	libsacd/scarletbook.c \
	libsacd/scarletbook_read.c \
	libsacd/scarletbook_print.c \
	libsacd/scarletbook_output.c \
	libsacd/scarletbook_helpers.c \
	libsacd/scarletbook_id3.c \
	libsacd/sacd_pb_stream.c \
	libsacd/sacd_ripper.pb.c \
	libsacd/cuesheet.c \
	libsacd/dsf.c \
	libsacd/dsdiff.c \
	libsacd/iso_writer.c

COMMON_SRCS := \
	libcommon/charset.c \
	libcommon/pb_decode.c \
	libcommon/timeout.c \
	libcommon/fileutils.c \
	libcommon/pb_encode.c \
	libcommon/usocket.c \
	libcommon/socket.c \
	libcommon/utils.c \
	libcommon/log.c \
	libcommon/logging.c

DSTDEC_SRCS := \
	libdstdec/yarn.c \
	libdstdec/buffer_pool.c \
	libdstdec/ccp_calc.c \
	libdstdec/dst_ac.c \
	libdstdec/dst_data.c \
	libdstdec/dst_decoder.c \
	libdstdec/dst_fram.c \
	libdstdec/dst_init.c \
	libdstdec/unpack_dst.c

ID3_SRCS := \
	libid3/id3.c \
	libid3/id3_frame.c \
	libid3/id3_frame_content.c \
	libid3/id3_frame_text.c \
	libid3/id3_frame_url.c \
	libid3/id3_tag.c \
	libid3/unicode.c

TOOL_SRCS := \
	tool/main.c \
	$(HUD_OBJS) \
	tool/install.c \
	$(PLAYER_OBJS) \
	tool/getopt.c \
	tool/getopt1.c

SRCS := $(TOOL_SRCS) $(SACD_SRCS) $(COMMON_SRCS) $(DSTDEC_SRCS) $(ID3_SRCS)
OBJS := $(patsubst %.c,$(BUILD)/%.o,$(SRCS))

all: $(TARGET)

# embedded kernel module: GAS .incbin yields _binary_sacd_read_ko_start/_end/_size
# (the ld -b binary route trips a BFD 2.19.1 internal error on this blob — the
# release pipeline has used .incbin for the same reason since issue #4)
$(BUILD)/sacd_read_ko.o: sacd_read.ko $(BUILD)/sacd_read_ko.inc.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $(BUILD)/sacd_read_ko.inc.S

$(BUILD)/sacd_read_ko.inc.S: Makefile sacd_read.ko
	@mkdir -p $(dir $@)
	printf '.data\n.globl _binary_sacd_read_ko_start,_binary_sacd_read_ko_end,_binary_sacd_read_ko_size\n_binary_sacd_read_ko_start:\n.incbin "sacd_read.ko"\n_binary_sacd_read_ko_end:\n.set _binary_sacd_read_ko_size,_binary_sacd_read_ko_end-_binary_sacd_read_ko_start\n' > $@

# FSF gcc-4.4.1 libgcc pieces that differ from the CodeSourcery 2009q3 build
# (proven by byte-identical reproduction of the original binary's libgcc
# routines from vanilla FSF gcc-4.4.1 config/arm assembly). An FSF toolchain
# links them from its own libgcc; CODESOURCERY=1 links prebuilt objects.
ifeq ($(CODESOURCERY),1)
FSFLIBGCC_OBJS := \
	fsflibgcc/f_L_arm_cmpdf2.o \
	fsflibgcc/f_L_arm_cmpsf2.o \
	fsflibgcc/f_L_arm_unorddf2.o \
	fsflibgcc/f_L_arm_unordsf2.o \
	fsflibgcc/f_L_divsi3.o \
	fsflibgcc/f_L_udivsi3.o \
	fsflibgcc/f_L_aeabi_ldivmod.o \
	fsflibgcc/f_L_aeabi_uldivmod.o \
	fsflibgcc/f_L_aeabi_lcmp.o \
	fsflibgcc/f_L_aeabi_ulcmp.o \
	fsflibgcc/f_L_dvmd_lnx.o \
	fsflibgcc/f_L_call_via_rX.o \
	fsflibgcc/f_bpabi_c.o
endif

$(TARGET): $(OBJS) $(BUILD)/sacd_read_ko.o $(FSFLIBGCC_OBJS)
	$(LD) $(LDFLAGS) -export-dynamic -o $@ $(FSFLIBGCC_OBJS) $(OBJS) $(BUILD)/sacd_read_ko.o

$(BUILD)/tool/player.o: tool/players.conf

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(if $(findstring bx510_sacd_hud,$<),$(CFLAGS_SACDHUD)) -c -o $@ $(if $(filter lib%,$<),$(BUILDROOT)/$<,$<)

clean:
	rm -rf $(BUILD) $(TARGET)

.PHONY: all clean

# Release pipeline (issues #3/#4): build one ELF from tracked sources
# (direct compilation of tool/install.c + tool/main.c, #line staging for the
# four __FILE__ TUs, GNU crtbegin + glibc-2.9 wrappers from source, pinned
# CodeSourcery libgcc_s.so.1) and run every check against that exact file.
# Host prerequisites are documented in tools/release_build.py.
verify:
	../tools/release_verify.sh

.PHONY: verify
