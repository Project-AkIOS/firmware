/*
 * The woa64 firmware's DSDT for the Pixel 8a (akita, Tensor G3 "zuma"): the nine processors for now (ACPI0007, _UID =
 * the MADT's ACPI processor UID). Devices (UFS, USB, display, ...) come as their Windows drivers do.
 *
 * Copyright (c) 2026, AkIOS contributors.
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */
DefinitionBlock ("DSDT.aml", "DSDT", 2, "AKIOS ", "AKITAWOA", 0x00000001)
{
    Scope (\_SB)
    {
        // cores 0-3: Cortex-A510, 4-7: Cortex-A715, 8: Cortex-X3 (MPIDR Aff1 = the UID)
        Device (CPU0) { Name (_HID, "ACPI0007") Name (_UID, 0) }
        Device (CPU1) { Name (_HID, "ACPI0007") Name (_UID, 1) }
        Device (CPU2) { Name (_HID, "ACPI0007") Name (_UID, 2) }
        Device (CPU3) { Name (_HID, "ACPI0007") Name (_UID, 3) }
        Device (CPU4) { Name (_HID, "ACPI0007") Name (_UID, 4) }
        Device (CPU5) { Name (_HID, "ACPI0007") Name (_UID, 5) }
        Device (CPU6) { Name (_HID, "ACPI0007") Name (_UID, 6) }
        Device (CPU7) { Name (_HID, "ACPI0007") Name (_UID, 7) }
        Device (CPU8) { Name (_HID, "ACPI0007") Name (_UID, 8) }
    }
}
