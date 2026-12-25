# Raspberry Pi ARM64 platform status

This note records the BCM283x platform matching in PureDarwin's ARM64
platform expert. It does not claim that every Raspberry Pi peripheral driver
has been ported or that every board has been tested.

## BCM2837 family

The `PDArmPlatformExpert` personality now matches the Raspberry Pi 2 Model B
device-tree identity and the Raspberry Pi 3 Model B+ identity, in addition to
the existing Pi 3 Model B personality.

The platform expert selects the legacy BCM283x ARMCTRL path only when the
device tree identifies a BCM2835, BCM2836, BCM2837 or BCM2710 SoC, or one of
the explicitly enumerated BCM283x board compatibles. A synthetic tree whose
root model is `BCM2835`, `BCM2836` or `BCM2837` remains recognised.

The Pi 2 Model B entry is a device-tree match, not a claim that every Pi 2
revision can boot this ARM64 kernel. Only the v1.2 board has a BCM2837/ARMv8
CPU. The v1.0 and v1.1 boards use a 32-bit BCM2836/ARMv7 CPU and are outside
this ARM64 build.

## Raspberry Pi 4 and later

The broad `raspberrypi` prefix is deliberately not treated as a BCM283x
SoC identifier. The Pi 4 (BCM2711) must use its GIC-400 interrupt controller,
not the BCM283x ARMCTRL implementation. This change prevents the platform
expert from selecting the wrong interrupt controller on a BCM2711 tree.

The Pi 4 is not declared supported by this change. Its GIC-400 must be mapped
from the Pi 4 device tree, and its peripheral address map, SD/eMMC2, USB,
Ethernet, graphics and boot path still need board-specific integration and
validation. Pi 5/BCM2712 is likewise outside this target.

## Validation required

Before claiming hardware support, build the ARM64 BCM2837 kernel and
Kernel Collection, boot a Pi 3 Model B and B+ separately, and verify CPU/SMP,
interrupt delivery, SD root, USB, Ethernet, Wi-Fi, Bluetooth, display and
audio. Test Pi 2 v1.2 independently, with the board-specific PWM audio pin
routing. The Pi 4 needs a separate bring-up and must not be marked supported
on the strength of the BCM2837 results.

## Reproducible BCM2837 build outputs

The BCM2837 release kernel and its boot Kernel Collection are exposed as
separate flake outputs. From the PureDarwin source root on a supported Nix
host, run:

```sh
nix build -L .#legacyPackages.x86_64-linux.kernel.arm64.bcm2837.release
nix build -L .#legacyPackages.x86_64-linux.kc.arm64.bcm2837
```

The second output depends on the first and assembles the matching boot
collection. The collection includes the ARM platform expert, the ported BCM2837 Arasan
SDHCI storage driver, generic HFS+/FAT storage, USB, HID, networking,
wireless-family and framebuffer bundles built by this tree. The SDHCI port is
not yet build- or hardware-validated. The alternative BCM2837 SDHost controller,
DWC2 USB host, LAN9514/LAN7800, CYW43438/CYW43455 Wi-Fi, Bluetooth, V3D/VCHIQ
and PWM/DMA audio drivers still require their own XNU 12377 ports and validation.

The same BCM2837 kernel target applies to Pi 3B, Pi 3B+ and Pi 2 Model B v1.2.
It does not apply to Pi 2 v1.0/v1.1 (32-bit BCM2836) or Pi 4 (BCM2711).
## ARM64 boot loader

The flake also exposes PureDarwin's pinned ARM64 Linux Image loader for the
BCM2837 platform:

```sh
nix build -L .#legacyPackages.pd.arm64.xnu-loader-bcm2837-arm64
```

The output is `boot/xnu-loader.Image`; it is intended for U-Boot's `booti`
command. The corresponding XNU Kernel Collection is passed as a newc CPIO
initrd module at `/EFI/BOOT/kernel`, with the XNU boot arguments at
`/EFI/BOOT/boot-args.txt`. A boot bundle is not yet a complete SD-card release:
the Pi's USB, Ethernet, wireless, graphics acceleration, audio and full root
userland still need integration and board validation.