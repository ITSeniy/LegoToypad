# GoldHEN PRX Plugin Makefile for LegoToypad PS4
# Requires OO_PS4_TOOLCHAIN (OpenOrbis PS4 Toolchain), GOLDHEN_SDK (GoldHEN_Plugins_SDK), and python3 + Pillow.

OUTPUT_PRX   := legotoypad_ps4
BUILD_DIR    := build
BIN_DIR      := bin
GEN_DIR      := generated
TARGET_ELF   := $(BIN_DIR)/$(OUTPUT_PRX).elf
TARGET_OELF  := $(BIN_DIR)/$(OUTPUT_PRX).oelf
TARGET_PRX   := $(BIN_DIR)/$(OUTPUT_PRX).prx
ASSETS_PAK   := $(BIN_DIR)/assets.pak

TOOLCHAIN    := $(OO_PS4_TOOLCHAIN)
GH_SDK       := $(GOLDHEN_SDK)

PROJDIR      := source
INCLUDEDIR   := include
PYTHON       ?= python3

LIBS         := -lSceLibcInternal -lGoldHEN_Hook -lkernel -lSceSysmodule

COMMON_FLAGS := --target=x86_64-pc-freebsd12-elf -fPIC -O2 -Wall -Wextra \
                -Wno-unused-parameter -fcolor-diagnostics -D__USE_KLOG__ \
                -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include \
                -I$(GH_SDK)/include -I$(INCLUDEDIR) -I$(GEN_DIR)

CFLAGS       := $(COMMON_FLAGS) -funwind-tables -c
CXXFLAGS     := $(COMMON_FLAGS) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -c
LDFLAGS      := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr \
                -L$(TOOLCHAIN)/lib -L$(GH_SDK) $(LIBS)

CPPFILES     := $(wildcard $(PROJDIR)/*.cpp)
GEN_CPP      := $(GEN_DIR)/ps4_catalog.cpp
GEN_H        := $(GEN_DIR)/ps4_catalog.h
GEN_ASSET_H  := $(GEN_DIR)/ps4_asset_ids.h
OBJS         := $(patsubst $(PROJDIR)/%.cpp, $(BUILD_DIR)/%.o, $(CPPFILES)) $(BUILD_DIR)/ps4_catalog.o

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

.PHONY: all clean catalog assets

all: catalog assets $(TARGET_PRX)

catalog: $(GEN_H) $(GEN_CPP)

assets: $(ASSETS_PAK) $(GEN_ASSET_H)

$(GEN_H) $(GEN_CPP): generate_ps4_catalog.py
	$(PYTHON) generate_ps4_catalog.py --root .. --out $(GEN_DIR)

$(ASSETS_PAK) $(GEN_ASSET_H): generate_ps4_assets.py generate_ps4_catalog.py | $(BIN_DIR)
	$(PYTHON) generate_ps4_assets.py --root .. --out-pak $(ASSETS_PAK) --out-header $(GEN_ASSET_H)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

$(BUILD_DIR)/%.o: $(PROJDIR)/%.cpp $(GEN_H) $(GEN_ASSET_H) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $<

$(BUILD_DIR)/ps4_catalog.o: $(GEN_CPP) $(GEN_H) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $<

$(TARGET_PRX): $(OBJS) | $(BIN_DIR)
	$(LD) $(GH_SDK)/build/crtprx.o $(OBJS) -o $(TARGET_ELF) $(LDFLAGS)
	$(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=$(TARGET_ELF) -out=$(TARGET_OELF) --lib=$(TARGET_PRX) --paid 0x3800000000000011

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR) $(GEN_DIR)
