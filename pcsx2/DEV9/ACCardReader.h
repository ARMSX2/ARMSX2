// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#pragma once

#include "ACSanwaCrp.h"
#include "Config.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <ctime>
#include <vector>

class ACUARTDevice;
class Error;

// Arcade card readers. Every reader here hangs off the System 246/256 16550 UART
// (ACUART, 0x12418000) and is emulated below the game's own acuart.irx driver:
// the IOP runs the real driver and we only see register traffic, so the same
// byte stream a real reader would get goes either to a native reader emulation
// or, unchanged, to an external reader program over a pipe.
namespace ACCardReader
{
	enum class Media : u8
	{
		Magnetic, // magnetic stripe card, printed on by the reader (Sanwa CRP-1231 family)
		IC, // Namco contactless IC card (ISO 14443 / NFC class)
	};

	// What goes over the wire. Games with the same protocol share a reader (and its pipe).
	enum class Protocol : u8
	{
		SanwaCRP, // STX/ETX frames, ACK/ENQ polling (CRP-1231 family)
		Excard, // Namco IC R/W on the EXCARD board, with the 0x10200000 sensor port
	};

	// The board or mech the game drives.
	enum class Mech : u8
	{
		C1231LR, // Sanwa CRP-1231LR reader-printer with card dispenser
		C1231BR, // Sanwa CRP-1231BR (LR plus motorized shutter)
		EXCARD, // Namco EXCARD board driving the IC card R/W (Super Dragon Ball Z, Tekken)
	};

	using Backend = ArcadeCardBackend;

	static constexpr u32 MAX_SLOTS = 2;

	struct ReaderInfo
	{
		const char* serial;
		const char* title;
		Protocol protocol;
		const char* model; // what sits in the cabinet
		Mech mech;
		Media media;
		u8 readers; // readers on the cabinet (one per player)
		bool shutter; // motorized card shutter wired to the JVS I/O board (motor on GPO, sensors on switches)
		bool native; // has a native emulation
		u32 card_size; // card image size in bytes, 0 = not applicable
		const char* pipe; // default pipe name
	};

	std::span<const ReaderInfo> GetKnownReaders();
	const ReaderInfo* GetReaderInfo(std::string_view serial);
	const char* GetMediaName(Media media);

	// Backend actually used for this game with the current settings.
	Backend GetEffectiveBackend(std::string_view serial, Backend want);

	// Full pipe path for this game: the CardReader/Pipe setting, or the reader's default.
	std::string GetPipePath(std::string_view serial, std::string_view pipe_setting);

	// Root of all card folders (setting, or <data>/cards), and this game's folder under it.
	// (The settings are passed in so the UI thread never reads EmuConfig.)
	std::string GetCardRoot(std::string_view folder_setting);
	std::string GetCardDirectory(std::string_view serial, std::string_view folder_setting);

	// Card images (*.bin) in a card folder, file names only.
	std::vector<std::string> ListCards(const std::string& dir);

	bool HasCardRegions(std::string_view serial);
	int GetCardRegion(const std::string& path);

	// Writes a fresh card image the game will accept as unissued, for 'region' when the game has regions
	// (ignored otherwise). Returns the full path. I hate this.
	std::string CreateCard(std::string_view serial, const std::string& dir, std::string_view name, u8 region);

	// A card and the files that go with it (an old .bin card's print and art, an external
	// reader's .meta and render) are renamed, or moved to backups/, together. Not while the card
	// is on a reader. The new name keeps the card's format; its extension may be left out.
	bool RenameCard(const std::string& dir, std::string_view name, std::string_view new_name, Error* error);
	bool DeleteCard(const std::string& dir, std::string_view name, Error* error);

	// Creates the UART device for the booting game, or nullptr when it has no card reader
	// or the reader is disabled. CPU thread.
	std::unique_ptr<ACUARTDevice> CreateDevice(const std::string& serial);

	// Rebuilds the reader when its settings changed while the game runs. CPU thread.
	void CheckForConfigChanges(const Pcsx2Config& old_config);

	// Native readers only. CPU thread (use Host::RunOnCPUThread from the UI). 
	// An IC reader takes one card or two different ones, and they must be inserted together; eject takes them all.
	// A Sanwa reader can only take one card at a time.
	bool InsertCard(u32 slot, std::span<const std::string> paths);
	bool EjectCard(u32 slot);

	// Each reader's pre-selected cards full path. 
	// Picked in the UI or cycled with hotkeys, they are what that reader's insert commands put on it.
	// Index 0 is the card, index 1 is an optional second card (IC readers).
	static constexpr u32 MAX_STACKED = 2;
	void SetPreselectedCard(u32 slot, std::string path, u32 index = 0);
	std::string GetPreselectedCard(u32 slot, u32 index = 0);
	std::vector<std::string> GetPreselectedCards(u32 slot); // the non-empty ones, card first
	// A card was renamed or converted (new_path) or deleted (empty): the readers follow it.
	void ReplacePreselectedCard(const std::string& path, const std::string& new_path);

	// Any thread.
	struct Status
	{
		std::string serial; // running game, empty when no reader is active
		Backend backend = Backend::Disabled;
		bool pipe_connected = false;
		std::string pipe_path; // external
		std::string card_dir; // native
		std::string cards[MAX_SLOTS]; // file inserted per slot (native), empty = no card
		std::string stacked[MAX_SLOTS]; // IC: the stacked card on the same reader (file name), empty = none
		std::time_t last_read[MAX_SLOTS] = {}; // native: when the game last read / wrote that card, 0 = not yet
		std::time_t last_write[MAX_SLOTS] = {};
		bool can_insert[MAX_SLOTS] = {true, true}; // native IC: false while the reader's card lock forbids it
		bool can_eject[MAX_SLOTS] = {true, true};
		u32 prints = 0; // native Sanwa: bumped each time a card's print is saved (on eject)
		std::string last_card; // native Sanwa: the card that print belongs to (full path)
	};
	Status GetStatus();

	// EXCARD reader sensor/power port (IOP 0x10200000).
	bool IsPortRange(u32 addr);
	u16 PortRead16(u32 addr);
	void PortWrite16(u32 addr, u16 value);
} // namespace ACCardReader
