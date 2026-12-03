/**
  EFI_RNG_PROTOCOL for woa64, from the Arm SMCCC TRNG service of the phone's secure firmware.

  Windows' boot applications need it: Mobile Startup (mobilestartup.efi) derives the device ID from 32 bytes of it
  and resets the phone when no RNG protocol exists; the Windows loader takes boot entropy from it. Tensor's EL3
  firmware implements SMCCC TRNG (Android uses it as its hwrng, "smccc_trng"); the CPUs have no RNDR.

  One algorithm, raw entropy (EFI_RNG_ALGORITHM_RAW); requests that name no algorithm get the same.

  Only woa64's firmware (akitawoa64Pkg) has this driver.

  Copyright (c) 2026, AkIOS contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/Rng.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define SMCCC_TRNG_VERSION   0x84000050u
#define SMCCC_TRNG_RND64     0xC4000053u
#define TRNG_NO_ENTROPY      ((UINTN)-3)
#define TRNG_RETRIES         1000

STATIC
EFI_STATUS
TrngRead64 (
  OUT UINT64  *Value
  )
{
  ARM_SMC_ARGS  Args;
  UINTN         Try;

  for (Try = 0; Try < TRNG_RETRIES; Try++) {
    ZeroMem (&Args, sizeof (Args));
    Args.Arg0 = SMCCC_TRNG_RND64;
    Args.Arg1 = 64;                       // bits wanted: returned in x3 (the low 64 bits of the 192-bit field)
    ArmCallSmc (&Args);
    if (Args.Arg0 == 0) {
      *Value = Args.Arg3;
      return EFI_SUCCESS;
    }

    if (Args.Arg0 != TRNG_NO_ENTROPY) {
      return EFI_DEVICE_ERROR;
    }
  }

  return EFI_NOT_READY;
}

STATIC
EFI_STATUS
EFIAPI
Woa64RngGetInfo (
  IN     EFI_RNG_PROTOCOL   *This,
  IN OUT UINTN              *RNGAlgorithmListSize,
  OUT    EFI_RNG_ALGORITHM  *RNGAlgorithmList
  )
{
  if ((This == NULL) || (RNGAlgorithmListSize == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if (*RNGAlgorithmListSize < sizeof (EFI_RNG_ALGORITHM)) {
    *RNGAlgorithmListSize = sizeof (EFI_RNG_ALGORITHM);
    return EFI_BUFFER_TOO_SMALL;
  }

  if (RNGAlgorithmList == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *RNGAlgorithmListSize = sizeof (EFI_RNG_ALGORITHM);
  CopyGuid (RNGAlgorithmList, &gEfiRngAlgorithmRaw);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Woa64RngGetRng (
  IN  EFI_RNG_PROTOCOL   *This,
  IN  EFI_RNG_ALGORITHM  *RNGAlgorithm OPTIONAL,
  IN  UINTN              RNGValueLength,
  OUT UINT8              *RNGValue
  )
{
  UINT64      Value;
  UINTN       Chunk;
  EFI_STATUS  Status;

  if ((This == NULL) || (RNGValueLength == 0) || (RNGValue == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if ((RNGAlgorithm != NULL) && !CompareGuid (RNGAlgorithm, &gEfiRngAlgorithmRaw)) {
    return EFI_UNSUPPORTED;
  }

  while (RNGValueLength > 0) {
    Status = TrngRead64 (&Value);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Chunk = MIN (RNGValueLength, sizeof (Value));
    CopyMem (RNGValue, &Value, Chunk);
    RNGValue       += Chunk;
    RNGValueLength -= Chunk;
  }

  Value = 0;
  return EFI_SUCCESS;
}

STATIC EFI_RNG_PROTOCOL  mRng = { Woa64RngGetInfo, Woa64RngGetRng };

EFI_STATUS
EFIAPI
Woa64RngDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  ARM_SMC_ARGS  Args;
  UINT64        Sample;
  EFI_HANDLE    Handle;
  EFI_STATUS    Status;

  ZeroMem (&Args, sizeof (Args));
  Args.Arg0 = SMCCC_TRNG_VERSION;
  ArmCallSmc (&Args);
  if ((INTN)Args.Arg0 < 0) {
    DEBUG ((DEBUG_ERROR, "Woa64Rng: no SMCCC TRNG (version call: %ld): no RNG protocol\n", (INT64)Args.Arg0));
    return EFI_UNSUPPORTED;
  }

  Status = TrngRead64 (&Sample);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Woa64Rng: SMCCC TRNG %lu.%lu gives no entropy (%r): no RNG protocol\n",
            (UINT64)(Args.Arg0 >> 16), (UINT64)(Args.Arg0 & 0xFFFF), Status));
    return Status;
  }

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (&Handle, &gEfiRngProtocolGuid, &mRng, NULL);
  DEBUG ((DEBUG_WARN, "Woa64Rng: EFI_RNG_PROTOCOL from SMCCC TRNG %lu.%lu (raw): %r\n", (UINT64)(Args.Arg0 >> 16),
          (UINT64)(Args.Arg0 & 0xFFFF), Status));
  return Status;
}
