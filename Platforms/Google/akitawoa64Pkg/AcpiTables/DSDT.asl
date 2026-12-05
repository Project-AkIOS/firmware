/*
 * The woa64 firmware's DSDT for the Pixel 8a (akita, Tensor G3 "zuma").
 *
 * The nine processors (ACPI0007, _UID = the MADT's ACPI processor UID), and the SoC blocks Windows drivers will need,
 * with their registers and interrupts from akita's Android device tree (GSIV = the tree's SPI + 32). The devices carry
 * project-private IDs (AKWP....): their Windows drivers are AkiWP's own, so no inbox driver binds to them by accident.
 *
 * Copyright (c) 2026, AkIOS contributors.
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 */
DefinitionBlock ("DSDT.aml", "DSDT", 2, "AKIOS ", "AKITAWOA", 0x00000002)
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

        // UFS host (samsung,exynos-ufs, ufs@13200000): HCI, vendor HCI, UniPro, UFS-P (protector), PHY, CPort
        Device (UFS0)
        {
            Name (_HID, "QCOM24A5")              // storufs.inf's Qualcomm UFS ID (in the image's DriverDatabase)
            Name (_CID, "ACPI\\CC_010901")       // taken verbatim (backslash): storufs.inf's generic UFSHCI ID
            Name (_CLS, Package () { 0x01, 0x09, 0x01 })  // mass storage / UFS / UFSHCI (ACPI\CLS_0001&SUBCLS_0009&PI_01)
            Name (_UID, 0)
            Name (_CCA, 0)                      // not cache-coherent
            Name (_CRS, ResourceTemplate ()
            {
                // one range, as on Qualcomm (storufs' QCOM24A5 path reaches the PHY at HCI + 0x3000): UFSHCI,
                // vendor HCI, UniPro, CPort. The Exynos PHY and FMP stay the firmware's (set up before ExitBootServices)
                Memory32Fixed (ReadWrite, 0x13200000, 0x00010000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 498 }
            })
        }

        // USB device/dual-role controller (Synopsys DWC_usb31 1.10a, dwc3@11210000) and its link + eUSB2 PHY
        Device (USB0)
        {
            Name (_HID, "INT3445")              // Windows' generic DWC3 device-mode ID: ufxsynopsys.sys (USB function)
            Name (_CID, "AKWP0002")
            Name (_UID, 0)
            Name (_CCA, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x11210000, 0x00010000)
                Memory32Fixed (ReadWrite, 0x11100000, 0x00020000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 434 }
            })
        }

        // display: DECON0 (drmdecon@19470000, main registers) and the DSI host (drmdsim@19440000); the firmware's
        // framebuffer (GOP, A8R8G8B8 1080 x 2400, scanned out by DECON0 from DRAM) is drawn by Woa64Display
        Device (DSP0)
        {
            Name (_HID, "AKWP0003")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x19470000, 0x00006000)
                Memory32Fixed (ReadWrite, 0x19440000, 0x00000300)
                Memory32Fixed (ReadWrite, 0xFAC00000, 0x00A00000)                     // framebuffer (Display Reserved)
                // DECON0 frame start/done (SPI 275/274) are left out until a driver services them: Woa64Display only
                // copies into the framebuffer, and an unclaimed level interrupt would storm
            })
        }
    }
}
