/**
  Bring-up: whatever resets the phone after the hand-off to the OS lands in fastboot.

  Android's pixel-reboot driver asks the bootloader for a boot target by writing a mode byte to the PMU's
  SYSIP_DAT0 (pmu_system_controller 0x15460000 + 0x810, through the secure "PMU register" SMC): 0xFC = bootloader.
  This driver writes 0xFC there just before ExitBootServices, so the next warm reset (the OS's PSCI reset, a
  bugcheck reboot, the watchdog) stops in fastboot with DRAM intact instead of booting Android, ready for the
  post-mortem image (Woa64PostMortemDxe). It also leaves a marker in the log that the OS loader got as far as
  ExitBootServices, and logs at entry what the bootloader left in the register.
  While boot services run, ResetSystem is wrapped: a boot application that resets the phone (bootmgr, winload
  giving up) is logged with its reset type, status, reason string and caller, then the mode is set the same way.

  Only woa64's firmware (akitawoa64Pkg) has this driver, and only when WOA64_RESET_TO_FASTBOOT is TRUE.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Protocol/MemoryAttribute.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define TENSOR_SMC_PMU_SEC_REG  0x82000504u
#define PMU_REG_READ            0
#define PMU_REG_WRITE           1
#define PMU_SYSIP_DAT0          0x15460810ULL   // the reboot command (pixel-reboot's reboot-cmd-offset 0x810)
#define REBOOT_MODE_BOOTLOADER  0xFC

STATIC EFI_EVENT  mBeforeExitBootServicesEvent;

STATIC
UINTN
PmuAccess (
  IN UINTN   Op,
  IN UINT32  Value
  )
{
  ARM_SMC_ARGS  Args;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = TENSOR_SMC_PMU_SEC_REG;
  Args.Arg1 = PMU_SYSIP_DAT0;
  Args.Arg2 = Op;
  Args.Arg3 = Value;
  ArmCallSmc (&Args);
  return Args.Arg0;
}

STATIC
VOID
EFIAPI
OnBeforeExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINTN  Status;

  gBS->CloseEvent (Event);
  Status = PmuAccess (PMU_REG_WRITE, REBOOT_MODE_BOOTLOADER);
  DEBUG ((DEBUG_WARN, "Woa64RebootMode: ExitBootServices: the OS loader is handing over; reboot mode 0x%x set "
          "(SMC 0x%lx, reads back 0x%lx): the next reset lands in fastboot\n", REBOOT_MODE_BOOTLOADER, Status,
          PmuAccess (PMU_REG_READ, 0)));
}

//
// ResetSystem while boot services run (a boot application giving up): logged with its caller, then the reboot mode
// is set as at ExitBootServices and the reset goes ahead as asked. After ExitBootServices the original is used.
//
STATIC EFI_RESET_SYSTEM  mOriginalResetSystem;
STATIC BOOLEAN           mBootServicesGone;

STATIC
CONST CHAR8 *
ResetTypeName (
  IN EFI_RESET_TYPE  Type
  )
{
  switch (Type) {
    case EfiResetCold:             return "cold";
    case EfiResetWarm:             return "warm";
    case EfiResetShutdown:         return "shutdown";
    case EfiResetPlatformSpecific: return "platform-specific";
    default:                       return "?";
  }
}

STATIC EFI_MEMORY_ATTRIBUTE_PROTOCOL  *mMemAttr;

STATIC
BOOLEAN
PageReadable (
  IN UINTN  Page
  )
{
  UINT64  Attributes;

  if (mMemAttr == NULL) {
    return FALSE;   // can't tell: don't walk at all
  }

  return !EFI_ERROR (mMemAttr->GetMemoryAttributes (mMemAttr, Page, SIZE_4KB, &Attributes)) &&
         ((Attributes & EFI_MEMORY_RP) == 0);
}

//
// The PE image holding Address: walk back page by page to an "MZ" header whose PE header covers Address.
// Logs base, offset, TimeDateStamp and SizeOfImage (enough to match the file on disk).
//
STATIC
VOID
LogImageOf (
  IN CONST CHAR8  *What,
  IN UINTN        Address
  )
{
  UINTN   Page;
  UINTN   Steps;
  UINT8   *P;
  UINT32  Pe;
  UINT32  Size;

  if (mMemAttr == NULL) {
    gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID **)&mMemAttr);
  }

  Page = Address & ~(UINTN)(SIZE_4KB - 1);
  for (Steps = 0; Steps < 4096 && Page >= SIZE_4KB; Steps++, Page -= SIZE_4KB) {
    // never touch an unmapped / read-protected page (a stack guard below a stack address faulted here once)
    if (!PageReadable (Page)) {
      break;
    }

    P = (UINT8 *)Page;
    if ((P[0] != 'M') || (P[1] != 'Z')) {
      continue;
    }

    Pe = *(UINT32 *)(P + 0x3C);
    if ((Pe >= SIZE_4KB) || (*(UINT32 *)(P + Pe) != SIGNATURE_32 ('P', 'E', 0, 0))) {
      continue;
    }

    Size = *(UINT32 *)(P + Pe + 0x18 + 0x38);
    if (Address < Page + Size) {
      DEBUG ((DEBUG_WARN, "Woa64RebootMode:   %a 0x%lx = image 0x%lx + 0x%lx (TimeDateStamp 0x%x, SizeOfImage 0x%x)\n",
              What, (UINT64)Address, (UINT64)Page, (UINT64)(Address - Page), *(UINT32 *)(P + Pe + 8), Size));
      return;
    }
  }

  DEBUG ((DEBUG_WARN, "Woa64RebootMode:   %a 0x%lx: no image found\n", What, (UINT64)Address));
}

STATIC
VOID
EFIAPI
LoggingResetSystem (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  UINTN  Caller;
  UINTN  Index;
  CHAR8  Text[128];

  if (!mBootServicesGone) {
    Caller = (UINTN)__builtin_return_address (0);
    DEBUG ((DEBUG_WARN, "Woa64RebootMode: ResetSystem(%a, status 0x%lx (%r), %lu data bytes) called from 0x%lx\n",
            ResetTypeName (ResetType), (UINT64)ResetStatus, ResetStatus, (UINT64)DataSize, (UINT64)Caller));
    if ((ResetData != NULL) && (DataSize >= sizeof (CHAR16))) {
      // the data starts with a CHAR16 string (the reason), possibly followed by a GUID / binary
      for (Index = 0; Index < ARRAY_SIZE (Text) - 1 && Index < DataSize / sizeof (CHAR16); Index++) {
        CHAR16  C = ((CHAR16 *)ResetData)[Index];
        if (C == 0) {
          break;
        }

        Text[Index] = (C >= 0x20 && C < 0x7F) ? (CHAR8)C : '.';
      }

      Text[Index] = 0;
      DEBUG ((DEBUG_WARN, "Woa64RebootMode: reset reason string: \"%a\"\n", Text));
    }

    // who: the caller's image, then the frame-pointer chain (Windows ARM64 code keeps x29 frames: {x29, x30})
    LogImageOf ("caller", Caller);
    {
      UINTN  *Frame = (UINTN *)__builtin_frame_address (0);
      UINTN  Depth;

      for (Depth = 0; Depth < 12 && Frame != NULL && ((UINTN)Frame & 7) == 0 && (UINTN)Frame > SIZE_1MB; Depth++) {
        if (Frame[1] == 0) {
          break;
        }

        LogImageOf ("frame", Frame[1]);
        if (Frame[0] <= (UINTN)Frame) {
          break;
        }

        Frame = (UINTN *)Frame[0];
      }
    }

    PmuAccess (PMU_REG_WRITE, REBOOT_MODE_BOOTLOADER);
    DEBUG ((DEBUG_WARN, "Woa64RebootMode: reboot mode 0x%x set (reads back 0x%lx); resetting WARM (keeps the mode)\n",
            REBOOT_MODE_BOOTLOADER, PmuAccess (PMU_REG_READ, 0)));
    // a warm reset: the cold one (boot 5) cleared the mode and the bootloader went on to Android
    mOriginalResetSystem (EfiResetWarm, ResetStatus, DataSize, ResetData);
  }

  mOriginalResetSystem (ResetType, ResetStatus, DataSize, ResetData);
}

//
// Variable services as the boot applications see them (from ReadyToBoot to ExitBootServices): every call logged
// with name, attributes, size and status. Bring-up: mobilestartup gives up (resets) when one of its steps fails.
//
STATIC EFI_GET_VARIABLE  mOriginalGetVariable;
STATIC EFI_SET_VARIABLE  mOriginalSetVariable;
STATIC BOOLEAN           mTraceVariables;

STATIC
EFI_STATUS
EFIAPI
TracingGetVariable (
  IN     CHAR16    *VariableName,
  IN     EFI_GUID  *VendorGuid,
  OUT    UINT32    *Attributes OPTIONAL,
  IN OUT UINTN     *DataSize,
  OUT    VOID      *Data OPTIONAL
  )
{
  EFI_STATUS  Status;
  UINTN       Asked;

  Asked  = (DataSize != NULL) ? *DataSize : 0;
  Status = mOriginalGetVariable (VariableName, VendorGuid, Attributes, DataSize, Data);
  if (mTraceVariables && !mBootServicesGone) {
    DEBUG ((DEBUG_WARN, "Woa64RebootMode: GetVariable(%s, %g, buffer %lu) = %r, size %lu\n", VariableName, VendorGuid,
            (UINT64)Asked, Status, (UINT64)((DataSize != NULL) ? *DataSize : 0)));
  }

  return Status;
}

STATIC
EFI_STATUS
EFIAPI
TracingSetVariable (
  IN CHAR16    *VariableName,
  IN EFI_GUID  *VendorGuid,
  IN UINT32    Attributes,
  IN UINTN     DataSize,
  IN VOID      *Data
  )
{
  EFI_STATUS  Status;

  Status = mOriginalSetVariable (VariableName, VendorGuid, Attributes, DataSize, Data);
  if (mTraceVariables && !mBootServicesGone) {
    DEBUG ((DEBUG_WARN, "Woa64RebootMode: SetVariable(%s, %g, attr 0x%x, size %lu) = %r\n", VariableName, VendorGuid,
            Attributes, (UINT64)DataSize, Status));
  }

  return Status;
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  // wrapped here, not at entry: the variable architectural protocol is installed by then
  if (mOriginalGetVariable == NULL) {
    mOriginalGetVariable = gRT->GetVariable;
    mOriginalSetVariable = gRT->SetVariable;
    gRT->GetVariable     = TracingGetVariable;
    gRT->SetVariable     = TracingSetVariable;
    gRT->Hdr.CRC32       = 0;
    gBS->CalculateCrc32 (gRT, gRT->Hdr.HeaderSize, &gRT->Hdr.CRC32);
  }

  mTraceVariables = TRUE;
  DEBUG ((DEBUG_WARN, "Woa64RebootMode: ReadyToBoot: tracing variable services until ExitBootServices\n"));
}

STATIC
VOID
EFIAPI
OnExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mBootServicesGone = TRUE;

  // This is boot services code: the OS reclaims it, and SetVirtualAddressMap does not convert pointers into it. The
  // wrappers must be out of the runtime services table before the OS gets it, or its ResetSystem, GetVariable and
  // SetVariable calls go nowhere (Windows' restart then ends in the HAL's breakpoint, bugcheck 0x7E).
  gRT->ResetSystem = mOriginalResetSystem;
  if (mOriginalGetVariable != NULL) {
    gRT->GetVariable = mOriginalGetVariable;
    gRT->SetVariable = mOriginalSetVariable;
  }

  gRT->Hdr.CRC32 = 0;
  gBS->CalculateCrc32 (gRT, gRT->Hdr.HeaderSize, &gRT->Hdr.CRC32);
}

EFI_STATUS
EFIAPI
Woa64RebootModeDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_EVENT  Event;

  DEBUG ((DEBUG_WARN, "Woa64RebootMode: reboot mode as the bootloader left it: 0x%lx; 0x%x is set at ExitBootServices\n",
          PmuAccess (PMU_REG_READ, 0), REBOOT_MODE_BOOTLOADER));

  // wrap ResetSystem (the depex has the reset architectural protocol, so gRT's entry is the real one)
  mOriginalResetSystem    = gRT->ResetSystem;
  gRT->ResetSystem        = LoggingResetSystem;
  gRT->Hdr.CRC32          = 0;
  gBS->CalculateCrc32 (gRT, gRT->Hdr.HeaderSize, &gRT->Hdr.CRC32);
  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_NOTIFY, OnExitBootServices, NULL, &gEfiEventExitBootServicesGuid, &Event);
  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &Event);

  return gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnBeforeExitBootServices, NULL,
                             &gEfiEventBeforeExitBootServicesGuid, &mBeforeExitBootServicesEvent);
}
