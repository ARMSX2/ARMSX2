// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"

#include <string_view>

namespace GamePanels::Host
{
	void SetActive(bool active);
	bool IsActive();
	void CancelLoads();

	void OnGameChanged(std::string_view elf_override, std::string_view disc_serial, u32 current_crc);
	void OnStateLoading();
	void OnStateLoaded();
	void OnStateSaving();
	void OnVMDestroyed();
	void Update();

	void Read(Frame& output);
	void SetDrawnItems(u32 items);
	Parts LoadPictures(Game game, u32 generation, s32 scene, Parts wanted, const Publish& publish);
} // namespace GamePanels::Host
