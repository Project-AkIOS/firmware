/**
  Serial output for the Woa64 firmware: every byte goes into the ramoops pmsg zone (Include/Pstore.h: the log Android
  shows after the next start), and nowhere else. ZumaPkg's PstoreSerialPortLib also draws the text onto the panel and
  clears the whole framebuffer whenever it reaches the bottom line; on Windows boots that wiped the firmware logo (and
  anything the boot applications drew) inside ExitBootServices (CapsuleRuntimeDxe's DEBUG print, boot 87), and a
  runtime driver's DEBUG print could write into the framebuffer while Windows owns it. The pstore part is the same.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Pstore.h>

#include <Library/SerialPortLib.h>

//
// The pmsg zone: written with the MMU on or off (the memory map maps it uncached), never cleared here -- every module
// links its own copy of this library, so the zone is reset once a boot, in PlatformSecLib.
//
STATIC
VOID
PstoreWrite (
  IN CONST UINT8  *Buffer,
  IN UINTN        Length
  )
{
  volatile PSTORE_ZONE  *Zone = (volatile PSTORE_ZONE *)(UINTN)PSTORE_PMSG_BASE;
  UINT32                Start;

  if ((Zone->Signature != PSTORE_SIGNATURE) || (Zone->Start >= PSTORE_DATA_SIZE) || (Zone->Size > PSTORE_DATA_SIZE)) {
    Zone->Start     = 0;
    Zone->Size      = 0;
    Zone->Signature = PSTORE_SIGNATURE;
  }

  Start = Zone->Start;
  while (Length-- > 0) {
    Zone->Data[Start] = *Buffer++;
    Start = (Start + 1) % PSTORE_DATA_SIZE;
    if (Zone->Size < PSTORE_DATA_SIZE) {
      Zone->Size++;
    }
  }

  Zone->Start = Start;
}

UINTN
EFIAPI
SerialPortWrite (
  IN UINT8  *Buffer,
  IN UINTN  NumberOfBytes
  )
{
  PstoreWrite (Buffer, NumberOfBytes);
  return NumberOfBytes;
}

UINTN
EFIAPI
SerialPortRead (
  OUT UINT8  *Buffer,
  IN  UINTN  NumberOfBytes
  )
{
  return 0;
}

BOOLEAN
EFIAPI
SerialPortPoll (
  VOID
  )
{
  return FALSE;
}

EFI_STATUS
EFIAPI
SerialPortSetControl (
  IN UINT32  Control
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
SerialPortGetControl (
  OUT UINT32  *Control
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
SerialPortSetAttributes (
  IN OUT UINT64              *BaudRate,
  IN OUT UINT32              *ReceiveFifoDepth,
  IN OUT UINT32              *Timeout,
  IN OUT EFI_PARITY_TYPE     *Parity,
  IN OUT UINT8               *DataBits,
  IN OUT EFI_STOP_BITS_TYPE  *StopBits
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
SerialPortInitialize (
  VOID
  )
{
  return EFI_SUCCESS;
}
