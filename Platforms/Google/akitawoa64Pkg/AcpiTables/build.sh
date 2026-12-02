#!/bin/bash
# Regenerates the woa64 ACPI tables: the binary tables from mkacpi.py, the DSDT from DSDT.asl (iasl), then checks
# every table by disassembling it with iasl (errors fail the script). The .aml files are committed, as Mu-Silicium's
# devices commit theirs; run this after changing mkacpi.py or DSDT.asl.
set -e
cd "$(dirname "$0")"
command -v iasl >/dev/null || { echo "iasl missing (apt install acpica-tools)"; exit 1; }
python3 mkacpi.py
iasl -p DSDT -we DSDT.asl >/dev/null
echo "DSDT.aml  $(stat -c %s DSDT.aml) bytes"
tmp=$(mktemp -d)
for t in FACP APIC GTDT PPTT WDAT DSDT; do
  cp $t.aml "$tmp/$t.dat"
  ( cd "$tmp" && iasl -d $t.dat >/dev/null 2>"$t.err" ) || { cat "$tmp/$t.err"; exit 1; }
  if grep -q -i 'error\|invalid\|warning' "$tmp/$t.dsl"; then grep -n -i 'error\|invalid\|warning' "$tmp/$t.dsl"; exit 1; fi
done
echo "all tables disassemble cleanly"
rm -rf "$tmp"
