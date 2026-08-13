# SPDX-License-Identifier: GPL-2.0
# Build the XDP driver test tools.
#
# Dependencies (Debian/Raspberry Pi OS):
#   apt install clang libbpf-dev libxdp-dev linux-libc-dev
# Runtime on the DUT additionally: xdp-tools ethtool

CC ?= cc
CLANG ?= clang
CFLAGS ?= -O2 -g -Wall -Wextra
# -target bpf drops the multiarch include path that provides <asm/...>
MULTIARCH := $(shell $(CC) -dumpmachine)
BPF_CFLAGS := -O2 -g -Wall -target bpf -I/usr/include/$(MULTIARCH)

BPF_OBJS := bpf/xdp_pass.bpf.o bpf/xdp_drop.bpf.o \
            bpf/xdp_echo.bpf.o bpf/xdp_xsk.bpf.o bpf/xdp_redirect_self.bpf.o
TOOLS := frametest xsk_echo redirect_self

all: $(BPF_OBJS) $(TOOLS)

bpf/%.bpf.o: bpf/%.bpf.c
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

frametest: src/frametest.c
	$(CC) $(CFLAGS) -o $@ $<

xsk_echo: src/xsk_echo.c
	$(CC) $(CFLAGS) -o $@ $< -lxdp -lbpf

redirect_self: src/redirect_self.c
	$(CC) $(CFLAGS) -o $@ $< -lbpf

clean:
	rm -f $(BPF_OBJS) $(TOOLS)

.PHONY: all clean
