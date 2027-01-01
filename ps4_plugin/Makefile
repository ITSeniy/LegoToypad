# GoldHEN PRX Plugin Makefile for LegoToypad PS4
# Requires OO_PS4_TOOLCHAIN (OpenOrbis PS4 Toolchain) and GOLDHEN_SDK (GoldHEN_Plugins_SDK).

OUTPUT_PRX   := legotoypad_ps4
BUILD_DIR    := build
BIN_DIR      := bin
TARGET_ELF   := $(BIN_DIR)/$(OUTPUT_PRX).elf
TARGET_OELF  := $(BIN_DIR)/$(OUTPUT_PRX).oelf
TARGET_PRX   := $(BIN_DIR)/$(OUTPUT_PRX).prx

TOOLCHAIN    := $(OO_PS4_TOOLCHAIN)
GH_SDK       := $(GOLDHEN_SDK)

PROJDIR      := source
INCLUDEDIR   := include

LIBS         := -lSceLibcInternal -lGoldHEN_Hook -lkernel -lSceSysmodule

COMMON_FLAGS := --target=x86_64-pc-freebsd12-elf -fPIC -O2 -Wall -Wextra \
                -Wno-unused-parameter -fcolor-diagnostics -D__USE_KLOG__ \
                -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include \
                -I$(GH_SDK)/include -I$(INCLUDEDIR)

CFLAGS       := $(COMMON_FLAGS) -funwind-tables -c
CXXFLAGS     := $(COMMON_FLAGS) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -c
LDFLAGS      := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr \
                -L$(TOOLCHAIN)/lib -L$(GH_SDK) $(LIBS)

CPPFILES     := $(wildcard $(PROJDIR)/*.cpp)
OBJS         := $(patsubst $(PROJDIR)/%.cpp, $(BUILD_DIR)/%.o, $(CPPFILES))

UNAME_S      := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    CC       := /usr/local/opt/llvm/bin/clang
    CXX      := /usr/local/opt/llvm/bin/clang++
    LD       := /usr/local/opt/llvm/bin/ld.lld
    CDIR     := macos
else
    CC       := clang
    CXX      := clang++
    LD       := ld.lld
    CDIR     := linux
endif

.PHONY: all clean

all: $(TARGET_PRX)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

$(BUILD_DIR)/%.o: $(PROJDIR)/%.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $<

$(TARGET_PRX): $(OBJS) | $(BIN_DIR)
	$(LD) $(GH_SDK)/build/crtprx.o $(OBJS) -o $(TARGET_ELF) $(LDFLAGS)
	$(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=$(TARGET_ELF) -out=$(TARGET_OELF) --lib=$(TARGET_PRX) --paid 0x3800000000000011

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)
