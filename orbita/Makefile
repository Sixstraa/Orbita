include $(DEVKITPRO)/libnx/switch_rules
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
PKG := $(DEVKITPRO)/portlibs/switch/bin/aarch64-none-elf-pkg-config
CXXFLAGS := -O2 -std=gnu++17 -Wall $(ARCH) -D__SWITCH__ -I$(LIBNX)/include $(shell $(PKG) --cflags SDL2_image SDL2_ttf sdl2)
LIBS := $(shell $(PKG) --libs SDL2_image SDL2_ttf sdl2) -L$(LIBNX)/lib -lnx

orbita.nro: orbita.elf orbita.nacp
$\telf2nro orbita.elf $@ --nacp=orbita.nacp
orbita.elf: main.cpp core.hpp
$\t$(CXX) $(CXXFLAGS) -specs=$(LIBNX)/switch.specs $(ARCH) main.cpp $(LIBS) -o $@
orbita.nacp:
$\tnacptool --create "Orbita" "Sixstra" "1.0.0" $@
clean:
$\trm -f orbita.nro orbita.elf orbita.nacp
