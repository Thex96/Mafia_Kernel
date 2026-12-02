# Mafia Kernel

Mafia is an x86-64 kernel developed as the foundation for the NobleDuck operating system.

It is maintained as an independent kernel project within Project Chaoyue.

## Current Version

0.1.0

Status: Foundational kernel prototype completed.

## Architecture

- Architecture: x86-64
- Kernel type: Higher-half kernel
- Kernel virtual base: `0xffffffff80000000`
- Bootloader: Limine
- Limine base revision: 5
- Language: C
- Assembly: NASM

## Implemented Features

### Memory Management

- Physical Memory Manager (PMM)
- Virtual Memory Manager (VMM)
- Kernel heap allocator

### CPU and Interrupt Management

- Global Descriptor Table (GDT)
- Task State Segment (TSS)
- Interrupt Descriptor Table (IDT)
- CPU exception handling
- Programmable Interrupt Controller (PIC)
- Advanced Programmable Interrupt Controller (APIC)
- Programmable Interval Timer (PIT)

### Multitasking

- Task and thread management
- Scheduler
- Context switching
- Preemptive scheduling

### User Mode and System Calls

- Ring 3 execution
- System call interface
- Safe return from user mode to kernel mode

### Drivers

- Serial driver
- PS/2 keyboard driver
- ATA PIO driver

### Filesystem

- Virtual Filesystem (VFS)
- FAT16 support
- File creation, writing, and reading

## Tested Functionality

The following functionality has been tested in QEMU:

- Physical memory allocation and stress testing
- Virtual memory mapping and translation
- Kernel heap allocation and integrity
- GDT and TSS initialization
- IDT initialization and interrupt handling
- APIC and PIC initialization
- PIT timer and scheduler operation
- Keyboard driver initialization
- Ring 3 execution and system calls
- ATA PIO sector write/read integrity
- FAT16 filesystem mounting and file read/write integrity

These tests establish a working foundational kernel prototype. They do not imply that all hardware, edge cases, or production workloads are supported.

## Build Environment

The current development environment uses:

- WSL2 with Ubuntu
- x86_64-elf-gcc
- NASM
- GNU Make
- Limine
- QEMU

## Building

Run these commands from the Project Chaoyue root directory.

Build:

```bash
make
```

Inspect the ELF:

```bash
make check
```

Build the bootable test ISO:

```bash
make iso
```

Run in QEMU:

```bash
make run
```

Clean generated files:

```bash
make clean
```

## Project Scope

Mafia is currently a foundational kernel prototype.

It does not yet provide a complete user-facing operating system environment, a finished shell, a complete application ecosystem, or comprehensive hardware support.

NobleDuck is the operating system project intended to build upon Mafia.

## Versioning

Mafia follows its own independent version history.

Kernel releases are maintained separately from NobleDuck releases. A Mafia version update does not automatically require a NobleDuck version update.

## License

License information will be established before the first public release.
