/**
  The CPU clusters' watchdogs while the woa64 firmware runs.

  Google's bootloader hands over with a watchdog counting (Samsung WDT, watchdog_cl0@10060000 and
  watchdog_cl1@10070000); ZumaPkg leaves it running on purpose as the bring-up failsafe, so the phone restarts into
  Android (a warm reset: pstore keeps the firmware's log) when nothing gets further. Left alone it also cuts off
  everything that legitimately takes longer than one period: the UEFI Shell, a boot manager, a loader.

  This driver keeps the failsafe but on a budget:
  - every second it reloads the counter (WTCNT = WTDAT) of each watchdog that is enabled with its reset output on;
  - after WOA64_WDT_KICK_BUDGET seconds it stops, so a hung firmware or boot application is still reset, one period
    later;
  - at ExitBootServices it reloads the counters once and leaves them running: the OS gets one full period before the
    reset (bring-up: Windows does not service this watchdog yet; an ACPI WDAT table for it comes later).
  What the bootloader left in WTCON/WTDAT/WTCNT is logged, so the period can be read from the log.

  Only woa64's firmware (akitawoa64Pkg) has this driver; the ios firmware keeps ZumaPkg's behaviour unchanged.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>

//
// Samsung watchdog registers (as in ZumaPkg's PlatformRegisters.h, plus the data and count registers)
//
#define WDT_WTCON     0x00
#define WDT_WTDAT     0x04
#define WDT_WTCNT     0x08
#define WTCON_ENABLE  (1u << 5)
#define WTCON_RESET   (1u << 0)

//
// The two watchdogs (the firmware's memory map has them as "Watchdog CL0"/"Watchdog CL1")
//
STATIC CONST struct {
  CONST CHAR8    *Name;
  UINTN          Base;
} mWatchdogs[] = {
  { "CL0", 0x10060000 },
  { "CL1", 0x10070000 },
};

#define WOA64_WDT_KICK_PERIOD_100NS  (10 * 1000 * 1000)    // 1 s
#define WOA64_WDT_KICK_BUDGET        600                   // s of kicking before the failsafe is allowed to fire

STATIC EFI_EVENT  mKickEvent;
STATIC EFI_EVENT  mExitBootServicesEvent;
STATIC UINT32     mKicks;
STATIC BOOLEAN    mArmed[ARRAY_SIZE (mWatchdogs)];

STATIC
VOID
Reload (
  VOID
  )
{
  UINTN  Index;

  for (Index = 0; Index < ARRAY_SIZE (mWatchdogs); Index++) {
    if (mArmed[Index]) {
      MmioWrite32 (mWatchdogs[Index].Base + WDT_WTCNT, MmioRead32 (mWatchdogs[Index].Base + WDT_WTDAT));
    }
  }
}

STATIC
VOID
EFIAPI
KickWatchdogs (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (mKicks >= WOA64_WDT_KICK_BUDGET) {
    return;
  }

  Reload ();
  if (++mKicks == WOA64_WDT_KICK_BUDGET) {
    gBS->SetTimer (mKickEvent, TimerCancel, 0);
    DEBUG ((DEBUG_WARN, "Woa64Watchdog: kick budget of %u s used up: the watchdog resets the phone after one period\n",
            WOA64_WDT_KICK_BUDGET));
  }
}

STATIC
VOID
EFIAPI
OnExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  // no DEBUG here: ExitBootServices is under way. One reload: the OS starts with a full period.
  Reload ();
}

EFI_STATUS
EFIAPI
Woa64WatchdogDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINTN       Index;
  UINT32      Con;
  BOOLEAN     Any;
  EFI_STATUS  Status;

  Any = FALSE;
  for (Index = 0; Index < ARRAY_SIZE (mWatchdogs); Index++) {
    Con            = MmioRead32 (mWatchdogs[Index].Base + WDT_WTCON);
    mArmed[Index]  = (Con & (WTCON_ENABLE | WTCON_RESET)) == (WTCON_ENABLE | WTCON_RESET);
    Any           |= mArmed[Index];
    DEBUG ((DEBUG_WARN, "Woa64Watchdog: %a: WTCON 0x%08x WTDAT 0x%08x WTCNT 0x%08x (%a)\n", mWatchdogs[Index].Name, Con,
            MmioRead32 (mWatchdogs[Index].Base + WDT_WTDAT), MmioRead32 (mWatchdogs[Index].Base + WDT_WTCNT),
            mArmed[Index] ? "counting, resets: kicked" : "not armed: left alone"));
  }

  if (!Any) {
    return EFI_SUCCESS;
  }

  Reload ();
  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, KickWatchdogs, NULL, &mKickEvent);
  if (!EFI_ERROR (Status)) {
    Status = gBS->SetTimer (mKickEvent, TimerPeriodic, WOA64_WDT_KICK_PERIOD_100NS);
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Woa64Watchdog: no kick timer (%r): the bootloader's watchdog stays the failsafe\n", Status));
    return EFI_SUCCESS;
  }

  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_NOTIFY, OnExitBootServices, NULL, &gEfiEventExitBootServicesGuid,
                      &mExitBootServicesEvent);
  DEBUG ((DEBUG_WARN, "Woa64Watchdog: kicking every second for up to %u s, then the failsafe may fire\n",
          WOA64_WDT_KICK_BUDGET));
  return EFI_SUCCESS;
}
