/**
  Post-mortem of a dead Windows boot: a full RAM dump to the Data partition (overwriting what is there).

  Bring-up only, in a separate woa64 firmware image (WOA64_POSTMORTEM = TRUE), RAM-booted with fastboot right after a
  Windows boot died and the phone warm-reset into fastboot (the watchdog's reset keeps DRAM; booting Android would
  not). At ReadyToBoot (the storage stack is up) it:
  1. looks for the 14901 ntoskrnl image in system memory (its PE header: TimeDateStamp + SizeOfImage) and logs its
     physical base and KiBugCheckData (rva 0x2C19A0): a bugcheck or a hang, answered in the pstore log;
  2. writes every system-memory range of the GCD map, raw, to the Data partition (a Windows volume: the firmware may
     write it): block 0 is a header ("AKWPDUMP", then { base, length, first block } per range), data from block 1;
  3. resets the phone (cold), so it comes back in Android, where the dump is read from the partition.
  The memory this firmware itself occupies is lost, the rest is what the dead OS left. The watchdogs are reloaded by
  hand while dumping (the timer that kicks them may not get to run while this callback is busy).

  Only woa64's firmware (akitawoa64Pkg) has this driver, and only when WOA64_POSTMORTEM is TRUE.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Pi/PiDxeCis.h>
#include <Guid/EventGroup.h>
#include <Protocol/BlockIo.h>
#include <Protocol/MemoryAttribute.h>
#include <Protocol/PartitionInfo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define DUMP_PARTITION      L"Data"
#define DUMP_MAGIC          SIGNATURE_64 ('A', 'K', 'W', 'P', 'D', 'U', 'M', 'P')
#define DUMP_CHUNK          SIZE_4MB
#define DUMP_MAX_RANGES     64

// the 14901 ntoskrnl.exe (MobileOS arm64 fre 10.0.14901.1000)
#define NT_PE_OFFSET        0xF8
#define NT_TIMEDATESTAMP    0x57A58BEE
#define NT_SIZEOFIMAGE      0x810000
#define NT_KIBUGCHECKDATA   0x2C19A0

// Samsung watchdogs (see Woa64WatchdogDxe)
#define WDT_WTCON           0x00
#define WDT_WTDAT           0x04
#define WDT_WTCNT           0x08

#pragma pack(1)
typedef struct {
  UINT64    Base;
  UINT64    Length;
  UINT64    FirstBlock;      // in the partition's blocks
} DUMP_RANGE;

typedef struct {
  UINT64        Magic;
  UINT32        Version;     // 1
  UINT32        BlockSize;
  UINT32        RangeCount;
  UINT32        Reserved;
  UINT64        NtBase;      // physical base of ntoskrnl found, 0 if none
  UINT64        BugCheck[5]; // KiBugCheckData as found
  DUMP_RANGE    Range[DUMP_MAX_RANGES];
} DUMP_HEADER;
#pragma pack()

STATIC EFI_EVENT                      mReadyToBootEvent;
STATIC EFI_MEMORY_ATTRIBUTE_PROTOCOL  *mMemAttr;
STATIC UINT8                          *mBounce;      // DUMP_CHUNK bytes: chunks with unmapped pages
STATIC UINT64                         mUnmapped;     // bytes written as zeros (not mapped: guard pages etc.)

//
// Can the range be read? Not if any page of it is unmapped or read-protected (guard pages: a read faults).
// Without the memory attribute protocol everything is assumed readable.
//
STATIC
BOOLEAN
IsReadable (
  IN UINT64  Base,
  IN UINT64  Length
  )
{
  UINT64  Attributes;

  if (mMemAttr == NULL) {
    return TRUE;
  }

  if (EFI_ERROR (mMemAttr->GetMemoryAttributes (mMemAttr, Base, Length, &Attributes))) {
    return FALSE;     // EFI_NO_MAPPING: unmapped, or attributes differ inside the range
  }

  return (Attributes & EFI_MEMORY_RP) == 0;
}

//
// The data to write for [Base, Base + Size): the memory itself when all of it is readable, else a copy in the bounce
// buffer with the unreadable pages zeroed.
//
STATIC
VOID *
ChunkData (
  IN UINT64  Base,
  IN UINTN   Size
  )
{
  UINTN  Offset;

  if (IsReadable (Base, Size)) {
    return (VOID *)(UINTN)Base;
  }

  for (Offset = 0; Offset < Size; Offset += SIZE_4KB) {
    if (IsReadable (Base + Offset, SIZE_4KB)) {
      CopyMem (mBounce + Offset, (VOID *)(UINTN)(Base + Offset), SIZE_4KB);
    } else {
      ZeroMem (mBounce + Offset, SIZE_4KB);
      mUnmapped += SIZE_4KB;
    }
  }

  return mBounce;
}

STATIC
VOID
KickWatchdogs (
  VOID
  )
{
  STATIC CONST UINTN  Base[] = { 0x10060000, 0x10070000 };
  UINTN               Index;

  for (Index = 0; Index < ARRAY_SIZE (Base); Index++) {
    if ((MmioRead32 (Base[Index] + WDT_WTCON) & 0x21) == 0x21) {
      MmioWrite32 (Base[Index] + WDT_WTCNT, MmioRead32 (Base[Index] + WDT_WTDAT));
    }
  }
}

//
// The Data partition's BlockIo (the partition driver puts PartitionInfo and BlockIo on the same handle)
//
STATIC
EFI_BLOCK_IO_PROTOCOL *
FindDumpPartition (
  VOID
  )
{
  EFI_HANDLE                   *Handles;
  UINTN                        Count;
  UINTN                        Index;
  EFI_PARTITION_INFO_PROTOCOL  *Info;
  EFI_BLOCK_IO_PROTOCOL        *BlockIo;

  BlockIo = NULL;

  // at ReadyToBoot BDS has connected only the boot option's device path: connect everything (twice: the partition
  // driver binds to the SCSI disks the first round creates), so every GPT partition of every LUN has its handle
  if (!EFI_ERROR (gBS->LocateHandleBuffer (AllHandles, NULL, NULL, &Count, &Handles))) {
    for (Index = 0; Index < Count; Index++) {
      gBS->ConnectController (Handles[Index], NULL, NULL, TRUE);
    }

    FreePool (Handles);
  }

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPartitionInfoProtocolGuid, NULL, &Count, &Handles))) {
    return NULL;
  }

  for (Index = 0; Index < Count && BlockIo == NULL; Index++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPartitionInfoProtocolGuid, (VOID **)&Info)) ||
        (Info->Type != PARTITION_TYPE_GPT) || (StrCmp (Info->Info.Gpt.PartitionName, DUMP_PARTITION) != 0))
    {
      continue;
    }

    gBS->HandleProtocol (Handles[Index], &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo);
  }

  FreePool (Handles);
  return BlockIo;
}

//
// ntoskrnl's image header, page by page through one range
//
STATIC
UINT64
FindNt (
  IN UINT64  Base,
  IN UINT64  Length
  )
{
  UINT64  Page;
  UINT8   *P;

  for (Page = ALIGN_VALUE (Base, SIZE_4KB); Page + SIZE_4KB <= Base + Length; Page += SIZE_4KB) {
    // a whole 4 MiB stretch at a time when it is readable, page by page where it is not
    if (((Page & (DUMP_CHUNK - 1)) == 0) && (Page + DUMP_CHUNK <= Base + Length) && IsReadable (Page, DUMP_CHUNK)) {
      // fast path: nothing to skip in this chunk
    } else if (!IsReadable (Page, SIZE_4KB)) {
      continue;
    }

    P = (UINT8 *)(UINTN)Page;
    if ((P[0] == 'M') && (P[1] == 'Z') && (ReadUnaligned32 ((UINT32 *)(P + 0x3C)) == NT_PE_OFFSET) &&
        (ReadUnaligned32 ((UINT32 *)(P + NT_PE_OFFSET)) == SIGNATURE_32 ('P', 'E', 0, 0)) &&
        (ReadUnaligned32 ((UINT32 *)(P + NT_PE_OFFSET + 8)) == NT_TIMEDATESTAMP) &&
        (ReadUnaligned32 ((UINT32 *)(P + NT_PE_OFFSET + 0x18 + 0x38)) == NT_SIZEOFIMAGE))
    {
      return Page;
    }
  }

  return 0;
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  *Map;
  UINTN                            MapCount;
  UINTN                            Index;
  EFI_BLOCK_IO_PROTOCOL            *BlockIo;
  DUMP_HEADER                      *Header;
  UINT32                           BlockSize;
  UINT64                           Block;
  UINT64                           Done;
  UINT64                           Total;
  UINT64                           Nt;
  UINT64                           *Bc;
  UINTN                            Size;
  EFI_STATUS                       Status;

  gBS->CloseEvent (Event);

  // This callback never returns (it resets), so drop from TPL_CALLBACK to TPL_APPLICATION: the protocol-notify
  // callbacks that connecting the partitions triggers (ZumaUfsDxe builds its write whitelist in one) only run below
  // TPL_CALLBACK. At TPL_CALLBACK the whitelist stayed empty and the write to the dump partition was refused.
  gBS->RestoreTPL (TPL_APPLICATION);
  KickWatchdogs ();
  DEBUG ((DEBUG_WARN, "Woa64PostMortem: post-mortem firmware: dumping RAM, then resetting (no OS boot)\n"));

  if (EFI_ERROR (gDS->GetMemorySpaceMap (&MapCount, &Map))) {
    DEBUG ((DEBUG_ERROR, "Woa64PostMortem: no GCD memory map\n"));
    return;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID **)&mMemAttr))) {
    mMemAttr = NULL;
    DEBUG ((DEBUG_WARN, "Woa64PostMortem: no memory attribute protocol: assuming all system memory is mapped\n"));
  }

  mBounce = AllocatePages (EFI_SIZE_TO_PAGES (DUMP_CHUNK));
  Header  = AllocateZeroPool (sizeof (DUMP_HEADER) < SIZE_4KB ? SIZE_4KB : sizeof (DUMP_HEADER));
  BlockIo = FindDumpPartition ();
  if ((Header == NULL) || (BlockIo == NULL) || (mBounce == NULL)) {
    DEBUG ((DEBUG_ERROR, "Woa64PostMortem: partition \"%s\" %a\n", DUMP_PARTITION, BlockIo ? "ok" : "NOT FOUND"));
    goto Reset;
  }

  BlockSize         = BlockIo->Media->BlockSize;
  Header->Magic     = DUMP_MAGIC;
  Header->Version   = 1;
  Header->BlockSize = BlockSize;
  Block             = 1;
  Total             = 0;

  // ranges, and the kernel
  for (Index = 0; Index < MapCount && Header->RangeCount < DUMP_MAX_RANGES; Index++) {
    if (Map[Index].GcdMemoryType != EfiGcdMemoryTypeSystemMemory) {
      continue;
    }

    Header->Range[Header->RangeCount].Base       = Map[Index].BaseAddress;
    Header->Range[Header->RangeCount].Length     = Map[Index].Length;
    Header->Range[Header->RangeCount].FirstBlock = Block;
    DEBUG ((DEBUG_WARN, "Woa64PostMortem: range %u: 0x%lx +0x%lx -> block %lu\n", Header->RangeCount,
            Map[Index].BaseAddress, Map[Index].Length, Block));
    Block += DivU64x32 (Map[Index].Length + BlockSize - 1, BlockSize);
    Total += Map[Index].Length;
    if (Header->NtBase == 0) {
      Nt = FindNt (Map[Index].BaseAddress, Map[Index].Length);
      if (Nt != 0) {
        Header->NtBase = Nt;
        Bc             = (UINT64 *)(UINTN)(Nt + NT_KIBUGCHECKDATA);
        CopyMem (Header->BugCheck, Bc, sizeof (Header->BugCheck));
      }
    }

    Header->RangeCount++;
    KickWatchdogs ();
  }

  if (Header->NtBase != 0) {
    DEBUG ((DEBUG_WARN, "Woa64PostMortem: ntoskrnl at physical 0x%lx; KiBugCheckData: %08lx (%lx, %lx, %lx, %lx)\n",
            Header->NtBase, Header->BugCheck[0] & 0xFFFFFFFF, Header->BugCheck[1], Header->BugCheck[2],
            Header->BugCheck[3], Header->BugCheck[4]));
  } else {
    DEBUG ((DEBUG_WARN, "Woa64PostMortem: no ntoskrnl image in RAM (never loaded, or overwritten)\n"));
  }

  if (MultU64x32 (Block, BlockSize) > MultU64x32 (BlockIo->Media->LastBlock + 1, BlockSize)) {
    DEBUG ((DEBUG_ERROR, "Woa64PostMortem: %lu MiB do not fit in \"%s\"\n", Total >> 20, DUMP_PARTITION));
    goto Reset;
  }

  Status = BlockIo->WriteBlocks (BlockIo, BlockIo->Media->MediaId, 0, ALIGN_VALUE (sizeof (DUMP_HEADER), BlockSize),
                                 Header);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Woa64PostMortem: header write failed: %r\n", Status));
    goto Reset;
  }

  // the ranges, in chunks
  Done = 0;
  for (Index = 0; Index < Header->RangeCount; Index++) {
    UINT64  Offset;

    for (Offset = 0; Offset < Header->Range[Index].Length; Offset += Size) {
      Size = (UINTN)MIN ((UINT64)DUMP_CHUNK, Header->Range[Index].Length - Offset);
      Size = ALIGN_VALUE (Size, BlockSize);
      KickWatchdogs ();
      Status = BlockIo->WriteBlocks (BlockIo, BlockIo->Media->MediaId,
                                     Header->Range[Index].FirstBlock + DivU64x32 (Offset, BlockSize), Size,
                                     ChunkData (Header->Range[Index].Base + Offset, Size));
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "Woa64PostMortem: write at 0x%lx failed: %r (skipped)\n",
                Header->Range[Index].Base + Offset, Status));
      }

      Done += Size;
      if ((Done % SIZE_512MB) == 0) {
        DEBUG ((DEBUG_WARN, "Woa64PostMortem: %lu of %lu MiB\n", Done >> 20, Total >> 20));
      }
    }
  }

  BlockIo->FlushBlocks (BlockIo);
  DEBUG ((DEBUG_WARN, "Woa64PostMortem: done, %lu MiB in %u ranges written to \"%s\" (%lu KiB unmapped, zeroed)\n",
          Done >> 20, Header->RangeCount, DUMP_PARTITION, mUnmapped >> 10));

Reset:
  DEBUG ((DEBUG_WARN, "Woa64PostMortem: resetting\n"));
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

EFI_STATUS
EFIAPI
Woa64PostMortemDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  DEBUG ((DEBUG_WARN, "Woa64PostMortem: armed: RAM goes to \"%s\" at ReadyToBoot\n", DUMP_PARTITION));
  return gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid,
                             &mReadyToBootEvent);
}
