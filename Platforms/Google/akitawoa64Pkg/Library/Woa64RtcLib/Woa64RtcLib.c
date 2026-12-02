/**
  The woa64 firmware's clock: a base date fixed at build time plus the time the architectural counter has counted.

  The shared firmware's RTC library is a placeholder (a constant 2019 date, day 0). Windows' boot manager and loader
  read the clock early, and the 14901 build's binaries are signed with a development certificate valid from
  2015-10-28 to 2017-01-28, so the woa64 firmware gives a date in that window: PcdWoa64RtcBase (Unix seconds; the
  WOA64_RTC_BASE switch of akitawoa64.dsc, 2016-09-01 12:00:00 UTC by default) plus CNTPCT_EL0 / CNTFRQ_EL0.
  SetTime is taken as an offset kept in RAM until the next boot (no battery-backed store yet; the phone's PMIC RTC is
  not read). Everything here is system registers and arithmetic: safe as a runtime service under the OS.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>
#include <Library/ArmGenericTimerCounterLib.h>
#include <Library/PcdLib.h>
#include <Library/RealTimeClockLib.h>

STATIC INT64  mOffset;          // seconds added by SetTime

STATIC
UINT64
NowUnix (
  VOID
  )
{
  UINT64  Freq = ArmGenericTimerGetTimerFreq ();

  if (Freq == 0) {
    Freq = 24576000;            // zuma's arch timer, if CNTFRQ_EL0 was left unset
  }

  return (UINT64)((INT64)(FixedPcdGet64 (PcdWoa64RtcBase) + ArmGenericTimerGetSystemCount () / Freq) + mOffset);
}

// days since 1970-01-01 <-> civil date (Howard Hinnant's algorithms)
STATIC
VOID
CivilFromDays (
  IN  INT64   Z,
  OUT UINT16  *Year,
  OUT UINT8   *Month,
  OUT UINT8   *Day
  )
{
  INT64   Era, Doe, Yoe, Y, Doy, Mp;

  Z  += 719468;
  Era = (Z >= 0 ? Z : Z - 146096) / 146097;
  Doe = Z - Era * 146097;
  Yoe = (Doe - Doe / 1460 + Doe / 36524 - Doe / 146096) / 365;
  Y   = Yoe + Era * 400;
  Doy = Doe - (365 * Yoe + Yoe / 4 - Yoe / 100);
  Mp  = (5 * Doy + 2) / 153;
  *Day   = (UINT8)(Doy - (153 * Mp + 2) / 5 + 1);
  *Month = (UINT8)(Mp < 10 ? Mp + 3 : Mp - 9);
  *Year  = (UINT16)(Y + (*Month <= 2));
}

STATIC
INT64
DaysFromCivil (
  IN UINT16  Year,
  IN UINT8   Month,
  IN UINT8   Day
  )
{
  INT64  Y   = (INT64)Year - (Month <= 2);
  INT64  Era = (Y >= 0 ? Y : Y - 399) / 400;
  INT64  Yoe = Y - Era * 400;
  INT64  Doy = (153 * (Month > 2 ? Month - 3 : Month + 9) + 2) / 5 + Day - 1;
  INT64  Doe = Yoe * 365 + Yoe / 4 - Yoe / 100 + Doy;

  return Era * 146097 + Doe - 719468;
}

EFI_STATUS
EFIAPI
LibGetTime (
  OUT EFI_TIME               *Time,
  OUT EFI_TIME_CAPABILITIES  *Capabilities
  )
{
  UINT64  Secs;

  if (Time == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (Capabilities != NULL) {
    Capabilities->Resolution = 1;
    Capabilities->Accuracy   = 50000000;     // 50 ppm, in ppm * 1e6
    Capabilities->SetsToZero = FALSE;
  }

  Secs = NowUnix ();
  CivilFromDays ((INT64)(Secs / 86400), &Time->Year, &Time->Month, &Time->Day);
  Secs            %= 86400;
  Time->Hour       = (UINT8)(Secs / 3600);
  Time->Minute     = (UINT8)((Secs % 3600) / 60);
  Time->Second     = (UINT8)(Secs % 60);
  Time->Nanosecond = 0;
  Time->TimeZone   = EFI_UNSPECIFIED_TIMEZONE;
  Time->Daylight   = 0;
  Time->Pad1       = 0;
  Time->Pad2       = 0;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
LibSetTime (
  IN EFI_TIME  *Time
  )
{
  INT64  Want;

  if ((Time == NULL) || (Time->Year < 1970) || (Time->Year > 9999) || (Time->Month < 1) || (Time->Month > 12) ||
      (Time->Day < 1) || (Time->Day > 31) || (Time->Hour > 23) || (Time->Minute > 59) || (Time->Second > 59))
  {
    return EFI_INVALID_PARAMETER;
  }

  Want = DaysFromCivil (Time->Year, Time->Month, Time->Day) * 86400 + Time->Hour * 3600 + Time->Minute * 60 +
         Time->Second;
  if ((Time->TimeZone != EFI_UNSPECIFIED_TIMEZONE) && (Time->TimeZone >= -1440) && (Time->TimeZone <= 1440)) {
    Want += (INT64)Time->TimeZone * 60;      // UEFI: local time = UTC - TimeZone minutes
  }

  mOffset += Want - (INT64)NowUnix ();
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
LibGetWakeupTime (
  OUT BOOLEAN   *Enabled,
  OUT BOOLEAN   *Pending,
  OUT EFI_TIME  *Time
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
LibSetWakeupTime (
  IN  BOOLEAN   Enabled,
  OUT EFI_TIME  *Time
  )
{
  return EFI_UNSUPPORTED;
}

EFI_STATUS
EFIAPI
LibRtcInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return EFI_SUCCESS;
}
