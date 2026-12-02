# Mafia Kernel

Mafia is an independent x86-64 kernel designed to serve as the foundation for operating systems. It is currently used by NobleDuck and is intended to remain reusable by other operating system projects.

Mafia is a kernel, not a complete operating system. It does not use public version numbers.

## What Can You Build With Mafia?

Mafia currently provides the foundations for developing text-based operating systems and running isolated user-mode applications.

Developers can use its existing capabilities to build:

- Text-based operating system environments.
- Custom command-line shells and user-space applications.
- Systems that execute ELF64 user-mode programs.
- Operating systems with isolated processes.
- Systems with kernel and user-space memory separation.
- Systems with FAT16-based file storage.

These are development possibilities enabled by the kernel. Mafia does not include a complete shell, application suite, or finished operating system.

Mafia does not currently support graphical desktop development.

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

## Minimum Tested Memory

The current Mafia implementation has successfully completed its full kernel test suite with 4 MB of configured RAM in QEMU.

At this configuration:

- Mafia boots through the Limine bootloader.
- Physical and virtual memory management tests pass.
- Process management and address-space isolation tests pass.
- Scheduling and preemption tests pass.
- Ring 3 execution, system calls, and fault-isolation tests pass.
- ATA storage and FAT16 filesystem tests pass.
- User-process filesystem integration tests pass.

4 MB is the lowest successfully tested RAM configuration for the current kernel and its complete test workload.

This is a tested configuration, not a proven universal minimum for every machine or bootloader. At 2 MB, Limine failed while allocating memory to load the kernel executable, before Mafia's entry point was reached.

This requirement applies to Mafia's current kernel implementation. Operating systems using Mafia may require additional memory for their own services, applications, and user interfaces.

## Current Limitations

The current implementation does not provide:

- Graphical user interface infrastructure.
- Window management or desktop compositing.
- Mouse input support.
- GPU drivers or hardware acceleration.
- Networking.
- USB device support.
- Audio support.
- A complete user-space application environment.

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

Mafia can be built independently of any operating system project.

### Requirements

- `x86_64-elf-gcc`
- NASM
- GNU Make
- `x86_64-elf-readelf`
- `file`

### Build Commands

Run these commands from the Mafia repository root:

```bash
make
make check
make clean
```

The standalone build produces:

```text
build/mafia.elf
```

The output is a kernel ELF executable. The standalone build does not create a bootable ISO or include a complete operating system.

A bootloader and an operating system integration layer are required to turn the kernel into a bootable OS image.

## Development Status

Mafia is an actively developed kernel project. Its capabilities, hardware support, and interfaces will expand as development progresses.
