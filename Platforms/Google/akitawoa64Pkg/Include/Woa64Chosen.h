/** @file
  Woa64Chosen: the values Windows drivers need from the device tree Google's bootloader (ABL) builds at every boot.

  ABL starts the firmware as an arm64 Linux kernel, so x0 at entry is the physical address of that tree; BootShim
  and the SEC entry keep it in x0 up to PlatformAssemblyInitialize (Woa64PlatformSecLib), which saves it. Before
  anything else touches memory, PlatformInitialize copies a few properties of /chosen into a small record
  (Woa64Chosen.c); PlatformPeim (Woa64PlatformPeiLib) turns that record into a GUID HOB; Woa64ChosenDxe installs it
  as an OEM ACPI table, signature "W64C", which Windows drivers read (Woa64Modem: its handover block).

  The record (little endian), after the ACPI header in the table:
    WOA64_CHOSEN_HEADER, then Count entries of WOA64_CHOSEN_ENTRY, each Data padded to 8 bytes.
  Properties taken: every property of /chosen/plat (the board: platform, product, stage, major, minor, variant,
  modem_sku, modem_hw, rf_sub, rfid; big-endian 32-bit cells as in the tree) and, of /chosen/config, imei1, imei2,
  wlan_mac1, bt_addr (the phone's identity: the table is readable by Windows administrators, as /sys/firmware is
  by root on Android). Nothing else of the tree is kept.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef WOA64_CHOSEN_H_
#define WOA64_CHOSEN_H_

#define WOA64_CHOSEN_HOB_GUID \
  { 0x7c41e2d9, 0x58b3, 0x4a06, { 0x9e, 0x1f, 0x26, 0xd4, 0x8b, 0x70, 0xc3, 0x5a } }

#define WOA64_CHOSEN_SIGNATURE   SIGNATURE_32 ('W', '6', '4', 'C')
#define WOA64_CHOSEN_MAX         2048        // the record's size limit (header + entries)
#define WOA64_CHOSEN_NAME        32          // "plat/modem_sku", "config/wlan_mac1": node/property, NUL-terminated
#define WOA64_CHOSEN_MAX_DATA    64          // longer properties are not taken

// WOA64_CHOSEN_HEADER.Status
#define WOA64_CHOSEN_OK          0
#define WOA64_CHOSEN_NO_TREE     1           // x0 was 0 (or not 8-byte aligned)
#define WOA64_CHOSEN_BAD_MAGIC   2           // no FDT header at x0
#define WOA64_CHOSEN_BAD_TREE    3           // the header or the structure block is not consistent
#define WOA64_CHOSEN_NO_CHOSEN   4           // no /chosen/plat or /chosen/config
#define WOA64_CHOSEN_FULL        5           // the record ran out of room (the entries so far are kept)

#pragma pack (1)
typedef struct {
  UINT32  Signature;     // WOA64_CHOSEN_SIGNATURE
  UINT32  Size;          // of the record, header included
  UINT64  TreeAddress;   // x0 at the firmware's entry
  UINT32  TreeSize;      // the FDT header's totalsize (0 if no tree)
  UINT32  Status;        // WOA64_CHOSEN_*
  UINT32  Count;         // entries that follow
  UINT32  Reserved;
} WOA64_CHOSEN_HEADER;

typedef struct {
  CHAR8   Name[WOA64_CHOSEN_NAME];
  UINT32  Length;        // of Data, in bytes
  UINT32  Reserved;
  // UINT8 Data[Length], then zero padding to a multiple of 8
} WOA64_CHOSEN_ENTRY;
#pragma pack ()

extern EFI_GUID  gWoa64ChosenHobGuid;

#endif
