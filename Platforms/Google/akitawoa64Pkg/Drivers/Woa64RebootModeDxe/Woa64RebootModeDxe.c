/**
  Bring-up: whatever resets the phone after the hand-off to the OS lands in fastboot.

  Android's pixel-reboot driver asks the bootloader for a boot target by writing a mode byte to the PMU's
  SYSIP_DAT0 (pmu_system_controller 0x15460000 + 0x810, through the secure "PMU register" SMC): 0xFC = bootloader.
  This driver writes 0xFC there just before ExitBootServices, so the next warm reset (the OS's PSCI reset, a
  bugcheck reboot, the watchdog) stops in fastboot with DRAM intact instead of booting Android, ready for the
  post-mortem image (Woa64PostMortemDxe). It also leaves a marker in the log that the OS loader got as far as
  ExitBootServices, and logs at entry what the bootloader left in the register.

  Only woa64's firmware (akitawoa64Pkg) has this driver, and only when WOA64_RESET_TO_FASTBOOT is TRUE.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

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

EFI_STATUS
EFIAPI
Woa64RebootModeDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  DEBUG ((DEBUG_WARN, "Woa64RebootMode: reboot mode as the bootloader left it: 0x%lx; 0x%x is set at ExitBootServices\n",
          PmuAccess (PMU_REG_READ, 0), REBOOT_MODE_BOOTLOADER));
  return gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnBeforeExitBootServices, NULL,
                             &gEfiEventBeforeExitBootServicesGuid, &mBeforeExitBootServicesEvent);
}
