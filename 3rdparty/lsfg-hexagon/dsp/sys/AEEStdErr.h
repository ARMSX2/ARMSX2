// SPDX-License-Identifier: GPL-3.0-or-later
// Error codes as the DSP side returns them, from https://github.com/qualcomm/fastrpc/blob/development/inc/AEEStdErr.h (BSD-3-Clause).
#pragma once
#define AEE_ENOMEMORY ((int)0x80000402u)
#define AEE_EBADPARM ((int)0x8000040Eu)
#define AEE_EUNSUPPORTED ((int)0x80000414u)
