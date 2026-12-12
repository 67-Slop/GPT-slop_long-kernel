base := build/media
src := $(base)/src
js := $(base)/quickjs
ff := $(src)/ffmpeg-8.1.4
tls := $(src)/mbedtls-3.6.8
ip := $(src)/lwip-STABLE-2_2_1_RELEASE/src
toolroot := $(if $(wildcard build/cross/root/usr/bin/riscv64-unknown-elf-gcc),$(abspath build/cross/root/usr),/usr)
pico := $(toolroot)/lib/picolibc/riscv64-unknown-elf
cross := $(toolroot)/bin/riscv64-unknown-elf-
CC := $(cross)gcc
CFLAGS := -O3 -march=rv64gc -mabi=lp64d -mcmodel=medany -ffunction-sections -fdata-sections -std=gnu11 -Wall -Wextra
CPPFLAGS := -isystem $(pico)/include -Imedia -isystem $(js) -I$(base)/include -I$(src) -I$(ip)/include -I$(ff) -I$(tls)/include -DMBEDTLS_USER_CONFIG_FILE='"tls_config.h"'
lwip := $(wildcard $(ip)/core/*.c $(ip)/core/ipv4/*.c) $(ip)/netif/ethernet.c
objects := $(patsubst %.c,$(base)/%.o,$(notdir $(lwip) $(wildcard media/*.c)))
objects += $(base)/dom.o $(addprefix $(js)/,quickjs.o libregexp.o libunicode.o cutils.o dtoa.o)
vpath %.c media $(ip)/core $(ip)/core/ipv4 $(ip)/netif
libs := $(ff)/libavformat/libavformat.a $(ff)/libavcodec/libavcodec.a $(ff)/libswresample/libswresample.a $(ff)/libavutil/libavutil.a \
        $(tls)/library/libmbedtls.a $(tls)/library/libmbedx509.a $(tls)/library/libmbedcrypto.a \
        $(pico)/lib/libm.a $(pico)/lib/libc.a $(shell $(CC) -print-libgcc-file-name)
.DEFAULT_GOAL := link
.PHONY: link
link: $(base)/platform/kernel.ld

$(base)/platform/kernel.ld: media/kernel.ld media/Makefile $(objects) $(base)/font.o $(base)/certs.o $(libs)
	@mkdir -p "$(@D)"
	{ cat "$<"; echo 'GROUP($(objects) $(base)/font.o $(base)/certs.o $(libs))'; } > "$@"

$(js)/%.o: $(js)/%.c $(js)/.ready
	$(CC) $(CPPFLAGS) $(CFLAGS) -O2 -fwrapv -DNDEBUG -w -include malloc.h -include alloca.h -include errno.h -DCONFIG_VERSION='"2025-09-13"' -c $< -o $@

$(base)/dom.o: media/dom.js
	printf '.section .rodata.dom,"a"\n.globl dom_js\ndom_js:\n.incbin "$<"\n.byte 0\n' | $(CC) -march=rv64gc -mabi=lp64d -x assembler -c -o "$@" -

$(base)/%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(base)/certs.o: /etc/ssl/certs/ca-certificates.crt
	printf '.section .rodata.certs,"a"\n.globl roots\nroots:\n.incbin "$<"\n.byte 0\n' | $(CC) -march=rv64gc -mabi=lp64d -x assembler -c -o "$@" -

-include $(objects:.o=.d)

$(base)/font.bin: media/font.py
	python3 "$<" "$@"

$(base)/font.o: $(base)/font.bin
	printf '.section .rodata.font,"a"\n.balign 4\n.globl font\nfont:\n.incbin "$<"\n' | $(CC) -march=rv64gc -mabi=lp64d -x assembler -c -o "$@" -
