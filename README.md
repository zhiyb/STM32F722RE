# STM32F722RE
STM32F722RE experimentation project

Zig version: 0.17.1

This `dprobe_stm32` branch adds a USB DFU bootloader for the STM32F072CB
on the dprobe board: see [STM32F072CB (dprobe) bootloader](#stm32f072cb-dprobe-bootloader).
Everything after that section describes the original STM32F722RE images.

## STM32F072CB (dprobe) bootloader

A single image, `bl_usb_f072`, from `src/boot_f072.c` and the shared USB /
DFU / UF2 code (built with `-DSTM32F072xx -DBOOTLOADER -DBOOTLOADER_USB`).
The application it loads is the dprobe firmware (`fw/` in the dprobe
repository).

### Build and flash

```
zig build --release=small     # zig-out/bl_usb_f072.bin (~6 KB)
```

Any release mode builds the F072 image with `-Os` (it must fit in 8 KB);
a plain `zig build` builds it unoptimized (not meant for flashing). Flash
it over SWD to
0x08000000, e.g.:

```
openocd -f <probe-cfg> -f target/stm32f0x.cfg -c init -c halt \
    -c "program zig-out/bl_usb_f072.bin 0x08000000 verify" -c "reset run" -c shutdown
```

The application and its saved settings are not touched.

### Memory map

| Region | Address | Usage |
| --- | --- | --- |
| Flash 0x08000000-0x08001FFF | 8 KB | Bootloader |
| Flash 0x08002000-0x0801F7FF | 118 KB | Application (vector table at 0x08002000) |
| Flash 0x0801F800-0x0801FFFF | 2 KB | Application settings (header modes etc.) |
| RAM 0x20003FF0 | 4 B | DFU request word (`__dfu_magic`); initial SP below it |

Erase granularity is one 2 KB page.

### Boot flow

After every reset the bootloader runs first (clock: HSI48 at 48 MHz,
trimmed from USB SOF by the CRS; no crystal) and stays in DFU mode when any
of these holds:

1. the DFU request word at 0x20003FF0 is 0x44465513: the application writes
   it before a software reset on a DFU_DETACH from its DFU runtime
   interface. The bootloader clears it.
2. touch pad TP5 (PB1) is held: its TSC count, averaged over 4 samples, is
   below that of TP4 (PB0, same TSC group). TSC and GPIOB are reset
   afterwards.
3. there is no valid application: the word at 0x08002000 (initial SP) must
   point into RAM and the reset vector into the application flash.

Otherwise it resets GPIOB, loads the application's SP and jumps to its
reset vector. The Cortex-M0 has no VTOR: the application remaps its vector
table to SRAM itself. In DFU mode LED D10 lights red and the other LEDs stay
off.

### USB in DFU mode

- 0483:5750, a single DFU-mode interface (FE/01/02), control endpoint
  only. Strings: "dprobe" / "dprobe DFU bootloader", interface "DFU".
- DFU functional descriptor: can download, can upload, manifestation
  tolerant, will detach; transfer size 512 bytes (one UF2 block); DFU 1.1.
- Windows: bcdUSB 0x0210, a BOS with the Microsoft OS 2.0 platform
  capability, and an MS OS 2.0 descriptor set (vendor request 0x41,
  wIndex 7) with compatible ID `WINUSB` and DeviceInterfaceGUIDs
  {de5e7bdc-7a1c-4c90-afc1-5defa44c2b71}. WinUSB binds automatically, so
  dfu-util works without a driver install. The compatible ID has to be upper
  case: Windows rejects a set containing "WinUSB" and fails enumeration.
- The serial number is the same as the application's: the chip UID as 24
  lowercase hex digits (the words at 0x1FFFF7AC, 0x1FFFF7B0, 0x1FFFF7B4,
  most significant digit first), without the F722 `_0` / `_1` suffix. With
  several probes connected, `dfu-util -S <serial>` selects the same probe
  before and after the detach.

### Firmware update (DFU)

- **DFU_DNLOAD**: 512-byte UF2 blocks, family ID 0x0483F072, flag
  familyID-present, target inside 0x08002000-0x0801FFFF, payload at most
  476 bytes; blocks marked NotMainFlash are skipped. Each 2 KB page is erased
  before its first write unless already blank, then programmed in 16-bit
  half-words and read back per block (status errVERIFY on a mismatch). There
  is no firmware header on the F0, so nothing is held back: the application
  boots once its vector table is valid.
- **Manifest** (zero-length DNLOAD): about 50 ms later, once the host has
  read the final DFU_GETSTATUS reply, the bootloader resets into the new
  application.
- **DFU_DETACH**, or a USB bus reset after a DFU session (`dfu-util -e`):
  system reset into the application if it is valid. The reset drops the USB
  pull-up, so the host sees a disconnect and enumerates the application.
  Without a valid application the bootloader stays in DFU mode.
- **DFU_UPLOAD**: an info block, then the application region up to the last
  non-blank word as UF2 blocks. The region ends at 0x08020000, so the
  settings page is included when it is in use.

The dprobe firmware build writes a ready-made image, `zig-out/dprobe_fw.dfu`
(`fw/tools/mkdfu.zig`: 256-byte payloads at 0x08002000 plus the standard DFU
suffix). This repository's `bin_to_uf2` / `fw.dfu` outputs are for the F722
application layout and do not work here: they start with an info block
sized from the image's first word.

```
dfu-util -e -d 0483:f072 [-S SERIAL]                 # dprobe app -> DFU mode
dfu-util -d 0483:5750 [-S SERIAL] -D dprobe_fw.dfu   # download, then reset into the app
```

### Caveats

- The DFU target window includes the application's settings page
  (0x0801F800). An image longer than 118 KB would overwrite the saved
  settings, and an upload reads them back.
- `DBG_BKPT` and the semihosting debug output are compiled out of this
  image (no `ENABLE_DEBUGGING`); unexpected requests are simply stalled.

## Build

```
zig build --release=safe
```

Artifacts:

| Path | Description |
| --- | --- |
| `zig-out/bin/fw.elf` | Application firmware |
| `zig-out/bin/bl_flash.elf` | Flash bootloader |
| `zig-out/bin/bl_usb.elf` | USB DFU bootloader |
| `zig-out/bl_flash.bin`, `zig-out/bl_flash.hex` | Flash bootloader image |
| `zig-out/fw.uf2`, `zig-out/fw.dfu` | Application firmware; `.dfu` is `.uf2` + 16-byte DFU suffix (VID 0483, PID 5750, bcdDevice 0) for dfu-util matching |

The VS Code `zig build` task runs the same command plus `size zig-out/bin/*.elf`.

## Flashing with OpenOCD

Use an SWD probe configuration plus `target/stm32f7x.cfg`, and flash the raw
binary images — bootloader first, then application:

```
zig objcopy -O binary zig-out/bin/fw.elf fw.bin
openocd -f <probe-cfg> -f target/stm32f7x.cfg \
    -c "program zig-out/bl_flash.bin 0x08000000 verify" \
    -c "program fw.bin 0x08004000 verify" \
    -c "reset run" -c "shutdown"
```

Do not `program` `fw.elf` directly: Zig 0.17 emits a `PT_LOAD` segment covering
the ELF and program headers at the image base (0x00200000), which OpenOCD
writes through the ITCM-bus flash alias and it clobbers the bootloader at
0x08000000. Use the `.bin` output instead.

## Memory map

| Region | Address | Size | Usage |
| --- | --- | --- | --- |
| ITCM RAM | 0x00000000 | 16 KB | `__bootloader_req` request struct; `bl_usb` runs here |
| Flash via ITCM bus | 0x00200000 | 512 KB | Execution alias of flash (`bl_flash` at 0x00200000, `fw` at 0x00204000) |
| Flash via AXI | 0x08000000 | 512 KB | Programming alias of flash (`bl_flash` at 0x08000000, `fw` at 0x08004000, 496 KB) |
| DTCM | 0x20000000 | 64 KB | Stack and data (`RAM`) |
| SRAM_2 | 0x2003C000 | 16 KB | DMA RAM (`DMARAM`) |

## Images

- **bl_flash** — flash bootloader. Stored at 0x08000000 (16 KB sector), executed
  from the ITCM-bus flash alias. Embeds the whole `bl_usb` image as a C array
  (`tools/bin_to_h` converts `bl_usb.bin` to `bl_usb.h`) for recovery and DFU
  entry. Its own vector table has only 4 entries (SP, Reset, NMI, HardFault).
- **bl_usb** — USB DFU bootloader. Linked for ITCM RAM (request struct at
  0x00000000, code at 0x00000008); `bl_flash` copies it there before running
  it. Enumerates as a DFU *mode* device (0483:5750, interface class
  FE/01/02) on both USB instances (see below).
- **fw** — application. Stored at 0x08004000, executed from the ITCM-bus
  alias at 0x00204000. The first 12 bytes of the image are a
  `firmware_header_t` `{header_size, version (unused), entry}`; `entry` points
  to the fw `Reset_Handler`, which sets SP, copies `.data`, zeroes `.bss` and
  calls `main()`. `main()` sets `VTOR` to the 512-byte aligned `irq_vectors`
  (kept in `.rodata`). Enumerates as 0483:5750 with a vendor-specific
  CMSIS-DAP interface and a DFU *runtime* interface (FE/01/01) on both USB
  instances (see below).

## USB interfaces

Both images run two independent USB device instances from the single MCU:

| Instance | Controller | PHY | Speed | Serial suffix |
| --- | --- | --- | --- | --- |
| FS | OTG_FS | internal (PA11/PA12) | 12 Mbit/s | `_0` |
| HS | OTG_HS | external USB3370 (ULPI) | 480 Mbit/s | `_1` |

Both instances share the VID:PID 0483:5750. The serial number is the STM32
96-bit UID in hex plus the `_0` (FS) / `_1` (HS) suffix — this holds for the
fw and the bootloader alike, so `dfu-util` can pick a specific instance with
`-S <serial>` or `-p <usb-path>`.

The CMSIS-DAP bulk endpoints declare the max packet size required per
instance: 64 bytes on FS, 512 on HS. The configuration descriptor is
static and shared, so `usb_desc_get()` patches a per-request copy for the
HS instance (walking the descriptor chain and rewriting bulk
`wMaxPacketSize`).

A DETACH or a reset into the bootloader affects the whole MCU: both
instances drop at once and re-enumerate together (as DFU *mode* devices on
both FS and HS while the bootloader runs).

## Bootloader flow

The images cooperate through `bootloader_req_t {op, ptr}` placed at ITCM RAM
0x00000000 (`__bootloader_req`). ITCM RAM contents survive
`NVIC_SystemReset()`, so `op` carries the requested action across resets:

| op | Set by | Meaning |
| --- | --- | --- |
| `BootloaderBootFw` (0) | `bootloader_run_fw()`, `boot_fw()`, boot button timeout | Boot the application |
| `BootloaderRun` (1) | — (reserved, currently unused) | Run the USB bootloader |
| `BootloaderRunItcm` (2) | `bl_usb`'s static header; debuggers | Jump directly to `ptr` (ITCM RAM) |
| `BootloaderUsbDfu` (3) | `bootloader_run_usb_dfu()` (fw DFU_DETACH) | Run the USB bootloader |
| `BootloaderButton` (4) | reset button handler | Button pressed within the 200 ms window |

After any reset, `bl_flash`'s `Reset_Handler` runs first. It reads and clears
the `RCC->CSR` reset flags, then:

1. **Software reset (SFTRSTF)** — dispatch on `bootloader_req->op`:
   - `BootloaderRunItcm`: `boot_run_direct()` jumps straight to `ptr`
     (debugger flow: load code into ITCM RAM, set `ptr`, reset).
   - `BootloaderRun` / `BootloaderUsbDfu`: run the bootloader (step 4).
   - anything else (including `BootloaderBootFw`): boot firmware (step 3).
2. **Pin reset (reset button, PINRSTF)** — if `op` is already
   `BootloaderButton` (button pressed twice within ~200 ms), run the
   bootloader; otherwise mark `op = BootloaderButton`, wait 200 ms, then set
   `op = BootloaderBootFw` and soft-reset into the firmware.
3. **`boot_fw()`** — reads the fw header at 0x08004000; if
   `header_size != 0xFFFFFFFF` it calls `entry` (the fw starts up). If the
   header is invalid/erased, execution falls through to the bootloader: the
   device comes up as a USB DFU device and can be re-flashed (recovery).
   Power-on and brown-out resets also land here.
4. **`boot_run()`** — copies the embedded `bl_usb` image to ITCM RAM
   0x00000000, then jumps to its entry. The copied image's own header sets
   `op = BootloaderRunItcm` and `ptr = bl_usb Reset_Handler`; `bl_usb` runs
   from ITCM RAM and enumerates as a USB DFU device. If `bl_usb` is ever
   soft-reset, `op` has been restored to `BootloaderBootFw`, so the fw boots.

## Firmware update (DFU)

`bl_usb` implements the USB DFU protocol (transfer size 512 bytes = one UF2
block; family ID 0x53b80f00; target range 0x08004000..0x08084000):

- **DFU_DETACH** — if the fw header is valid, request booting the fw and
  reset; otherwise stay in DFU mode (recovery).
- **DFU_DNLOAD (512 B)** — validates UF2 magic, family ID and target range;
  info blocks (`NotMainFlash`) are skipped. Sectors are erased before
  programming (the bootloader's own sector is never erased), programmed
  word-by-word in an interrupt-driven state machine and verified per block.
  The first 4 bytes of the image (the fw header word) are held back.
- **DFU_DNLOAD (0 B, manifest)** — writes the held-back header word last, so
  the firmware is only marked valid after a complete, verified download. An
  interrupted download leaves the header invalid → recovery DFU on next boot.
- **DFU_UPLOAD** — reads flash back as UF2 blocks (block index in `wValue`).
- **DFU_GETSTATUS / DFU_GETSTATE** — report flash state machine progress and
  errors (erase/program/verify).

Update procedure from the host (works from either instance; the MCU resets
as a whole, so both instances drop and come back together):

```
dfu-util -e -d 0483:5750        # detach from fw runtime -> DFU mode
dfu-util -D zig-out/fw.dfu      # download + verify; header written last
dfu-util -e -d 0483:5750        # detach -> jump to the new fw
```

With both instances plugged in, `-d 0483:5750` alone matches either one —
add `-S <uid>_0` / `-S <uid>_1` (or `-p <path>`) to select FS / HS.

Notes:

- The MCU resets before the control transfer's status phase completes, so
  dfu-util reports `error detaching` / `can't detach` — this is expected.
- The bootloader can also be entered by pressing the reset button twice
  quickly, or by powering on with an absent/invalid fw.
- `dfu-util` as a non-root user needs a udev rule for 0483:5750, e.g.
  `/etc/udev/rules.d/60-stm32fw.rules`:
  `ACTION=="add", SUBSYSTEM=="usb", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="5750", MODE="660", GROUP="plugdev", TAG+="uaccess"`
