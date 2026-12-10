/**
  PlatformPeim for woa64: SiliciumPkg's (the firmware volume's HOB) plus the Woa64Chosen record as a GUID HOB, for
  Woa64ChosenDxe (see Include/Woa64Chosen.h).

  Copyright (c) 2011-2014, ARM Limited. All rights reserved.
  Copyright (c) 2014, Linaro Limited. All rights reserved.
  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/PcdLib.h>
#include <Library/HobLib.h>
#include <Library/DebugLib.h>
#include <Woa64Chosen.h>

extern UINT8   gWoa64Chosen[WOA64_CHOSEN_MAX];     // Woa64PlatformSecLib/Woa64Chosen.c (same SEC module)
extern UINT32  gWoa64ChosenSize;

EFI_STATUS
EFIAPI
PlatformPeim (
  VOID
  )
{
  CONST WOA64_CHOSEN_HEADER  *H = (CONST WOA64_CHOSEN_HEADER *)gWoa64Chosen;

  BuildFvHob (PcdGet64 (PcdFvBaseAddress), PcdGet32 (PcdFvSize));

  if ((H->Signature == WOA64_CHOSEN_SIGNATURE) && (gWoa64ChosenSize >= sizeof (*H)) &&
      (gWoa64ChosenSize <= WOA64_CHOSEN_MAX)) {
    DEBUG ((DEBUG_WARN, "Woa64Chosen: tree 0x%lx (%u bytes), status %u, %u properties\n", H->TreeAddress,
            H->TreeSize, H->Status, H->Count));
    BuildGuidDataHob (&gWoa64ChosenHobGuid, gWoa64Chosen, gWoa64ChosenSize);
  }

  return EFI_SUCCESS;
}
