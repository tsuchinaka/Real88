# Real88BLE — Lilu companion enabling BLE Extended Advertising on Realtek RTL8822CE
SDKROOT     := $(shell xcrun --sdk macosx --show-sdk-path)
CXX         := $(shell xcrun --find clang++)
LD          := $(shell xcrun --find ld)
STRIP       := $(shell xcrun --find strip)
NM          := $(shell xcrun --find nm)

MACKERNEL   ?= ../../MacKernelSDK
LILU_RES    ?= ../../Lilu.kext/Contents/Resources

NAME         = Real88BLE
VERSION      = 0.1.0
KEXT         = $(NAME).kext
BUNDLE       = $(KEXT)/Contents
BINARY       = $(BUNDLE)/MacOS/$(NAME)

CXXFLAGS     = -arch x86_64 -std=c++17 -O2 -g \
               -fapple-kext -fno-exceptions -fno-rtti -fno-stack-protector \
               -fno-builtin -fno-asynchronous-unwind-tables -mno-red-zone \
               -nostdinc -DKERNEL -DKERNEL_PRIVATE -D__APPLE__ -D__MACH__ \
               -mmacosx-version-min=10.6 -DAPPLE_KEXT_ASSERTIONS=1 \
               -DDRIVER_PRIVATE -DAPPLE -DNeXT -fno-common -fno-non-call-exceptions \
               -I$(MACKERNEL)/Headers -I$(LILU_RES) -I. \
               -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations \
               -Wno-vla -Wno-ossharedptr-misuse \
               -DPRODUCT_NAME=$(NAME) -DMODULE_VERSION=$(VERSION)

OBJS         = Real88BLE.o plugin_start.o

.PHONY: all clean test

all: $(BINARY)
	@codesign --force --sign - $(KEXT) 2>/dev/null || true
	@echo ">>> Built $(KEXT)"
	@$(NM) $(BINARY) | grep -E "_kmod_info" || echo "!!! _kmod_info MISSING"

Real88BLE.o: Real88BLE.cpp Real88BLEModel.hpp Real88BLEHci.hpp Real88BLEDaemonPatches.hpp Real88BLEVerify.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

plugin_start.o: $(LILU_RES)/Library/plugin_start.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BINARY): $(OBJS) Info.plist
	@mkdir -p $(BUNDLE)/MacOS
	cp Info.plist $(BUNDLE)/Info.plist
	$(LD) -arch x86_64 -kext -undefined dynamic_lookup -no_fixup_chains -macos_version_min 10.6 \
		-o $@ $(OBJS) $(MACKERNEL)/Library/x86_64/libkmod.a
	@$(STRIP) -S $@
	@file $@

test:
	$(CXX) -isysroot $(SDKROOT) -std=c++17 -O2 -Wall -Wextra -fsanitize=address,undefined tests/test_real88_ble_model.cpp -o /tmp/test_real88_ble_model
	/tmp/test_real88_ble_model

clean:
	rm -rf $(KEXT) $(OBJS)
