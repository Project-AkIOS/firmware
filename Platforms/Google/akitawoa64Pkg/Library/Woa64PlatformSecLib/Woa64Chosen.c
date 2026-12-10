/**
  Woa64Chosen: /chosen/plat and a few /chosen/config properties of ABL's device tree, copied into a record in this
  module's data before anything can overwrite the tree (see Include/Woa64Chosen.h).

  Runs in SEC with the MMU off: every access to the tree is an aligned 32-bit read or a byte read, every write to the
  record a byte write (device memory faults on unaligned accesses). Every offset and length is checked against the
  tree's header; a tree that does not add up is left alone with a status saying why.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Woa64Chosen.h>

#define FDT_MAGIC        0xd00dfeedu
#define FDT_BEGIN_NODE   1u
#define FDT_END_NODE     2u
#define FDT_PROP         3u
#define FDT_NOP          4u
#define FDT_END          9u
#define FDT_MAX_SIZE     0x00400000u     // 4 MB: far above any real tree
#define FDT_MAX_TOKENS   200000u

UINT64  gWoa64AblTree = 0x5741424C54524545ULL;    // x0 at entry (Woa64PlatformHelper.S); initialised: in .data
UINT8   gWoa64Chosen[WOA64_CHOSEN_MAX] = { 1 };   // the record (initialised: in .data, not an unzeroed .bss)
UINT32  gWoa64ChosenSize = 1;

STATIC
UINT32
Be32 (
  IN UINTN  Address
  )
{
  UINT32  V = *(volatile UINT32 *)Address;

  return ((V & 0xffu) << 24) | ((V & 0xff00u) << 8) | ((V >> 8) & 0xff00u) | (V >> 24);
}

STATIC
VOID
Put (
  IN UINT32       Offset,
  IN CONST VOID   *Data,
  IN UINT32       Length
  )
{
  CONST volatile UINT8  *S = (CONST volatile UINT8 *)Data;
  UINT32                I;

  for (I = 0; I < Length; I++) {
    gWoa64Chosen[Offset + I] = S[I];
  }
}

STATIC
VOID
Put32 (
  IN UINT32  Offset,
  IN UINT32  Value
  )
{
  UINT32  I;

  for (I = 0; I < 4; I++) {
    gWoa64Chosen[Offset + I] = (UINT8)(Value >> (8 * I));
  }
}

STATIC
BOOLEAN
SameString (
  IN UINTN        Address,   // NUL-terminated, in the tree (already checked to end inside it)
  IN CONST CHAR8  *Name
  )
{
  UINTN  I;

  for (I = 0; Name[I] != 0; I++) {
    if (*(volatile CHAR8 *)(Address + I) != Name[I]) {
      return FALSE;
    }
  }

  return *(volatile CHAR8 *)(Address + I) == 0;
}

STATIC
BOOLEAN
ConfigWanted (
  IN UINTN  Name
  )
{
  return SameString (Name, "imei1") || SameString (Name, "imei2") || SameString (Name, "wlan_mac1") ||
         SameString (Name, "bt_addr");
}

/**
  The tree at gWoa64AblTree into gWoa64Chosen. Called once, first thing in PlatformInitialize.
**/
VOID
Woa64ChosenCapture (
  VOID
  )
{
  UINTN   Tree   = (UINTN)gWoa64AblTree;
  UINT32  Status = WOA64_CHOSEN_OK, Count = 0, Out = sizeof (WOA64_CHOSEN_HEADER);
  UINT32  Total  = 0, StructOff, StructSize, StringsOff, StringsSize;
  UINT32  Pos, End, Depth = 0, Token, Steps, I;
  UINT32  InChosen = 0, InNode = 0;       // depth of /chosen (2: the root is 1) and of its plat/config child (3)
  UINT32  Node = 0;                       // 1: plat, 2: config
  BOOLEAN SawChild = FALSE;

  for (I = 0; I < sizeof (gWoa64Chosen); I++) {
    gWoa64Chosen[I] = 0;
  }

  if ((Tree == 0) || ((Tree & 7) != 0)) {
    Status = WOA64_CHOSEN_NO_TREE;
    goto Done;
  }

  if (Be32 (Tree) != FDT_MAGIC) {
    Status = WOA64_CHOSEN_BAD_MAGIC;
    goto Done;
  }

  Total       = Be32 (Tree + 4);
  StructOff   = Be32 (Tree + 8);
  StringsOff  = Be32 (Tree + 12);
  StringsSize = Be32 (Tree + 32);
  StructSize  = Be32 (Tree + 36);
  if ((Total < 40) || (Total > FDT_MAX_SIZE) || (StructOff >= Total) || (StructSize > Total - StructOff) ||
      (StringsOff >= Total) || (StringsSize > Total - StringsOff) || ((StructOff & 3) != 0) || (Be32 (Tree + 20) < 16)) {
    Status = WOA64_CHOSEN_BAD_TREE;
    goto Done;
  }

  Pos = StructOff;
  End = StructOff + StructSize;
  for (Steps = 0; Steps < FDT_MAX_TOKENS; Steps++) {
    if (Pos + 4 > End) {
      Status = WOA64_CHOSEN_BAD_TREE;
      goto Done;
    }

    Token = Be32 (Tree + Pos);
    Pos  += 4;
    if (Token == FDT_BEGIN_NODE) {
      UINTN  Name = Tree + Pos;
      UINT32 Len  = 0;

      while ((Pos + Len < End) && (*(volatile CHAR8 *)(Name + Len) != 0)) {
        Len++;
      }

      if (Pos + Len >= End) {
        Status = WOA64_CHOSEN_BAD_TREE;
        goto Done;
      }

      Depth++;
      if ((Depth == 2) && SameString (Name, "chosen")) {
        InChosen = 2;
      } else if ((InChosen != 0) && (Depth == 3)) {
        Node   = SameString (Name, "plat") ? 1 : (SameString (Name, "config") ? 2 : 0);
        InNode = (Node != 0) ? 3 : 0;
        SawChild = SawChild || (Node != 0);
      }

      Pos = (Pos + Len + 1 + 3) & ~3u;
    } else if (Token == FDT_END_NODE) {
      if (Depth == 0) {
        Status = WOA64_CHOSEN_BAD_TREE;
        goto Done;
      }

      if (Depth == InNode) {
        InNode = 0;
        Node   = 0;
      }

      if (Depth == InChosen) {
        InChosen = 0;
      }

      Depth--;
    } else if (Token == FDT_PROP) {
      UINT32  Len, NameOff;
      UINTN   Name;

      if (Pos + 8 > End) {
        Status = WOA64_CHOSEN_BAD_TREE;
        goto Done;
      }

      Len     = Be32 (Tree + Pos);
      NameOff = Be32 (Tree + Pos + 4);
      Pos    += 8;
      if ((Len > End - Pos) || (NameOff >= StringsSize)) {
        Status = WOA64_CHOSEN_BAD_TREE;
        goto Done;
      }

      Name = Tree + StringsOff + NameOff;
      for (I = 0; (NameOff + I < StringsSize) && (*(volatile CHAR8 *)(Name + I) != 0); I++) {
      }

      if (NameOff + I >= StringsSize) {
        Status = WOA64_CHOSEN_BAD_TREE;
        goto Done;
      }

      if ((InNode != 0) && (Depth == InNode) && (Len <= WOA64_CHOSEN_MAX_DATA) && !SameString (Name, "name") &&
          !SameString (Name, "phandle") && ((Node == 1) || ConfigWanted (Name))) {
        CONST CHAR8  *Prefix   = (Node == 1) ? "plat/" : "config/";
        UINT32       PrefixLen = (Node == 1) ? 5 : 7;
        UINT32       Need      = sizeof (WOA64_CHOSEN_ENTRY) + ((Len + 7) & ~7u);

        if ((PrefixLen + I + 1 > WOA64_CHOSEN_NAME) || (Out + Need > sizeof (gWoa64Chosen))) {
          Status = WOA64_CHOSEN_FULL;
          goto Done;
        }

        Put (Out, Prefix, PrefixLen);
        Put (Out + PrefixLen, (CONST VOID *)Name, I);
        Put32 (Out + WOA64_CHOSEN_NAME, Len);
        Put (Out + sizeof (WOA64_CHOSEN_ENTRY), (CONST VOID *)(Tree + Pos), Len);
        Out += Need;
        Count++;
      }

      Pos = (Pos + Len + 3) & ~3u;
    } else if (Token == FDT_NOP) {
    } else if (Token == FDT_END) {
      break;
    } else {
      Status = WOA64_CHOSEN_BAD_TREE;
      goto Done;
    }
  }

  if (Steps == FDT_MAX_TOKENS) {
    Status = WOA64_CHOSEN_BAD_TREE;
  } else if (!SawChild) {
    Status = WOA64_CHOSEN_NO_CHOSEN;
  }

Done:
  Put32 (0, WOA64_CHOSEN_SIGNATURE);
  Put32 (4, Out);
  Put32 (8, (UINT32)gWoa64AblTree);
  Put32 (12, (UINT32)(gWoa64AblTree >> 32));
  Put32 (16, Total);
  Put32 (20, Status);
  Put32 (24, Count);
  gWoa64ChosenSize = Out;
}
