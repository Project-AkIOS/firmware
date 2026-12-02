/**
  Mirrors the UEFI console into the pstore log.

  The boot manager library puts only the display into ConOut/ErrOut, so whatever applications print (the UEFI Shell,
  a boot manager, a loader) is seen on the panel only. The firmware already carries a text console over the serial
  library (EmbeddedPkg's SimpleTextInOutSerial; the serial library writes into the ramoops pmsg zone that Android shows
  after the next start as /sys/fs/pstore/pmsg-ramoops-0). This driver adds that console to ConOut, ErrOut and ConIn,
  before BDS connects the consoles, so console text lands in pstore as well. ConIn gains nothing to read (the pstore
  serial library has no input) but no longer fails to connect.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/SimpleTextOut.h>

// FILE_GUID of EmbeddedPkg/SimpleTextInOutSerial: the vendor node at the head of its device path
STATIC CONST EFI_GUID  mSerialConsoleGuid = {
  0x6696936D, 0x3637, 0x467C, { 0x87, 0xCB, 0x14, 0xEA, 0x82, 0x48, 0x94, 0x8C }
};

STATIC
EFI_DEVICE_PATH_PROTOCOL *
FindSerialConsole (
  VOID
  )
{
  EFI_HANDLE                *Handles;
  UINTN                     Count;
  UINTN                     Index;
  EFI_DEVICE_PATH_PROTOCOL  *Path;
  EFI_DEVICE_PATH_PROTOCOL  *Found;

  Found = NULL;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleTextOutProtocolGuid, NULL, &Count, &Handles))) {
    return NULL;
  }

  for (Index = 0; Index < Count && Found == NULL; Index++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiDevicePathProtocolGuid, (VOID **)&Path))) {
      continue;
    }

    if ((DevicePathType (Path) == HARDWARE_DEVICE_PATH) && (DevicePathSubType (Path) == HW_VENDOR_DP) &&
        CompareGuid (&((VENDOR_DEVICE_PATH *)Path)->Guid, &mSerialConsoleGuid))
    {
      Found = Path;
    }
  }

  FreePool (Handles);
  return Found;
}

EFI_STATUS
EFIAPI
Woa64ConsoleDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Serial;
  EFI_STATUS                Out;
  EFI_STATUS                Err;
  EFI_STATUS                In;

  Serial = FindSerialConsole ();
  if (Serial == NULL) {
    DEBUG ((DEBUG_WARN, "Woa64Console: no serial text console found: console stays on the display only\n"));
    return EFI_SUCCESS;
  }

  Out = EfiBootManagerUpdateConsoleVariable (ConOut, Serial, NULL);
  Err = EfiBootManagerUpdateConsoleVariable (ErrOut, Serial, NULL);
  In  = EfiBootManagerUpdateConsoleVariable (ConIn, Serial, NULL);
  DEBUG ((DEBUG_INFO, "Woa64Console: serial console added to ConOut (%r), ErrOut (%r), ConIn (%r): console text goes to pstore too\n",
          Out, Err, In));
  return EFI_SUCCESS;
}
