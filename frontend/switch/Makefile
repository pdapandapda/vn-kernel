# vnrun launcher NRO for Nintendo Switch (devkitA64 + libnx + SDL3-Switch).
DEVKITPRO ?= /opt/devkitpro
export DEVKITPRO
DEVKITA64 ?= $(DEVKITPRO)/devkitA64
PORTLIBS  ?= $(DEVKITPRO)/portlibs/switch
PKG_CONFIG ?= $(PORTLIBS)/bin/aarch64-none-elf-pkg-config

TARGET := vnrun_switch
BUILD := build
ROMFS := romfs
CC := $(DEVKITA64)/bin/aarch64-none-elf-gcc
CXX := $(DEVKITA64)/bin/aarch64-none-elf-g++
ELF2NRO := $(DEVKITPRO)/tools/bin/elf2nro
NACPTOOL := $(DEVKITPRO)/tools/bin/nacptool

CFLAGS_COMMON := -O2 -g -Wall -Wextra -march=armv8-a+crc+crypto -mtune=cortex-a57 \
	-mtp=soft -fPIE -ffunction-sections -fdata-sections -D__SWITCH__
CXXFLAGS := -std=gnu++17 $(CFLAGS_COMMON) -I$(DEVKITPRO)/libnx/include \
	-I$(PORTLIBS)/include -I$(PORTLIBS)/include/freetype2 -I$(PORTLIBS)/include/harfbuzz \
	$(shell PKG_CONFIG_LIBDIR=$(PORTLIBS)/lib/pkgconfig $(PKG_CONFIG) --cflags sdl3-ttf sdl3)
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 \
	-mtp=soft -fPIE -Wl,--gc-sections -Wl,-Map,$(TARGET).map \
	-L$(PORTLIBS)/lib -L$(DEVKITPRO)/libnx/lib
LDLIBS := $(shell PKG_CONFIG_LIBDIR=$(PORTLIBS)/lib/pkgconfig $(PKG_CONFIG) --libs sdl3-ttf sdl3) \
	-lnx -lglapi -lEGL -ldrm_nouveau -lvulkan -lzstd -lexpat -lnx -lm

FONT := ../../kernels/krkr/Res/DroidSansFallback.ttf
ICON := ../../kernels/krkr/icon_nx.jpg

.PHONY: all clean
all: $(TARGET).nro

$(BUILD) $(ROMFS):
	mkdir -p $@

$(BUILD)/vnrun_switch.o: vnrun_switch.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(TARGET).elf: $(BUILD)/vnrun_switch.o | $(BUILD)
	$(CXX) $(LDFLAGS) $< $(LDLIBS) -o $@

$(ROMFS)/DroidSansFallback.ttf: $(FONT) | $(ROMFS)
	cp -f $< $@

$(TARGET).nacp: | $(BUILD)
	$(NACPTOOL) --create "vnrun" "pdapanda" "0.1.0" $@ --titleid=0100A11C5EEE0001

$(TARGET).nro: $(TARGET).elf $(TARGET).nacp $(ROMFS)/DroidSansFallback.ttf
	$(ELF2NRO) $< $@ --nacp=$(TARGET).nacp --icon=$(ICON) --romfsdir=$(ROMFS)
	@ls -lh $@

clean:
	rm -rf $(BUILD) $(ROMFS) $(TARGET).elf $(TARGET).map $(TARGET).nacp $(TARGET).nro

-include $(BUILD)/vnrun_switch.d
