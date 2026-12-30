# SPDX-License-Identifier: ISC
# overlay-inator (kaihen-overlay): standalone IPC-to-.notify bridge and app
# registry plugin for Switch 2 (kaiHEN 1.0.0+ / okaihen) alongside upstream
# Ultrahand-Overlay v2.7.0+ and ppkantorski/nx-ovlloader v2.1.0+.
#
#   make        builds both build/kaihen-overlay.nso and build/kaihen-overlay.nro
#   make nso    builds standalone kaiHEN plugin (.nso)
#   make nro    builds plugin-host dynamic module (.nro)
#   make test   runs host-side ASan + UBSan unit tests
#   make clean  removes build/
DEVKITPRO ?= /opt/devkitpro
LIBOUNCE ?= $(DEVKITPRO)/libounce

# Resolve libokaihen automatically: local sibling checkout, third_party/, or installed portlibs.
ifeq ($(origin KAIHEN_DIR), undefined)
  ifneq ($(wildcard ../libokaihen/include/kaihen/overlay.h),)
    KAIHEN_DIR := ../libokaihen
  else ifneq ($(wildcard third_party/libokaihen/include/kaihen/overlay.h),)
    KAIHEN_DIR := third_party/libokaihen
  else
    KAIHEN_DIR := $(DEVKITPRO)/portlibs/switch2
  endif
endif

KAIHEN_INCLUDE := $(KAIHEN_DIR)/include
KAIHEN_LIBDIR  := $(if $(wildcard $(KAIHEN_DIR)/build/libkaihen_plugin.a),$(KAIHEN_DIR)/build,$(KAIHEN_DIR)/lib)
KAIHEN_SPECS   := $(if $(wildcard $(KAIHEN_DIR)/kaihen_nro.specs),$(KAIHEN_DIR)/kaihen_nro.specs,$(KAIHEN_LIBDIR)/kaihen_nro.specs)
KAIHEN_SRC     := $(KAIHEN_DIR)/source

include $(LIBOUNCE)/switch2_cpu.mk

PREFIX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
OUT := build
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
CXXFLAGS := $(ARCH) -std=gnu++20 -O2 -Wall -Wextra -Werror \
    -Wno-missing-field-initializers -fno-exceptions -fno-rtti \
    -ffunction-sections -fdata-sections -MMD -MP \
    -D__SWITCH__ -D__SWITCH2__ \
    -I$(KAIHEN_INCLUDE) -I$(LIBOUNCE)/include -Isource
CFLAGS := $(ARCH) -std=gnu11 -O2 -Wall -Wextra -Werror \
    -ffunction-sections -fdata-sections -MMD -MP \
    -D__SWITCH__ -D__SWITCH2__ \
    -I$(KAIHEN_INCLUDE) -I$(LIBOUNCE)/include

all: nso nro
nso: $(OUT)/kaihen-overlay.nso
nro: $(OUT)/kaihen-overlay.nro

$(OUT):
	mkdir -p $@

$(OUT)/switch.specs: $(LIBOUNCE)/switch.specs | $(OUT)
	sed 's|%:getenv(DEVKITPRO /lib\(nx\|ounce\)/switch.ld)|$(abspath $(LIBOUNCE))/switch.ld|' $< > $@

$(OUT)/kaihen_nro.specs: $(KAIHEN_SPECS) | $(OUT)
	sed 's|%:getenv(DEVKITPRO /libounce/switch.ld)|$(abspath $(LIBOUNCE))/switch.ld|' $< > $@

$(OUT)/overlay_service.o: source/overlay_service.cpp source/overlay_service.hpp | $(OUT)
	$(PREFIX)g++ $(CXXFLAGS) -c $< -o $@

$(OUT)/main_nso.o: source/main_nso.cpp source/overlay_service.hpp | $(OUT)
	$(PREFIX)g++ $(CXXFLAGS) -c $< -o $@

$(OUT)/main_nro.o: source/main_nro.cpp source/overlay_service.hpp | $(OUT)
	$(PREFIX)g++ $(CXXFLAGS) -c $< -o $@

$(OUT)/plugin_settings.o: $(KAIHEN_SRC)/plugin_settings.c | $(OUT)
	$(PREFIX)gcc $(CFLAGS) -c $< -o $@

# Standalone .nso links libkaihen_plugin.a (which already includes plugin_settings.o).
$(OUT)/kaihen-overlay.nso.elf: $(OUT)/main_nso.o $(OUT)/overlay_service.o $(OUT)/switch.specs
	$(PREFIX)g++ $(ARCH) -specs=$(OUT)/switch.specs -Wl,--gc-sections \
	    $(OUT)/main_nso.o $(OUT)/overlay_service.o \
	    -L$(KAIHEN_LIBDIR) -lkaihen_plugin \
	    -L$(LIBOUNCE)/lib -lounce_core -o $@

$(OUT)/kaihen-overlay.nso: $(OUT)/kaihen-overlay.nso.elf
	$(DEVKITPRO)/tools/bin/elf2nso $< $@

# Dynamic .nro module for plugin-host.nso.
$(OUT)/kaihen-overlay.nro.elf: $(OUT)/main_nro.o $(OUT)/overlay_service.o $(OUT)/plugin_settings.o $(OUT)/kaihen_nro.specs
	$(PREFIX)g++ $(ARCH) -specs=$(OUT)/kaihen_nro.specs -Wl,--gc-sections \
	    $(OUT)/main_nro.o $(OUT)/overlay_service.o $(OUT)/plugin_settings.o \
	    -L$(KAIHEN_LIBDIR) -lkaihen_nro -lgcc -o $@

$(OUT)/kaihen-overlay.nro: $(OUT)/kaihen-overlay.nro.elf
	$(DEVKITPRO)/tools/bin/elf2nro $< $@

test: | $(OUT)
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
	    -I$(KAIHEN_INCLUDE) -Itests/host -I$(LIBOUNCE)/include \
	    -c $(KAIHEN_SRC)/plugin_settings.c -o $(OUT)/plugin_settings.host.o
	$(CXX) -std=gnu++20 -O2 -Wall -Wextra -Werror -Wno-missing-field-initializers \
	    -fsanitize=address,undefined -fno-sanitize=alignment \
	    -DKAIHEN_OVERLAY_HOST_TEST \
	    -I$(KAIHEN_INCLUDE) -Itests/host -I$(LIBOUNCE)/include -Isource \
	    source/overlay_service.cpp tests/overlay_service_test.cpp $(OUT)/plugin_settings.host.o \
	    -o $(OUT)/overlay_service_test
	./$(OUT)/overlay_service_test

clean:
	rm -rf $(OUT)

-include $(wildcard $(OUT)/*.d)
.PHONY: all nso nro test clean
