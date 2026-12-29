<!-- Copyright 2026, PureDarwin Project. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->
# PC hardware support

[<kbd>Home</kbd>](README.md) [<kbd>Hardware support</kbd>](HARDWARE.md) [<kbd>Problems and fixes</kbd>](PROBLEMAS.md)

What the x86_64 desktop image has a driver for, by machine generation and by device. "Has a driver" means the
driver is built, linked into the kernel collections and matches the device. It does not mean that somebody has
seen it work: see [Tested](#tested) for that, the list is short.

## By generation

| Machine | Graphics | Ethernet | Wi-Fi | Audio | Touchpad and storage |
| --- | --- | --- | --- | --- | --- |
| Intel 2nd gen (Dell N4050) | HD 2000, 3000 | Realtek | Atheros AR9287 | HD Audio | PS/2, AHCI |
| Intel 6th, 7th gen (Skylake, Kaby Lake) | HD 510 to 640 | I219, Realtek, Killer E2400, E2500 | iwlwifi 8260, 8265, QCA6174, QCA9377 | HD Audio, also with the DSP on | I2C, AHCI, NVMe |
| Intel 8th, 9th gen (Coffee, Whiskey Lake) | UHD 610 to 630 | I219, Realtek | iwlwifi 9260, 9560 | the same | the same |
| Intel 10th gen (Comet, Ice Lake) | UHD, Iris Plus | I219, I225, Realtek | AX200, AX201 | the same | the same |
| Intel 11th gen (Tiger, Rocket Lake) | Iris Xe, UHD 750 | I219, I225, Realtek | AX201, AX210 | the same | the same, not behind VMD |
| Intel 12th to 14th gen (Alder, Raptor Lake) | UHD 710 to 770, Iris Xe | I219, I226, Realtek | AX211, AX411, BE200 | the same | the same, not behind VMD |
| Ryzen 1000, 2000 (Zen, Zen+) | Vega 3 to 11 | Realtek, I211 | Realtek, Intel, QCA6174 | HD Audio | I2C, AHCI, NVMe |
| Ryzen 3000, 4000 (Zen 2) | Vega (Picasso, Renoir) | Realtek, I211, I225 | AX200, Realtek | HD Audio | the same |
| Ryzen 5000, 6000 (Zen 3, 3+) | Vega (Cezanne), 660M, 680M | the same | MT7921, MT7922, RTL8852 | HD Audio | the same |
| Ryzen 7000, 8000 (Zen 4) | Radeon 610M, 740M to 780M | Realtek, I225, I226 | MT7922, RTL8852, AX210 | HD Audio | the same |
| Ryzen 9000, AI 300 (Zen 5) | Granite Ridge, 880M, 890M | the same | MT7925, RTL8922, MT7922 | HD Audio | the same |

## By device

- **Intel graphics** (PDDRMi915): Sandy Bridge to Arrow Lake. An HD 3000 has no memory of its own: it addresses up to
  2048 MB of the RAM, taken as programs need it. When RAM runs low, buffers the GPU is not using become pageable.
- **AMD graphics**: PDDRMamdgpu for GCN 2 to RDNA 4 cards and the APUs from Kaveri on, PDDRMradeon for the Radeon
  HD 4600, 6400 to 6600 and 6900M families.
- **NVIDIA graphics**: PDDRMnouveau, and PDNVLoader with NVIDIA's own driver in the image made for it.
- **Ethernet**: PDFBSDem (Intel PRO/1000, I217 to I219, I210, I211, I350), PDFBSDigc (I225, I226), PDFBSDix (10 Gb
  Intel), PDFBSDre and PDFBSDrge (Realtek 1 Gb, 2.5 Gb and up), PDFBSDalc (Atheros AR813x to AR817x, Killer E2200
  to E2500), PDFBSDbge (Broadcom BCM57xx, also in many Macs), PDFBSDaq (Aquantia).
- **Wi-Fi**: PDFBSDiwlwifi and PDFBSDiwn (Intel), PDFBSDath (Atheros AR5212 to AR9287, AR9380 to QCA9565),
  PDFBSDath10k (QCA6174, QCA9377, QCA988x, QCA99xx), PDQwx (WCN6855), PDFBSDmt76 (MT7920, MT7921, MT7922,
  MT7925), PDFBSDrtw88, PDFBSDrtw89 and PDFBSDrtwn (Realtek), PDFBSDrun (Ralink USB).
- **Audio**: RavynHDAudio, for analog and HDMI outputs of HD Audio codecs, and PDUSBAudio.
- **Storage**: IONVMEFamily and RavynAHCIPort, also Intel SATA controllers the firmware left in RAID (RST) mode.
  Disks of an Intel RAID volume are seen one by one, do not write to them.
- **Touchpads**: PS/2, and I2C HID through PDDesignWareI2C. The Intel controllers that are PCI functions are
  found through their ACPI node.

- **Swap**: rc.server names `/private/var/vm/swapfile` in `vm.swapfileprefix`, and that turns swap on. The files are
  up to 1 GB each and leave a sixteenth of the disk free. `pd-gfxinfo` shows the state.

## Not supported

- Intel VMD, which hides the NVMe disk on some 11th to 14th gen laptops. Turn off VMD or RST in the firmware
  setup. An installed Windows may need its AHCI driver enabled before that.
- Broadcom Wi-Fi (brcmfmac, bcmwl), in most Macs and some Dell and HP laptops.
- Radeon HD 7700 to 7900 and other first generation GCN (Southern Islands) cards.
- Audio input, and laptop speakers or microphones that are not on an HD Audio codec (SoundWire, I2S amplifiers).
- Marvell Yukon Ethernet.

## Tested

- Dell Inspiron N4050 (Core i, 2nd gen): starts to the desktop from USB, and USB sticks work. USB mice did not in the last
  image it ran. Their driver has been reworked since and is still to be tried on it.
- Mac mini 7,1: does not start from USB yet, the reads from the stick time out.
- QEMU: starts from SATA, EHCI and xHCI disks (the "Xmas boot test" workflow).

Everything else above is built and linked, not run on the hardware.

## How a driver gets in

1. The driver source comes from FreeBSD where there is one, and is built on the compatibility layer in
   `src/Kernel/fbsdkpi`. `VENDORED_VERSION` in the kext directory names the revision and lists the changes.
2. The kext is registered in `nix/lib/kexts.nix` and `nix/lib/kext-groups.nix`.
3. What the machine needs to find its disk goes in the boot kernel collection, `nix/lib/kc-kexts.nix`. That
   collection has about 2 MB left below the loader's limit, so everything else goes in the auxiliary one,
   `auxKexts` in `nix/system/gpu-images.nix`.
4. Firmware goes in a package in `nix/image-contents.nix` or `nix/system/gpu-images.nix`.
5. `nix build .#kc.gpu` links both collections, a missing symbol stops there.

The kexts here are x86_64. A driver matches only the PCI devices its `Info.plist` names, so a new one does not change
a machine that lacks the device.
