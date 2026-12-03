/**
  A small EL2 monitor that stays under Windows and writes what it sees to pstore.

  Google's bootloader starts the firmware at EL2. Windows on ARM64 phones (Qualcomm) has always started at EL1 under
  the vendor's hypervisor, and on akita Windows' screen stays black, so nothing shows how far its kernel gets. This
  driver keeps EL2 for itself and runs Windows at EL1 the way those phones do:

  - At ReadyToBoot the boot CPU drops to EL1 (same page tables, caches, stack, interrupt mask) and the firmware goes
    on there, EL2 left with this monitor's vectors and its own identity map: Windows' boot applications then start at
    EL1. (Dropping later, at ExitBootServices, fails: started at EL2 they keep a stub of their own at EL2 and call it
    with HVC #1 after ExitBootServices.) ExitBootServices is wrapped only to log the hand-over.
  - SMCs from EL1 trap (HCR_EL2.TSC): PSCI calls are logged and passed to the secure firmware. CPU_ON, CPU_SUSPEND and
    SYSTEM_SUSPEND get the monitor's trampoline as the entry point, so every CPU that starts or wakes comes back
    through EL2 and enters Windows at EL1 too (the secure firmware would otherwise start it at EL2, in Windows' code).
  - WFI traps (HCR_EL2.TWI): about once a second per CPU the monitor logs where the CPU idles. WFI is emulated: the
    monitor waits until an interrupt is pending or a millisecond passed, then resumes after the WFI.
  - Writes to EL1's MMU registers trap (HCR_EL2.TVM) for the first ones on each CPU: the loader's and the kernel's
    paging setup, step by step.
  - HVC answers SMCCC NOT_SUPPORTED.
  Every 5 s a summary line gives each CPU's counters and last trap address: a CPU that stops trapping shows there.

  The log goes into the ramoops console zone (0xFD3FF000; the firmware's own log is in the pmsg zone after it), which
  Android shows after the next warm reset as /sys/fs/pstore/console-ramoops-0.

  This driver is a runtime driver so that its code and data stay in memory the OS leaves alone. The OS relocates it
  for its virtual map at SetVirtualAddressMap; EL2 keeps running it at its physical address, which is why the EL2
  paths use no absolute pointers (PC-relative code and plain integers only) and are built without FP/SIMD registers.

  Only woa64's firmware (akitawoa64Pkg) has this driver, when WOA64_EL2MON is TRUE.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/LoadedImage.h>

#define NCPU              9                    // akita: MPIDR Aff1 0..8
#define EL2_STACK_SIZE    0x4000               // as El2Monitor.S
#define CNT_FREQ          24576000ULL          // CNTFRQ_EL0 on zuma
#define CON_BASE          0xFD3FF000ULL        // ramoops console zone (Include/Pstore.h: pmsg follows at +2 MiB)
#define CON_SIZE          0x200000ULL
#define CON_SIGNATURE     0x43474244u          // "DBGC"
#define CON_DATA_SIZE     ((UINT32)(CON_SIZE - 12))

#define TVM_BUDGET_BOOT   600                 // MMU register writes logged on the boot CPU (loader + kernel)
#define TVM_BUDGET        40                   // ... on the others
#define SUSPEND_BUDGET    30                   // CPU_SUSPEND calls logged per CPU
#define OTHER_BUDGET      30                   // unexpected traps logged per CPU
#define SUMMARY_PERIOD    (5 * CNT_FREQ)
#define HVC_HELLO         0x4157               // the HVC the boot CPU makes right after the drop: proves the trap path

#define HCR_RW            (1ULL << 31)
#define HCR_TVM           (1ULL << 26)
#define HCR_TSC           (1ULL << 19)
#define HCR_TWI           (1ULL << 13)
#define HCR_APK           (1ULL << 40)
#define HCR_API           (1ULL << 41)

typedef struct {
  UINT64    X[31];
  UINT64    Elr;
  UINT64    Spsr;
  UINT64    Pad;
} EL2_FRAME;                                   // 0x110, as El2Monitor.S

typedef struct {
  UINT64    Hcr;
  UINT64    Sctlr;
  UINT64    Tcr;
  UINT64    Mair;
  UINT64    Ttbr0;
  UINT64    Vbar;
  UINT64    Trampoline;
  UINT64    T0;                                // the counter at the drop: log times count from here
} EL2_REGS;                                    // offsets as El2Monitor.S

typedef struct {
  UINT64    Entry;                             // where this CPU enters Windows next (PSCI entry point)
  UINT64    Context;
  UINT64    Wfi;
  UINT64    Smc;
  UINT64    LastSample;
  UINT64    LastElr;
  UINT32    Tvm;
  UINT32    Suspend;
  UINT32    Other;
  UINT32    InFault;
} CORE_SLOT;                                   // 0x40, as El2Monitor.S

typedef struct {
  UINT32    Signature;
  UINT32    Start;
  UINT32    Size;
  UINT8     Data[];
} CON_ZONE;

// shared with El2Monitor.S (external linkage, reached there by adrp/add)
EL2_REGS   mEl2Regs;
CORE_SLOT  mCoreSlot[NCPU];
UINT8      mEl2Stack[NCPU * EL2_STACK_SIZE] __attribute__ ((aligned (16)));
UINT64     mEl2Pt[512] __attribute__ ((aligned (4096)));

STATIC volatile UINT32  mLogLock;
STATIC UINT64           mLastSummary;
STATIC UINT64           mImageBase;            // for cleaning the image to the point of coherency
STATIC UINT64           mImageSize;
STATIC EFI_EXIT_BOOT_SERVICES  mOrigExitBootServices;
STATIC EFI_EVENT               mReadyToBootEvent;
STATIC volatile BOOLEAN        mOsRunning;            // after ExitBootServices: WFI samples are logged from then on

VOID  Woa64El2Setup (UINT64 Cpu);
VOID  Woa64El2DropToEl1 (UINT64 Cpu);
VOID  Woa64El2Trampoline (UINT64 Cpu);
VOID  Woa64El2Smc (EL2_FRAME *Frame);
extern UINT8  Woa64El2Vectors[];

#define READ_SYSREG(Name)  ({ UINT64 _v; __asm__ volatile ("mrs %0, " #Name : "=r" (_v)); _v; })
#define WRITE_SYSREG(Name, V)  __asm__ volatile ("msr " #Name ", %0" : : "r" ((UINT64)(V)) : "memory")

STATIC
UINTN
ThisCpu (
  VOID
  )
{
  UINTN  Cpu = (READ_SYSREG (mpidr_el1) >> 8) & 0xFF;

  return (Cpu < NCPU) ? Cpu : NCPU - 1;
}

STATIC
VOID
CleanLine (
  UINT64  Address
  )
{
  __asm__ volatile ("dc civac, %0" : : "r" (Address & ~63ULL) : "memory");
}

//
// The console zone: a ring of text behind Linux's persistent RAM header, cleaned to memory as it is written (a warm
// reset keeps DRAM, not the caches)
//
STATIC
VOID
ConReset (
  VOID
  )
{
  volatile CON_ZONE  *Zone = (volatile CON_ZONE *)(UINTN)CON_BASE;

  Zone->Start     = 0;
  Zone->Size      = 0;
  Zone->Signature = CON_SIGNATURE;
  CleanLine (CON_BASE);
  __asm__ volatile ("dsb sy" : : : "memory");
}

STATIC
VOID
ConWrite (
  CONST CHAR8  *Text,
  UINTN        Length
  )
{
  volatile CON_ZONE  *Zone = (volatile CON_ZONE *)(UINTN)CON_BASE;
  UINT32             Start;
  UINT64             Line;
  UINT64             Address;

  if ((Zone->Signature != CON_SIGNATURE) || (Zone->Start >= CON_DATA_SIZE) || (Zone->Size > CON_DATA_SIZE)) {
    Zone->Start     = 0;
    Zone->Size      = 0;
    Zone->Signature = CON_SIGNATURE;
  }

  Start = Zone->Start;
  Line  = 0;
  while (Length-- > 0) {
    Zone->Data[Start] = (UINT8)*Text++;
    Address = (UINT64)(UINTN)&Zone->Data[Start];
    if ((Address & ~63ULL) != Line) {
      if (Line != 0) {
        CleanLine (Line);
      }

      Line = Address & ~63ULL;
    }

    Start = (Start + 1) % CON_DATA_SIZE;
    if (Zone->Size < CON_DATA_SIZE) {
      Zone->Size++;
    }
  }

  if (Line != 0) {
    CleanLine (Line);
  }

  Zone->Start = Start;
  CleanLine (CON_BASE);
  __asm__ volatile ("dsb sy" : : : "memory");
}

//
// A tiny formatter (no library: the EL2 paths must not reach code that holds absolute pointers): %x hex, %d decimal,
// %s string, %c character; every numeric argument is passed as a UINT64
//
STATIC
UINTN
PutNum (
  CHAR8   *Out,
  UINTN   Room,
  UINT64  Value,
  UINT32  Base,
  UINTN   MinDigits
  )
{
  CHAR8  Digits[24];
  UINTN  N = 0;
  UINTN  Len = 0;

  do {
    UINT32  D = (UINT32)(Value % Base);
    Digits[N++] = (CHAR8)((D < 10) ? ('0' + D) : ('a' + D - 10));
    Value /= Base;
  } while ((Value != 0) && (N < sizeof (Digits)));

  while (N < MinDigits && N < sizeof (Digits)) {
    Digits[N++] = '0';
  }

  while ((N > 0) && (Len < Room)) {
    Out[Len++] = Digits[--N];
  }

  return Len;
}

STATIC
UINTN
VFormat (
  CHAR8        *Out,
  UINTN        Room,
  CONST CHAR8  *Fmt,
  VA_LIST      Args
  )
{
  UINTN        Len = 0;
  CONST CHAR8  *S;

  for ( ; *Fmt != '\0' && Len < Room; Fmt++) {
    if (*Fmt != '%') {
      Out[Len++] = *Fmt;
      continue;
    }

    switch (*++Fmt) {
      case 'x':
        Len += PutNum (Out + Len, Room - Len, VA_ARG (Args, UINT64), 16, 1);
        break;
      case 'd':
        Len += PutNum (Out + Len, Room - Len, VA_ARG (Args, UINT64), 10, 1);
        break;
      case 's':
        for (S = VA_ARG (Args, CONST CHAR8 *); *S != '\0' && Len < Room; S++) {
          Out[Len++] = *S;
        }

        break;
      case 'c':
        Out[Len++] = (CHAR8)VA_ARG (Args, UINT64);
        break;
      case '\0':
        return Len;
      default:
        Out[Len++] = *Fmt;
        break;
    }
  }

  return Len;
}

STATIC
VOID
Log (
  UINTN        Cpu,
  CONST CHAR8  *Fmt,
  ...
  )
{
  CHAR8    Line[200];
  UINTN    Len;
  UINT64   Ticks;
  UINT64   Micro;
  VA_LIST  Args;

  Ticks = READ_SYSREG (cntpct_el0) - mEl2Regs.T0;
  Micro = (Ticks % CNT_FREQ) * 1000000ULL / CNT_FREQ;
  Len   = 0;
  Line[Len++] = '[';
  Len += PutNum (Line + Len, sizeof (Line) - Len, Ticks / CNT_FREQ, 10, 4);
  Line[Len++] = '.';
  Len += PutNum (Line + Len, sizeof (Line) - Len, Micro, 10, 6);
  Line[Len++] = ']';
  Line[Len++] = ' ';
  Line[Len++] = 'c';
  Line[Len++] = (CHAR8)('0' + Cpu);
  Line[Len++] = ' ';
  VA_START (Args, Fmt);
  Len += VFormat (Line + Len, sizeof (Line) - 1 - Len, Fmt, Args);
  VA_END (Args);
  Line[Len++] = '\n';

  while (__atomic_exchange_n (&mLogLock, 1, __ATOMIC_ACQUIRE) != 0) {
    while (mLogLock != 0) {
    }
  }

  ConWrite (Line, Len);
  __atomic_store_n (&mLogLock, 0, __ATOMIC_RELEASE);
}

STATIC
VOID
Summary (
  UINTN  Cpu
  )
{
  UINT64  Now = READ_SYSREG (cntpct_el0);
  UINTN   Index;

  if (Now - mLastSummary < SUMMARY_PERIOD) {
    return;
  }

  mLastSummary = Now;
  for (Index = 0; Index < NCPU; Index++) {
    CORE_SLOT  *S = &mCoreSlot[Index];

    if ((S->Wfi | S->Smc) != 0) {
      Log (Cpu, "summary: cpu%d wfi %d smc %d last trap at %x", (UINT64)Index, S->Wfi, S->Smc, S->LastElr);
    }
  }
}

STATIC
VOID
SetEntry (
  UINTN   Target,
  UINT64  Entry,
  UINT64  Context
  )
{
  mCoreSlot[Target].Entry   = Entry;
  mCoreSlot[Target].Context = Context;
  CleanLine ((UINT64)(UINTN)&mCoreSlot[Target]);           // the target reads it with its MMU off
  __asm__ volatile ("dsb sy" : : : "memory");
}

STATIC
VOID
HandleSmc (
  EL2_FRAME  *F,
  UINTN      Cpu
  )
{
  UINT32     Fid  = (UINT32)F->X[0];
  UINT64     A1   = F->X[1];
  UINT64     A2   = F->X[2];
  UINT64     A3   = F->X[3];
  CORE_SLOT  *Me  = &mCoreSlot[Cpu];
  UINTN      Target;

  Me->Smc++;
  switch (Fid) {
    case 0xC4000003:                                        // CPU_ON (target MPIDR, entry, context)
    case 0x84000003:
      Target = (UINTN)((A1 >> 8) & 0xFF);
      if (Target < NCPU) {
        SetEntry (Target, A2, A3);
        F->X[2] = mEl2Regs.Trampoline;
        F->X[3] = Target;
      }

      Woa64El2Smc (F);
      Log (Cpu, "psci CPU_ON(mpidr %x, entry %x, ctx %x) = %x", A1, A2, A3, F->X[0]);
      return;

    case 0xC4000001:                                        // CPU_SUSPEND (power state, entry, context)
    case 0x84000001:
      SetEntry (Cpu, A2, A3);
      F->X[2] = mEl2Regs.Trampoline;
      F->X[3] = Cpu;
      if (Me->Suspend < SUSPEND_BUDGET) {
        Log (Cpu, "psci CPU_SUSPEND(state %x, entry %x, ctx %x)", A1, A2, A3);
      }

      Me->Suspend++;
      Woa64El2Smc (F);                                      // returns only for a retention state
      return;

    case 0xC400000E:                                        // SYSTEM_SUSPEND (entry, context)
    case 0x8400000E:
      SetEntry (Cpu, A1, A2);
      F->X[1] = mEl2Regs.Trampoline;
      F->X[2] = Cpu;
      Log (Cpu, "psci SYSTEM_SUSPEND(entry %x, ctx %x)", A1, A2);
      Woa64El2Smc (F);
      return;

    case 0x84000008:
      Log (Cpu, "psci SYSTEM_OFF from %x", F->Elr);
      break;

    case 0x84000009:
      Log (Cpu, "psci SYSTEM_RESET from %x", F->Elr);
      break;

    default:
      break;
  }

  Woa64El2Smc (F);
  if ((Fid != 0x84000004) && (Fid != 0xC4000004)) {         // AFFINITY_INFO polls: not logged
    Log (Cpu, "smc %x(%x, %x, %x) = %x from %x", (UINT64)Fid, A1, A2, A3, F->X[0], F->Elr);
  }
}

STATIC
VOID
HandleWfi (
  EL2_FRAME  *F,
  UINTN      Cpu
  )
{
  CORE_SLOT  *Me = &mCoreSlot[Cpu];
  UINT64     Now = READ_SYSREG (cntpct_el0);
  UINT64     Deadline;

  Me->Wfi++;
  if (mOsRunning && (Now - Me->LastSample >= CNT_FREQ)) {
    Me->LastSample = Now;
    Log (Cpu, "wfi #%d at %x (lr %x)", Me->Wfi, F->Elr, F->X[30]);
  }

  // the WFI itself: until an IRQ or FIQ is pending (ISR_EL1 at EL2 shows the physical lines) or 1 ms passed
  Deadline = Now + CNT_FREQ / 1000;
  while (((READ_SYSREG (isr_el1) & 0xC0) == 0) && (READ_SYSREG (cntpct_el0) < Deadline)) {
  }
}

STATIC
CONST CHAR8 *
MsrName (
  UINT32  Key
  )
{
  switch (Key) {
    case 0x30100: return "SCTLR_EL1";
    case 0x30200: return "TTBR0_EL1";
    case 0x30201: return "TTBR1_EL1";
    case 0x30202: return "TCR_EL1";
    case 0x30510: return "AFSR0_EL1";
    case 0x30511: return "AFSR1_EL1";
    case 0x30520: return "ESR_EL1";
    case 0x30600: return "FAR_EL1";
    case 0x30A20: return "MAIR_EL1";
    case 0x30A30: return "AMAIR_EL1";
    case 0x30D01: return "CONTEXTIDR_EL1";
    default:      return NULL;
  }
}

STATIC
VOID
HandleMsr (
  EL2_FRAME  *F,
  UINTN      Cpu,
  UINT64     Esr
  )
{
  CORE_SLOT    *Me   = &mCoreSlot[Cpu];
  UINT32       Iss   = (UINT32)(Esr & 0x1FFFFFF);
  UINT32       Rt    = (Iss >> 5) & 0x1F;
  UINT32       Key   = (((Iss >> 20) & 3) << 16) | (((Iss >> 14) & 7) << 12) | (((Iss >> 10) & 0xF) << 8) |
                       (((Iss >> 1) & 0xF) << 4) | ((Iss >> 17) & 7);
  UINT64       Value = (Rt == 31) ? 0 : F->X[Rt];
  CONST CHAR8  *Name = MsrName (Key);
  UINT32       Budget = (Cpu == 0) ? TVM_BUDGET_BOOT : TVM_BUDGET;

  if ((Iss & 1) != 0) {                                     // a read: not trapped by TVM, unexpected
    Log (Cpu, "unexpected sysreg read trap, ESR %x at %x", Esr, F->Elr);
    if (Rt != 31) {
      F->X[Rt] = 0;
    }

    return;
  }

  switch (Key) {
    case 0x30100: WRITE_SYSREG (sctlr_el1, Value); break;
    case 0x30200: WRITE_SYSREG (ttbr0_el1, Value); break;
    case 0x30201: WRITE_SYSREG (ttbr1_el1, Value); break;
    case 0x30202: WRITE_SYSREG (tcr_el1, Value); break;
    case 0x30510: WRITE_SYSREG (afsr0_el1, Value); break;
    case 0x30511: WRITE_SYSREG (afsr1_el1, Value); break;
    case 0x30520: WRITE_SYSREG (esr_el1, Value); break;
    case 0x30600: WRITE_SYSREG (far_el1, Value); break;
    case 0x30A20: WRITE_SYSREG (mair_el1, Value); break;
    case 0x30A30: WRITE_SYSREG (amair_el1, Value); break;
    case 0x30D01: WRITE_SYSREG (contextidr_el1, Value); break;
    default: break;
  }

  __asm__ volatile ("isb" : : : "memory");
  if (Me->Tvm < Budget) {
    if (Name != NULL) {
      Log (Cpu, "msr %s, %x at %x", Name, Value, F->Elr);
    } else {
      Log (Cpu, "msr <sysreg %x>, %x at %x (not emulated)", (UINT64)Key, Value, F->Elr);
    }
  }

  if (++Me->Tvm == Budget) {
    Log (Cpu, "msr trace budget used up: MMU register writes no longer trapped on this cpu");
    WRITE_SYSREG (hcr_el2, READ_SYSREG (hcr_el2) & ~HCR_TVM);
    __asm__ volatile ("isb" : : : "memory");
  }
}

//
// Entered from El2Monitor.S
//
VOID
Woa64El2Sync (
  EL2_FRAME  *F
  )
{
  UINT64     Esr = READ_SYSREG (esr_el2);
  UINT32     Ec  = (UINT32)(Esr >> 26) & 0x3F;
  UINTN      Cpu = ThisCpu ();
  CORE_SLOT  *Me = &mCoreSlot[Cpu];

  Me->LastElr = F->Elr;
  switch (Ec) {
    case 0x17:                                              // SMC (AArch64): ELR is the SMC itself
    case 0x13:
      HandleSmc (F, Cpu);
      F->Elr += 4;
      break;

    case 0x16:                                              // HVC: ELR is already past it
    case 0x12:
      if ((Esr & 0xFFFF) == HVC_HELLO) {
        Log (Cpu, "monitor live: Windows runs at EL1, traps reach EL2 (from %x)", F->Elr - 4);
        F->X[0] = 0;
      } else {
        if (Me->Other < OTHER_BUDGET) {
          Log (Cpu, "hvc #%x x0 %x from %x: NOT_SUPPORTED", Esr & 0xFFFF, F->X[0], F->Elr - 4);
        }

        Me->Other++;
        F->X[0] = (UINT64)-1;
      }

      break;

    case 0x01:                                              // WFI
      HandleWfi (F, Cpu);
      F->Elr += 4;
      break;

    case 0x18:                                              // MSR to a trapped register
      HandleMsr (F, Cpu, Esr);
      F->Elr += 4;
      break;

    default:
      if (Me->Other < OTHER_BUDGET) {
        Log (Cpu, "unexpected trap: ESR %x ELR %x FAR %x SPSR %x: skipped", Esr, F->Elr, READ_SYSREG (far_el2), F->Spsr);
      }

      Me->Other++;
      F->Elr += 4;
      break;
  }

  Summary (Cpu);
}

VOID
Woa64El2Async (
  EL2_FRAME  *F
  )
{
  UINTN  Cpu = ThisCpu ();

  Log (Cpu, "unexpected interrupt/SError at EL2 (ESR %x, ELR %x, ISR %x): cpu stopped", READ_SYSREG (esr_el2), F->Elr,
       READ_SYSREG (isr_el1));
  for ( ; ;) {
    __asm__ volatile ("wfe");
  }
}

VOID
Woa64El2Fault (
  EL2_FRAME  *F
  )
{
  UINTN  Cpu = ThisCpu ();

  if (mCoreSlot[Cpu].InFault++ == 0) {
    Log (Cpu, "MONITOR FAULT: ESR %x ELR %x FAR %x: cpu stopped", READ_SYSREG (esr_el2), F->Elr, READ_SYSREG (far_el2));
  }

  for ( ; ;) {
    __asm__ volatile ("wfe");
  }
}

VOID
Woa64El2CpuStarted (
  UINT64  Cpu
  )
{
  CORE_SLOT  *Me = &mCoreSlot[Cpu];

  if ((Me->Wfi == 0) || (Me->Suspend < SUSPEND_BUDGET)) {
    Log ((UINTN)Cpu, "cpu%d at EL1 under the monitor, entering Windows at %x (ctx %x)", Cpu, Me->Entry, Me->Context);
  }
}

//
// Boot time
//
STATIC
VOID
BuildEl2State (
  VOID
  )
{
  UINTN   Index;
  UINT64  Block;

  // 39-bit identity map in 1 GiB blocks: MMIO (0-2 GiB) as Device-nGnRnE, DRAM (2-4 GiB, 34-42 GiB) normal WB,
  // nothing else. AF, AP[1] (RES1 at EL2), inner shareable for normal memory, XN for device memory.
  for (Index = 0; Index < 512; Index++) {
    Block = ((UINT64)Index << 30) | (1ULL << 10) | (1ULL << 6) | 1;
    if (Index < 2) {
      mEl2Pt[Index] = Block | (0ULL << 2) | (1ULL << 54);
    } else if ((Index < 4) || ((Index >= 34) && (Index < 42))) {
      mEl2Pt[Index] = Block | (1ULL << 2) | (3ULL << 8);
    } else {
      mEl2Pt[Index] = 0;
    }
  }

  mEl2Regs.Hcr        = HCR_RW | HCR_TSC | HCR_TWI | HCR_TVM | HCR_APK | HCR_API;
  mEl2Regs.Sctlr      = 0x30C5183DULL;                      // RES1 | M | C | SA | I
  mEl2Regs.Tcr        = 0x80823519ULL;                      // T0SZ 25, WBWA, inner shareable, 4K, PS 40-bit
  mEl2Regs.Mair       = 0xFF00ULL;                          // attr0 Device-nGnRnE, attr1 normal WBWA
  mEl2Regs.Ttbr0      = (UINT64)(UINTN)mEl2Pt;
  mEl2Regs.Vbar       = (UINT64)(UINTN)Woa64El2Vectors;
  mEl2Regs.Trampoline = (UINT64)(UINTN)Woa64El2Trampoline;
}

//
// ReadyToBoot: the firmware drops to EL1 before it starts the boot option, so Windows' boot applications (bootmgr,
// mobilestartup, winload) find themselves at EL1 from their first instruction. Started at EL2 they run their own code
// at EL1 under a stub of theirs at EL2 and climb back (HVC #1) for every firmware call -- which this monitor, owning
// EL2, cannot serve. At EL1 they take the path Windows phones always used.
//
STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINTN  Cpu = ThisCpu ();

  if (((READ_SYSREG (CurrentEL) >> 2) & 3) != 2) {
    return;                                                 // a later boot attempt: already dropped
  }

  mEl2Regs.T0 = READ_SYSREG (cntpct_el0);
  ConReset ();
  Log (Cpu, "EL2 monitor: ReadyToBoot, dropping the firmware to EL1; the boot option starts there");
  WriteBackDataCacheRange ((VOID *)(UINTN)mImageBase, (UINTN)mImageSize);   // other CPUs read it with the MMU off
  Woa64El2DropToEl1 (Cpu);
  __asm__ volatile ("mov x0, xzr\n hvc #0x4157" : : : "x0", "x1", "x2", "x3", "memory");
}

STATIC
EFI_STATUS
EFIAPI
El2ExitBootServices (
  IN EFI_HANDLE  ImageHandle,
  IN UINTN       MapKey
  )
{
  EFI_STATUS  Status;
  UINT64      Caller = (UINT64)(UINTN)RETURN_ADDRESS (0);

  Status = mOrigExitBootServices (ImageHandle, MapKey);
  if (!EFI_ERROR (Status)) {
    mOsRunning = TRUE;
    Log (ThisCpu (), "ExitBootServices done at EL%d (loader at %x): the OS owns the machine", (READ_SYSREG (CurrentEL) >> 2) & 3,
         Caller);
  }

  return Status;
}

EFI_STATUS
EFIAPI
Woa64El2MonitorEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_LOADED_IMAGE_PROTOCOL  *Image;
  UINT64                     El;

  El = (READ_SYSREG (CurrentEL) >> 2) & 3;
  if (El != 2) {
    DEBUG ((DEBUG_WARN, "Woa64El2Monitor: the firmware runs at EL%lu, not EL2: no monitor\n", El));
    return EFI_UNSUPPORTED;
  }

  if (EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Image))) {
    return EFI_UNSUPPORTED;
  }

  mImageBase = (UINT64)(UINTN)Image->ImageBase;
  mImageSize = Image->ImageSize;
  BuildEl2State ();

  mOrigExitBootServices  = gBS->ExitBootServices;
  gBS->ExitBootServices  = El2ExitBootServices;
  gBS->Hdr.CRC32         = 0;
  gBS->CalculateCrc32 ((UINT8 *)gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &mReadyToBootEvent);

  DEBUG ((DEBUG_WARN, "Woa64El2Monitor: armed (image %lx +%lx, vectors %lx, trampoline %lx): at ReadyToBoot the firmware "
                      "drops to EL1, the monitor's log goes to pstore console-ramoops-0\n", mImageBase, mImageSize,
          mEl2Regs.Vbar, mEl2Regs.Trampoline));
  return EFI_SUCCESS;
}
