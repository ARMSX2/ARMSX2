// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

struct vifStruct;

alignas(16) extern const u8 nVifT[16];


// readsPast: V3, whose W lane can read the stream word after the data.
template <int idx, bool readsPast> extern int nVifUnpack(const u8* data);
extern void vifFillFromDataEnd(u8* buf, u32 end, u32 upk);
extern void resetNewVif(int idx);

template< int idx >
extern void vifUnpackSetup(const u32* data);
