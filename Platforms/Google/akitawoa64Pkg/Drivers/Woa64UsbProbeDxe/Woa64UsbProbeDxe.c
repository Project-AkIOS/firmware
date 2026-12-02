/**
  Bring-up probe for the woa64 USB log transport: what the firmware runs at and what the bootloader leaves in the USB
  controller, logged to pstore.

  - the exception level the firmware runs at (EL2 makes a resident monitor under the OS possible; EL1 does not), and
    at EL2 the hypervisor configuration the bootloader left (HCR_EL2)
  - the DWC3 controller (dwc3@11210000, Synopsys, peripheral mode; Samsung glue exynos9-dwusb): its ID and the global
    and device registers as the bootloader left them after fastboot. The register window is not in the shared akita
    memory map, so it is added to the GCD as uncached MMIO here.

  Read-only: nothing is written to the controller. Built only with WOA64_USB_LOG (akitawoa64.dsc).

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>

#define DWC3_BASE  0x11210000ULL
#define DWC3_SIZE  0x00010000ULL

STATIC CONST struct {
  CONST CHAR8    *Name;
  UINT32         Offset;
} mRegs[] = {
  { "GSNPSID",      0xC120 },
  { "GCTL",         0xC110 },
  { "GSTS",         0xC118 },
  { "GUSB2PHYCFG",  0xC200 },
  { "GUSB3PIPECTL", 0xC2C0 },
  { "GEVNTADRLO",   0xC400 },
  { "GEVNTSIZ",     0xC408 },
  { "DCFG",         0xC700 },
  { "DCTL",         0xC704 },
  { "DEVTEN",       0xC708 },
  { "DSTS",         0xC70C },
  { "DALEPENA",     0xC720 },
};

STATIC
UINT64
CurrentEl (
  VOID
  )
{
  UINT64  V;

  __asm__ volatile ("mrs %0, CurrentEL" : "=r" (V));
  return (V >> 2) & 3;
}

STATIC
UINT64
ReadHcrEl2 (
  VOID
  )
{
  UINT64  V;

  __asm__ volatile ("mrs %0, hcr_el2" : "=r" (V));
  return V;
}

STATIC
EFI_STATUS
MapMmio (
  IN UINT64  Base,
  IN UINT64  Size
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Desc;
  EFI_STATUS                       Status;

  Status = gDS->GetMemorySpaceDescriptor (Base, &Desc);
  if (EFI_ERROR (Status) || (Desc.GcdMemoryType == EfiGcdMemoryTypeNonExistent)) {
    Status = gDS->AddMemorySpace (EfiGcdMemoryTypeMemoryMappedIo, Base, Size, EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  return gDS->SetMemorySpaceAttributes (Base, Size, EFI_MEMORY_UC);
}

EFI_STATUS
EFIAPI
Woa64UsbProbeDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINT64      El;
  UINTN       Index;
  EFI_STATUS  Status;

  El = CurrentEl ();
  DEBUG ((DEBUG_WARN, "Woa64UsbProbe: the firmware runs at EL%lu\n", El));
  if (El == 2) {
    DEBUG ((DEBUG_WARN, "Woa64UsbProbe: HCR_EL2 0x%016lx (E2H %lu, TGE %lu, IMO/FMO/AMO %lu%lu%lu)\n", ReadHcrEl2 (),
            (ReadHcrEl2 () >> 34) & 1, (ReadHcrEl2 () >> 27) & 1, (ReadHcrEl2 () >> 4) & 1, (ReadHcrEl2 () >> 3) & 1,
            (ReadHcrEl2 () >> 5) & 1));
  }

  Status = MapMmio (DWC3_BASE, DWC3_SIZE);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "Woa64UsbProbe: cannot map dwc3@%lx (%r)\n", DWC3_BASE, Status));
    return EFI_SUCCESS;
  }

  DEBUG ((DEBUG_WARN, "Woa64UsbProbe: dwc3@%lx as the bootloader left it:\n", DWC3_BASE));
  for (Index = 0; Index < ARRAY_SIZE (mRegs); Index++) {
    DEBUG ((DEBUG_WARN, "Woa64UsbProbe:   %-13a (0x%04x) = 0x%08x\n", mRegs[Index].Name, mRegs[Index].Offset,
            MmioRead32 (DWC3_BASE + mRegs[Index].Offset)));
  }

  return EFI_SUCCESS;
}
