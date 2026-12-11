# Wingtip panel (WP4).
#
#   make -C src/panel test        host: build and run the layout/font/scene tests (gcc)
#   make -C src/panel qnx         QNX 8.0 x86_64 with qcc (source ~/qnx800/qnxsdp-env.sh first);
#                                 also copies the binary to build/qnx/panel for platform/wt deploy
#   make -C src/panel all         both
#
# Both builds use -std=c11 -Wall -Wextra -Werror.

ROOT    := $(abspath ../..)
HOSTOUT := $(ROOT)/build/panel
QNXOUT  := $(ROOT)/build/panel-qnx

WARN    := -Wall -Wextra -Wshadow -Wformat=2 -Wstrict-prototypes -Wmissing-prototypes -Werror
PORTABLE := pn_geom.c pn_raster.c pn_font.c pn_scene.c
HEADERS := pn_geom.h pn_raster.h pn_scene.h

CC      ?= cc
QCC     := qcc -Vgcc_ntox86_64

.PHONY: all test qnx clean
all: test qnx

$(HOSTOUT)/test_panel: test_panel.c $(PORTABLE) $(HEADERS) ../../tests/wt_check.h
	@mkdir -p $(HOSTOUT)
	$(CC) -std=c11 -O2 -g $(WARN) -o $@ test_panel.c $(PORTABLE) -lm

test: $(HOSTOUT)/test_panel
	$(HOSTOUT)/test_panel

QNXSRC := panel.c pn_qnx.c $(PORTABLE) ../qnx/wt_rt.c

$(QNXOUT)/panel: $(QNXSRC) $(HEADERS) pn_qnx.h ../qnx/wt_ipc.h ../qnx/wt_rt.h
	@test -n "$(QNX_TARGET)" || { echo "source ~/qnx800/qnxsdp-env.sh first"; exit 1; }
	@mkdir -p $(QNXOUT)
	$(QCC) -std=c11 -D_QNX_SOURCE -O2 -g $(WARN) -I. -I../qnx -I../core -o $@ $(QNXSRC) \
	    -lscreen -lsecpol $(QNX_TARGET)/x86_64/usr/lib/libham.a -lm

qnx: $(QNXOUT)/panel
	@mkdir -p $(ROOT)/build/qnx
	cp $(QNXOUT)/panel $(ROOT)/build/qnx/panel

clean:
	rm -f $(HOSTOUT)/test_panel $(QNXOUT)/panel
