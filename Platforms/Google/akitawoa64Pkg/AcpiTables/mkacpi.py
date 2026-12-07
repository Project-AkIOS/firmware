#!/usr/bin/env python3
"""The woa64 firmware's static ACPI tables for the Pixel 8a (akita, Tensor G3 "zuma"), as binaries.

Writes FACP.aml, APIC.aml, GTDT.aml, PPTT.aml and WDAT.aml next to this script (DSDT.asl is compiled by iasl:
build.sh). The values are akita's, from its Android device tree:

  CPUs        9 in one cluster (DSU), MPIDR Aff1 0..8 (0x000..0x800): cores 0-3 Cortex-A510, 4-7 Cortex-A715, 8 Cortex-X3
  PSCI        1.0, through SMC (not HVC)
  GIC         v3: distributor 0x10400000 (64 KiB), redistributors from 0x10440000 (0x20000 each, 9 used of the 2 MiB
              window); maintenance interrupt PPI 9 (INTID 25)
  arch timer  24.576 MHz; secure physical PPI 13 (INTID 29), non-secure physical 14 (30), virtual 11 (27),
              hypervisor 10 (26)
  PMU         PPI 7 (INTID 23)
  watchdog    CL0 Samsung WDT at 0x10060000 (WDAT: the OS may run it; CL1 is not described)

The layouts are ACPI 5.1/6.0's (FADT revision 5.1, MADT revision 3 with 80-byte GICC entries, GTDT revision 2,
PPTT revision 1; no FACS: hardware-reduced ACPI on ARM has none, FIRMWARE_CTRL must stay 0): the generation Windows 10 Mobile's ARM64 builds (2016) were made for. Checksums are computed here;
AcpiTableDxe fills the FADT's DSDT pointers when it installs the tables.
"""
import os
import struct

OEM_ID = b'AKIOS '
OEM_TABLE_ID = b'AKITAWOA'
OEM_REVISION = 1
CREATOR_ID = b'AKWP'
CREATOR_REVISION = 1

NCPU = 9
MPIDR = [i << 8 for i in range(NCPU)]
EFFICIENCY = [0] * 9   # MADT: one class for all. With 0,0,0,0,1,1,1,1,2 Windows (no PPM/PEP to unpark) ran everything on the A510s, the A715s and X3 stayed idle (boots r5, r14, r15)
GICD_BASE = 0x10400000
GICR_BASE = 0x10440000
GICR_STRIDE = 0x20000
PMU_GSIV = 23
VGIC_MAINT_GSIV = 25
TIMER_SEC_EL1, TIMER_NS_EL1, TIMER_VIRT, TIMER_NS_EL2 = 29, 30, 27, 26


def table(sig, rev, body):
    length = 36 + len(body)
    hdr = struct.pack('<4sIBB6s8sI4sI', sig, length, rev, 0, OEM_ID, OEM_TABLE_ID, OEM_REVISION, CREATOR_ID,
                      CREATOR_REVISION)
    data = bytearray(hdr + body)
    data[9] = (-sum(data)) & 0xff
    assert sum(data) & 0xff == 0
    return bytes(data)


def gas(space=0, width=0, offset=0, access=0, address=0):
    return struct.pack('<BBBBQ', space, width, offset, access, address)


def facp():
    b = bytearray(268 - 36)
    o = lambda off: off - 36
    struct.pack_into('<I', b, o(36), 0)              # FIRMWARE_CTRL (AcpiTableDxe)
    struct.pack_into('<I', b, o(40), 0)              # DSDT (AcpiTableDxe)
    b[o(45)] = 8                                    # Preferred PM profile: tablet
    struct.pack_into('<I', b, o(112), (1 << 20) | (1 << 21))   # HW_REDUCED_ACPI, LOW_POWER_S0_IDLE_CAPABLE
    b[o(116):o(128)] = gas()                        # RESET_REG: none (reset is PSCI's)
    struct.pack_into('<H', b, o(129), 0x0001)       # ARM boot architecture: PSCI compliant, SMC (not HVC)
    b[o(131)] = 1                                   # FADT minor revision: 5.1
    # X_FIRMWARE_CTRL, X_DSDT (AcpiTableDxe), the X_ blocks, SLEEP_CONTROL/STATUS_REG: zero
    return table(b'FACP', 5, bytes(b))


def facs():
    b = struct.pack('<4sIIIII Q B3s I 24s', b'FACS', 64, 0, 0, 0, 0, 0, 2, b'\0' * 3, 0, b'\0' * 24)
    assert len(b) == 64
    return b


def apic():
    body = struct.pack('<II', 0, 0)                 # local interrupt controller address, flags
    for i in range(NCPU):
        body += struct.pack('<BBHIIIII QQQQ I QQ BBH',
                            0x0B, 80, 0,
                            i, i,                   # CPU interface number, ACPI processor UID
                            1,                      # flags: enabled (perf and maintenance interrupts level)
                            0,                      # parking protocol: not used (PSCI)
                            PMU_GSIV,
                            0,                      # parked address
                            0,                      # GICC physical base: GICv3, system registers
                            0, 0,                   # GICV, GICH: not given
                            VGIC_MAINT_GSIV,
                            0,                      # GICR base: the GICR structure below
                            MPIDR[i],
                            EFFICIENCY[i], 0, 0)    # power efficiency class, reserved, SPE overflow GSIV
    body += struct.pack('<BBHIQIB3s', 0x0C, 24, 0, 0, GICD_BASE, 0, 3, b'\0' * 3)   # GICD, GIC version 3
    body += struct.pack('<BBHQI', 0x0E, 16, 0, GICR_BASE, NCPU * GICR_STRIDE)        # GICR discovery range
    return table(b'APIC', 3, body)


def gtdt():
    # flags 0 for every timer: level-triggered, active high (GIC PPIs), not always-on
    body = struct.pack('<QI IIIIIIII QII',
                       0xFFFFFFFFFFFFFFFF, 0,       # CntControlBase: none
                       TIMER_SEC_EL1, 0, TIMER_NS_EL1, 0, TIMER_VIRT, 0, TIMER_NS_EL2, 0,
                       0xFFFFFFFFFFFFFFFF,          # CntReadBase: none
                       0, 96)                       # platform timers: none (offset = the table's end)
    return table(b'GTDT', 2, body)


def pptt():
    # one physical package (the DSU cluster) and the nine cores as its leaves
    pkg_off = 36
    body = struct.pack('<BBHIIII', 0, 20, 0, 1 << 0, 0, 0, 0)                     # physical package
    for i in range(NCPU):
        body += struct.pack('<BBHIIII', 0, 20, 0, (1 << 1) | (1 << 3), pkg_off, i, 0)   # ACPI ID valid, leaf
    return table(b'PPTT', 1, body)


# the CPU cluster 0 watchdog (Samsung WDT, watchdog_cl0@10060000): WTCON (bit 5 counting, bit 0 reset output),
# WTDAT (reload value), WTCNT (counter). About 1.09 counts per ms with the bootloader's prescaler (0xFFAF ~ 60 s).
WDT_BASE = 0x10060000
WTCON, WTDAT, WTCNT = WDT_BASE + 0x0, WDT_BASE + 0x4, WDT_BASE + 0x8
READ_VALUE, READ_COUNTDOWN, WRITE_VALUE, WRITE_COUNTDOWN, PRESERVE = 0x0, 0x1, 0x2, 0x3, 0x80


def wdat():
    def entry(action, flags, addr, value, mask):
        return struct.pack('<BBH', action, flags, 0) + gas(0, 32, 0, 3, addr) + struct.pack('<II', value, mask)
    entries = [
        entry(0x01, WRITE_VALUE, WTCNT, 0xFFFF, 0xFFFF),                # RESET: the counter to its maximum
        entry(0x04, READ_COUNTDOWN, WTCNT, 0, 0xFFFF),                  # QUERY_CURRENT_COUNTDOWN_PERIOD
        entry(0x05, READ_COUNTDOWN, WTDAT, 0, 0xFFFF),                  # QUERY_COUNTDOWN_PERIOD
        entry(0x06, WRITE_COUNTDOWN, WTDAT, 0, 0xFFFF),                 # SET_COUNTDOWN_PERIOD: reload value...
        entry(0x06, WRITE_COUNTDOWN, WTCNT, 0, 0xFFFF),                 # ... and the counter
        entry(0x08, READ_VALUE, WTCON, 0x20, 0x20),                     # QUERY_RUNNING_STATE: counting
        entry(0x09, WRITE_VALUE | PRESERVE, WTCON, 0x20, 0x20),         # SET_RUNNING_STATE
        entry(0x0A, READ_VALUE, WTCON, 0x00, 0x20),                     # QUERY_STOPPED_STATE
        entry(0x0B, WRITE_VALUE | PRESERVE, WTCON, 0x00, 0x20),         # SET_STOPPED_STATE
        entry(0x10, READ_VALUE, WTCON, 0x01, 0x01),                     # QUERY_REBOOT: reset output on
        entry(0x11, WRITE_VALUE | PRESERVE, WTCON, 0x01, 0x01),         # SET_REBOOT
    ]
    body = struct.pack('<IHBBB3sIIIB3sI',
                       32,                      # watchdog header length
                       0xFF, 0xFF, 0xFF, 0xFF,  # not a PCI device
                       b'\0' * 3,
                       1,                       # timer period: ~1 ms per count (0.92 ms measured)
                       0xFFFF, 0x0100,          # max / min count
                       0x01, b'\0' * 3,         # enabled
                       len(entries))
    return table(b'WDAT', 1, body + b''.join(entries))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    for name, data in (('FACP', facp()), ('APIC', apic()), ('GTDT', gtdt()), ('PPTT', pptt()), ('WDAT', wdat())):
        with open(os.path.join(here, name + '.aml'), 'wb') as f:
            f.write(data)
        print('%s.aml  %4d bytes' % (name, len(data)))


if __name__ == '__main__':
    main()
