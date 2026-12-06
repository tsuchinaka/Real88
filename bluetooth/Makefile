# RealtekBluetoothFirmware — build with Xcode Command Line Tools
SDKROOT := $(shell xcrun --sdk macosx --show-sdk-path)
CXX     := $(shell xcrun --find clang++)
CC      := $(shell xcrun --find clang)

KEXT    = RealtekBluetoothFirmware.kext
BUNDLE  = $(KEXT)/Contents
BINARY  = $(BUNDLE)/MacOS/RealtekBluetoothFirmware
SRCDIR  = RealtekBluetoothFirmware

SRCS    = $(SRCDIR)/RealtekBluetoothFirmware.cpp \
          $(SRCDIR)/BtRtl.cpp \
          $(SRCDIR)/RtlBluetoothOps.cpp \
          $(SRCDIR)/USBDeviceController.cpp \
          $(SRCDIR)/FwRtl.cpp
OBJS    = $(SRCS:.cpp=.o) kmod_info.o

COMMON  = -arch x86_64 \
          -isysroot $(SDKROOT) \
          -mmacosx-version-min=12.0 \
          -mkernel \
          -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
          -I$(SDKROOT)/System/Library/Frameworks/Kernel.framework/Headers \
          -I$(SRCDIR) \
          -O2 -Wall -Wno-unused-parameter -Wno-unused-variable

CXXFLAGS = $(COMMON) -std=gnu++14 -fno-exceptions -fno-rtti -fapple-kext
CFLAGS   = $(COMMON)

LDFLAGS  = -arch x86_64 \
           -isysroot $(SDKROOT) \
           -mmacosx-version-min=12.0 \
           -fapple-kext \
           -Xlinker -kext \
           -nostdlib \
           -lkmodc++ \
           -lkmod \
           -lcc_kext

.PHONY: all clean

all: $(BINARY)
	@codesign --force --sign - $(KEXT) 2>/dev/null || true
	@echo ">>> Built $(KEXT)"
	@nm -arch x86_64 $(BINARY) | grep -E "_kmod_info" || echo "!!! _kmod_info MISSING"

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

kmod_info.o: kmod_info.c
	$(CC) $(CFLAGS) -c -o $@ kmod_info.c

$(BINARY): $(OBJS) $(SRCDIR)/Info.plist
	@mkdir -p $(BUNDLE)/MacOS
	cp $(SRCDIR)/Info.plist $(BUNDLE)/Info.plist
	$(CXX) $(LDFLAGS) -o $@ $(OBJS)
	@file $@

clean:
	rm -rf $(KEXT) $(OBJS)
