# Mafia Kernel

Mafia is an independent x86-64 kernel developed as part of Project Chaoyue. It is designed to serve as the kernel foundation for NobleDuck and other operating system projects.

Mafia does not use public version numbers. Its development is independent of NobleDuck.

## What Can You Build With Mafia?

Mafia currently provides the foundations for developing text-based operating systems and running isolated user-mode applications.

With its current capabilities, developers can experiment with building:

- Text-based operating systems.
- Command-line environments and shells.
- User-mode ELF64 applications.
- Operating systems with isolated processes.
- Systems with kernel and user-space memory separation.
- Systems with FAT16-based file storage.

Mafia does not currently support building a graphical desktop environment.

## Current Capabilities

The following capabilities have been implemented and tested:

- Limine boot protocol adapter and boot-information interface.
- Physical and virtual memory management.
- Independent address spaces and kernel heap.
- CPU descriptor tables and interrupt handling.
- Timer support and preemptive task scheduling.
- Kernel and user-mode execution.
- ELF64 executable loading.
- Process management and system calls.
- User-process fault isolation and deferred cleanup.
- Serial output and basic PS/2 keyboard input.
- ATA PIO storage and block-device abstraction.
- Virtual filesystem with FAT16 file and directory operations.
- Framebuffer-based text console with scrolling.
- Kernel panic and exception diagnostics.

These capabilities are foundational. They do not imply comprehensive hardware support or production readiness.

## Current Limitations

The current implementation does not provide:

- Graphical user interface infrastructure.
- Window management or desktop compositing.
- Mouse input support.
- GPU drivers or hardware acceleration.
- Networking.
- USB device support.
- Audio support.
- A complete graphical application environment.

Framebuffer support currently provides text rendering, not a complete graphics subsystem.

## Future Development

Potential areas of future development include:

- Graphics and display management.
- Mouse and advanced input support.
- Window management infrastructure.
- Networking and network drivers.
- USB device support.
- Audio support.
- Additional filesystem implementations.
- Expanded hardware and driver support.
- Advanced process and memory management.

These are development goals, not currently available features.

## Standalone Build

Mafia can be built independently of NobleDuck.

From the Project Chaoyue workspace root:

```bash
make -C Mafia
make -C Mafia check
make -C Mafia clean
```

The standalone build produces:

```text
Mafia/build/mafia.elf
```

It does not create an operating system ISO or depend on NobleDuck's packaging process.

### Requirements

- x86_64-elf-gcc
- NASM
- GNU Make
- x86_64-elf-readelf
- file

## NobleDuck Integration

NobleDuck is a separate operating system project that uses Mafia as its kernel.

The integrated development build is currently managed from the Project Chaoyue workspace root:

```bash
make
make check
make iso
make run
make clean
```

This integration build packages Mafia with the NobleDuck boot configuration and Limine bootloader to produce a test ISO.

The current ISO is a kernel development and testing image, not a completed NobleDuck operating system.

## Project Structure

Mafia is maintained independently so that other operating systems can use it without depending on NobleDuck.

The kernel's boot-information interface is designed to separate generic kernel functionality from bootloader-specific information.

## Development Status

Mafia is an actively developed kernel project. Its capabilities, hardware support, and interfaces will expand as development progresses.
