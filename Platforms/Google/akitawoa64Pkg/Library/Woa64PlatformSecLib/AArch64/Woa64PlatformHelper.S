//
// PlatformAssemblyInitialize for woa64: the first code after BootShim. ABL starts the firmware as an arm64 Linux
// kernel, so x0 holds the physical address of the device tree it built; BootShim and the SEC entry do not touch x0.
// Saved for Woa64ChosenCapture (Woa64Chosen.c). x1 is free here (the caller reloads everything it uses).
//
// Copyright (c) 2012-2013, ARM Limited. All rights reserved.
// Copyright (c) 2026, AkIOS contributors.
// SPDX-License-Identifier: BSD-2-Clause-Patent
//

#include <AsmMacroLib.h>

ASM_FUNC (PlatformAssemblyInitialize)
  adrp  x1, ASM_PFX (gWoa64AblTree)
  str   x0, [x1, :lo12:ASM_PFX (gWoa64AblTree)]
  ret
