/**
  Woa64ChosenDxe: the Woa64Chosen record (values of ABL's device tree /chosen, see Include/Woa64Chosen.h) installed
  as an OEM ACPI table, signature "W64C", so Windows drivers can read it (AuxKlibGetSystemFirmwareTable 'ACPI').
  Logs the property names it publishes, never their values.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <IndustryStandard/Acpi.h>
#include <Protocol/AcpiTable.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Woa64Chosen.h>

EFI_STATUS
EFIAPI
Woa64ChosenDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HOB_GUID_TYPE            *Hob;
  CONST WOA64_CHOSEN_HEADER    *H;
  UINT32                       Size, Pos, I;
  EFI_ACPI_DESCRIPTION_HEADER  *Table;
  EFI_ACPI_TABLE_PROTOCOL      *Acpi;
  UINTN                        Key;
  EFI_STATUS                   Status;

  Hob = GetFirstGuidHob (&gWoa64ChosenHobGuid);
  if (Hob == NULL) {
    DEBUG ((DEBUG_WARN, "Woa64Chosen: no record from SEC\n"));
    return EFI_NOT_FOUND;
  }

  H    = (CONST WOA64_CHOSEN_HEADER *)GET_GUID_HOB_DATA (Hob);
  Size = H->Size;
  if ((Size < sizeof (*H)) || (Size > GET_GUID_HOB_DATA_SIZE (Hob))) {
    return EFI_VOLUME_CORRUPTED;
  }

  DEBUG ((DEBUG_WARN, "Woa64Chosen: tree 0x%lx, status %u, %u properties:", H->TreeAddress, H->Status, H->Count));
  for (Pos = sizeof (*H), I = 0; (I < H->Count) && (Pos + sizeof (WOA64_CHOSEN_ENTRY) <= Size); I++) {
    CONST WOA64_CHOSEN_ENTRY  *E = (CONST WOA64_CHOSEN_ENTRY *)((CONST UINT8 *)H + Pos);

    DEBUG ((DEBUG_WARN, " %a(%u)", E->Name, E->Length));
    Pos += sizeof (*E) + ((E->Length + 7) & ~7u);
  }

  DEBUG ((DEBUG_WARN, "\n"));

  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Table = AllocateZeroPool (sizeof (*Table) + Size);
  if (Table == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Table->Signature       = WOA64_CHOSEN_SIGNATURE;
  Table->Length          = (UINT32)(sizeof (*Table) + Size);
  Table->Revision        = 1;
  CopyMem (Table->OemId, "AKIWP ", sizeof (Table->OemId));
  Table->OemTableId      = SIGNATURE_64 ('W', 'O', 'A', '6', '4', 'C', 'H', 'S');
  Table->OemRevision     = 1;
  Table->CreatorId       = SIGNATURE_32 ('A', 'K', 'W', 'P');
  Table->CreatorRevision = 1;
  CopyMem (Table + 1, H, Size);

  Status = Acpi->InstallAcpiTable (Acpi, Table, Table->Length, &Key);   // computes the checksum
  DEBUG ((DEBUG_WARN, "Woa64Chosen: W64C table (%u bytes): %r\n", Table->Length, Status));
  FreePool (Table);
  return Status;
}
