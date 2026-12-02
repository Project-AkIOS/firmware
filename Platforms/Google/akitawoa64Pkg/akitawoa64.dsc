##
#  akitawoa64Pkg: the Windows on ARM64 (woa64) build of the Pixel 8a firmware. Same phone and SoC as akitaPkg (whose drivers
#  and libraries it references), plus the Woa64* drivers Windows needs. iOS builds use akitaPkg and never see these.
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#  Copyright (c) 2026, AkIOS contributors.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

################################################################################
#
# Defines Section - statements that will be processed to create a Makefile.
#
################################################################################
[Defines]
  PLATFORM_NAME                  = akitawoa64
  PLATFORM_GUID                  = D69CBF8F-10AA-4971-A694-D77933116CEE
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/akitawoa64Pkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = akitawoa64Pkg/akitawoa64.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

  #
  # woa64 build switches (TRUE/FALSE)
  #   WOA64_USB_LOG: the USB log transport (firmware log over USB, kept up under the OS; bring-up probe for now)
  #
  DEFINE WOA64_USB_LOG           = TRUE


!include ZumaPkg/ZumaPkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # DDR Memory
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  #
  # UEFI Stack
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xC4400000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Google"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Pixel 8a"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"akita"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"Pixel_8a_akita"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"Pixel 8a"

  #
  # Simple Frame Buffer
  #
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1080
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2400
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

[LibraryClasses]
  #
  # Memory Libraries
  #
  MemoryMapLib|akitaPkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # Storage Libraries (EDK2's SCSI bus and disk drivers, over the UFS pass-through)
  #
  UefiScsiLib|MdePkg/Library/UefiScsiLib/UefiScsiLib.inf

[Components]
  #
  # ACPI Tables
  #
  #akita/AcpiTables.inf

  #
  # Storage
  #
  ZumaPkg/Drivers/ZumaUfsDxe/ZumaUfsDxe.inf
  akitaPkg/Drivers/AkitaSlotDxe/AkitaSlotDxe.inf
  # Windows on ARM64 (woa64) drivers (akitawoa64Pkg only)
  akitawoa64Pkg/Drivers/Woa64ConsoleDxe/Woa64ConsoleDxe.inf
  akitawoa64Pkg/Drivers/Woa64WatchdogDxe/Woa64WatchdogDxe.inf
!if $(WOA64_USB_LOG) == TRUE
  akitawoa64Pkg/Drivers/Woa64UsbProbeDxe/Woa64UsbProbeDxe.inf
!endif
  # an EFI serial port over the serial library (the pstore log): applications' serial output lands there too
  MdeModulePkg/Universal/SerialDxe/SerialDxe.inf
  MdeModulePkg/Bus/Scsi/ScsiBusDxe/ScsiBusDxe.inf
  MdeModulePkg/Bus/Scsi/ScsiDiskDxe/ScsiDiskDxe.inf

