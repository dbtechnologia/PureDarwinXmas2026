# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, python3
, lib
, kcTools
, kernel
, kexts
}:

stdenv.mkDerivation {
  pname = "puredarwin-kc-arm64-bcm2837";
  version = "0.1";

  dontUnpack = true;

  buildPhase = ''
    runHook preBuild
    KERNEL_EXTS=${kernel}/System/Library/Extensions
    KEXTS=${kexts}/System/Library/Extensions

    KERNEL_BIN=$(ls "${kernel}"/System/Library/Kernels/kernel* | head -n1)

    codeless=()
    for p in "$KERNEL_EXTS"/System.kext/PlugIns/*.kext; do
      codeless+=( -codeless "$p" )
    done

    # Keep this list explicit: only bundles in this list are boot-collection members.
    # This includes the platform and generic storage/USB/HID/networking families;
    # Raspberry-specific DWC2, LAN9514/LAN7800, Wi-Fi, Bluetooth, V3D/VCHIQ and audio
    # drivers still need their own XNU-12377 ports before those devices can be claimed.
    required_kexts=(
      corecrypto.kext
      PDArmPlatformExpert.kext
      IOPCIFamily.kext
      IOStorageFamily.kext
      PDRaspberryPiSD.kext
      msdosfs.kext
      HFSEncodings.kext
      hfs.kext
      AppleFileSystemDriver.kext
      ext4.kext
      Ext4FileSystemDriver.kext
      IOHIDFamily.kext
      IOUSBFamily.kext
      IOUSBCompositeDriver.kext
      IOUSBHIDDriver.kext
      AppleUSBMergeNub.kext
      IONetworkingFamily.kext
      IO80211Family.kext
      IOGraphicsFamily.kext
      IOGOPFramebuffer.kext
    )
    for bundle in "''${required_kexts[@]}"; do
      if [ ! -d "$KEXTS/$bundle" ]; then
        echo "missing BCM2837 boot-collection bundle: $KEXTS/$bundle" >&2
        exit 1
      fi
    done

    ${kcTools}/bin/kc-builder \
      -kernel "$KERNEL_BIN" \
      -kext "$KEXTS/corecrypto.kext" \
      -kext "$KEXTS/PDArmPlatformExpert.kext" \
      -kext "$KEXTS/IOPCIFamily.kext" \
      -kext "$KEXTS/IOStorageFamily.kext" \
      -kext "$KEXTS/PDRaspberryPiSD.kext" \
      -kext "$KEXTS/msdosfs.kext" \
      -kext "$KEXTS/HFSEncodings.kext" \
      -kext "$KEXTS/hfs.kext" \
      -kext "$KEXTS/AppleFileSystemDriver.kext" \
      -kext "$KEXTS/ext4.kext" \
      -kext "$KEXTS/Ext4FileSystemDriver.kext" \
      -kext "$KEXTS/IOHIDFamily.kext" \
      -kext "$KEXTS/IOUSBFamily.kext" \
      -kext "$KEXTS/IOUSBCompositeDriver.kext" \
      -kext "$KEXTS/IOUSBHIDDriver.kext" \
      -kext "$KEXTS/AppleUSBMergeNub.kext" \
      -kext "$KEXTS/IONetworkingFamily.kext" \
      -kext "$KEXTS/IO80211Family.kext" \
      -kext "$KEXTS/IOGraphicsFamily.kext" \
      -kext "$KEXTS/IOGOPFramebuffer.kext" \
      "''${codeless[@]}" \
      -o kernel
    # a collection whose kexts outgrow the window below the kernel overwrites the kernel at boot
    ${python3}/bin/python3 ${./kc-check.py} kernel
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out
    mkdir -p $out/System/Library/Kernels
    cp kernel $out/System/Library/Kernels/kernel.release.bcm2837
    cp kernel $out/kernel
    runHook postInstall
  '';

  meta = with lib; {
    description = "PureDarwin arm64 BCM2837 (Raspberry Pi 3) boot kernel collection, assembled by kc-tools' kc-builder";
    platforms = platforms.unix;
  };
}
