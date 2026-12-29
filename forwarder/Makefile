# Builds the small program inside the HOME Menu shortcut: $(OUT)/main and $(OUT)/main.npdm.
HERE	:=	$(dir $(lastword $(MAKEFILE_LIST)))

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif
include $(DEVKITPRO)/libnx/switch_rules

BUILD	?=	build
OUT	?=	$(BUILD)
ARCH	:=	-march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS	:=	-Wall -O2 -ffunction-sections $(ARCH) -D__SWITCH__ -DVERSION=\"v2.4.5\" -I$(LIBNX)/include
LDFLAGS	:=	-specs=$(LIBNX)/switch.specs $(ARCH) -Wl,-wrap,exit

all: $(OUT)/main $(OUT)/main.npdm $(OUT)/LICENSE.md

$(OUT)/LICENSE.md: $(HERE)LICENSE.md
	@mkdir -p $(OUT)
	@cp $< $@

$(OUT)/main: $(BUILD)/loader.elf
	@mkdir -p $(OUT)
	@elf2nso $< $@

$(OUT)/main.npdm: $(HERE)forwarder.json
	@mkdir -p $(OUT)
	@npdmtool $< $@

$(BUILD)/loader.elf: $(HERE)source/main.c $(HERE)source/trampoline.s
	@mkdir -p $(BUILD)
	@$(CC) $(CFLAGS) -c $(HERE)source/main.c -o $(BUILD)/main.o
	@$(CC) $(ARCH) -x assembler-with-cpp -c $(HERE)source/trampoline.s -o $(BUILD)/trampoline.o
	@$(CC) $(LDFLAGS) $(BUILD)/main.o $(BUILD)/trampoline.o -L$(LIBNX)/lib -lnx -o $@
	@echo built ... HOME Menu shortcut loader

.PHONY: all
