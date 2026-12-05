# Switch build; PC uses CMake. Based on switchbrew's SDL2 example build flow.
.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error Set DEVKITPRO to the devkitPro installation)
endif
export PORTLIBS_PATH ?= $(DEVKITPRO)/portlibs
include $(DEVKITPRO)/libnx/switch_rules

TARGET := hero-road
BUILD := build-switch
APP_TITLE := 勇者之路
ROMFS ?= $(TOPDIR)/assets
export APP_JSON = $(TOPDIR)/packaging/npdm.json
APP_AUTHOR := 无言独上西楼
APP_VERSION := 0.1.0
SDL2_CFLAGS := -I$(PORTLIBS)/include/SDL2 -ftls-model=local-exec -D_REENTRANT
SDL2_LIBS := -L$(PORTLIBS)/lib $(PORTLIBS)/lib/libSDL2.a -fPIE -L$(LIBNX)/lib -lEGL -lstdc++ -lglapi -ldrm_nouveau -lnx -lpthread
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CXXFLAGS = -g -O2 -Wall -Wextra -std=gnu++17 -ffunction-sections -fno-rtti -fno-exceptions -D__SWITCH__ $(ARCH) $(INCLUDE) $(SDL2_CFLAGS)
LDFLAGS = -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(OUTPUT).map
LIBS := $(SDL2_LIBS)

ifneq ($(BUILD),$(notdir $(CURDIR)))
export TOPDIR := $(CURDIR)
export OUTPUT := $(CURDIR)/$(TARGET)
export VPATH := $(CURDIR)/game $(CURDIR)/platform $(CURDIR)/platform/switch
export INCLUDE := -I$(CURDIR) -I$(LIBNX)/include -I$(PORTLIBS)/include
export LIBPATHS := -L$(PORTLIBS)/lib -L$(LIBNX)/lib
export OFILES := battle.o level.o source_scene.o net_protocol.o net_session.o net_transport.o net_lan.o net_rooms.o net_relay.o net_relay_server.o sdl_main.o net_udp.o font.o resource_pack.o host.o
export LD := $(CXX)
export ROMFS := $(abspath $(ROMFS))
export NROFLAGS := --icon=$(TOPDIR)/packaging/icon.jpg --nacp=$(OUTPUT).nacp --romfsdir=$(ROMFS)

.PHONY: all $(BUILD)
all: $(BUILD)
$(BUILD):
	@mkdir -p $@
	@$(MAKE) --no-print-directory -C $@ -f $(CURDIR)/Makefile
else
.PHONY: all
all: $(OUTPUT).nro $(OUTPUT).nso $(OUTPUT).npdm
.PHONY: FORCE
$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp FORCE
$(OUTPUT).npdm: $(APP_JSON)
$(OUTPUT).elf: $(OFILES)
%.o: %.cpp
	@echo CXX $<
	@$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@
-include $(OFILES:.o=.d)
endif
