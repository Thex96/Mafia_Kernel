# ==========================================
# Mafia Kernel - Standalone Build
# ==========================================

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

# Toolchain
CC      := x86_64-elf-gcc
AS      := nasm
READELF := x86_64-elf-readelf

# Build output is local to Mafia; override with BUILD_DIR=... if needed.
BUILD_DIR ?= build
TARGET := $(BUILD_DIR)/mafia.elf

# Kernel sources and objects
SOURCES := $(shell find src -type f -name '*.c' -print)
ASM_SOURCES := $(shell find src -type f -name '*.asm' -print)

C_OBJECTS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
ASM_OBJECTS := $(patsubst src/%.asm,$(BUILD_DIR)/%.o,$(ASM_SOURCES))
OBJECTS := $(C_OBJECTS) $(ASM_OBJECTS)
DEPS := $(C_OBJECTS:.o=.d)

# Compiler flags (kept aligned with the Chaoyue integration build)
CFLAGS := \
	-std=gnu11 \
	-ffreestanding \
	-fno-stack-protector \
	-fno-pic \
	-fno-pie \
	-mno-red-zone \
	-mgeneral-regs-only \
	-mcmodel=kernel \
	-Wall -Wextra \
	-MMD -MP \
	-I include

LDFLAGS := \
	-T linker/linker.ld \
	-nostdlib \
	-static \
	-no-pie \
	-Wl,--build-id=none

.PHONY: all
all: $(TARGET)

$(BUILD_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.asm
	@mkdir -p $(dir $@)
	$(AS) -f elf64 $< -o $@

$(TARGET): $(OBJECTS) linker/linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) $(OBJECTS) -o $@

.PHONY: check
check: $(TARGET)
	file $(TARGET)
	$(READELF) -h $(TARGET)
	$(READELF) -l $(TARGET)

.PHONY: clean
clean:
	rm -rf $(BUILD_DIR)

-include $(DEPS)
