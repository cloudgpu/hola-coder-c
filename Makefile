# Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
# SPDX-License-Identifier: GPL-3.0

VERSION ?= $(shell cat VERSION 2>/dev/null || echo 0.0.0)
HOLA_CORE_ABI_VERSION ?= 1
include build-id.mk
export VERSION HOLA_CORE_ABI_VERSION HOLA_BUILD_ID

PREFIX     ?= /usr/local
BINDIR     ?= $(PREFIX)/bin
LIBDIR     ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
PLUGINDIR  ?= $(PREFIX)/lib/hola/plugins
DATADIR    ?= $(PREFIX)/share/hola

CODER := foundation_apps/hola-coder

.PHONY: all core host coder install uninstall clean

all: coder

core:
	$(MAKE) -C hola_core

host: core
	$(MAKE) -C hola_host

coder: host
	$(MAKE) -C $(CODER) VERSION=$(VERSION)

install: all
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(LIBDIR) $(DESTDIR)$(INCLUDEDIR)/hola $(DESTDIR)$(PLUGINDIR)
	install -m 0755 $(CODER)/bin/hola-coder $(DESTDIR)$(BINDIR)/hola-coder
	if [ -f $(CODER)/bin/hola-laya-setup ]; then \
		install -m 0755 $(CODER)/bin/hola-laya-setup $(DESTDIR)$(BINDIR)/hola-laya-setup; \
		install -d $(DESTDIR)$(DATADIR)/laya; \
		install -m 0644 $(CODER)/laya/LICENSE-laya-model.txt $(CODER)/laya/NOTICE-laya-model.txt $(DESTDIR)$(DATADIR)/laya/; \
	fi
	install -m 0644 hola_core/bin/libhola.so $(DESTDIR)$(LIBDIR)/libhola.so
	install -m 0644 hola_core/bin/libhola.a $(DESTDIR)$(LIBDIR)/libhola.a
	install -m 0644 hola_core/include/hola/*.h $(DESTDIR)$(INCLUDEDIR)/hola/
	for p in $(CODER)/plugins/*.so; do \
		[ -f "$$p" ] && install -m 0755 "$$p" $(DESTDIR)$(PLUGINDIR)/; \
	done; true

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/hola-coder $(DESTDIR)$(BINDIR)/hola-laya-setup
	rm -f $(DESTDIR)$(LIBDIR)/libhola.so $(DESTDIR)$(LIBDIR)/libhola.a
	rm -rf $(DESTDIR)$(INCLUDEDIR)/hola $(DESTDIR)$(PLUGINDIR) $(DESTDIR)$(DATADIR)/laya

clean:
	$(MAKE) -C $(CODER) clean
	$(MAKE) -C hola_host clean
	$(MAKE) -C hola_core clean
	rm -f .build-id
