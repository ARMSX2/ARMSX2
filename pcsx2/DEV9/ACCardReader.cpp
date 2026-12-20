// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#include "ACCardReader.h"
#include "ACCORE.h"
#include "ACCardFile.h"
#include "ACJV.h"
#include "ACNamcoICCard.h"
#include "ACSanwaPrinter.h"
#include "ACUART.h"
#include "ACUART_GLUE.h"
#include "Host.h"
#include "R3000A.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"

#include "fmt/format.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <optional>
#include <random>

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#else
#include <cerrno>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#define CARD_LOG(fmt, ...) \
	do \
	{ \
		if (EmuConfig.Arcade.UARTVerbose) \
			Console.WriteLn(Color_Gray, "CARDRW:" fmt __VA_OPT__(, ) __VA_ARGS__); \
	} while (0)

// clang-format off
// Readers shared between games get one row per game with the same reader columns.
#define SANWA_CRP ACCardReader::Protocol::SanwaCRP, "Sanwa CRP-1231LR (magnetic, printing, card dispenser)", ACCardReader::Mech::C1231LR, ACCardReader::Media::Magnetic
#define EXCARD_IC ACCardReader::Protocol::Excard,   "Namco IC card R/W (EXCARD)",                            ACCardReader::Mech::EXCARD,  ACCardReader::Media::IC
static constexpr ACCardReader::ReaderInfo s_readers[] = {
	{"NM00014", "Dragon Chronicle",              SANWA_CRP, 1, true,  true,  0,     "crp1231"},
	{"NM00020", "Dragon Chronicle Online",       SANWA_CRP, 1, true,  true,  0,     "crp1231"},
	{"NM00021", "Cobra: The Arcade",             SANWA_CRP, 1, false, true,  0,     "crp1231"},
	{"NM00022", "THE IDOLM@STER",                SANWA_CRP, 1, true,  true,  0,     "crp1231"},
	{"NM00036", "Zennou Training (Whole Brain)", SANWA_CRP, 1, true,  true,  0,     "crp1231"},
	{"NM00027", "Super Dragon Ball Z",           EXCARD_IC, 2, false, true,  624,   "excard"},
	{"NM00019", "Tekken 5 / 5.1",                EXCARD_IC, 2, false, true,  624,   "excard"},
	{"NM00026", "Tekken 5 Dark Resurrection",    EXCARD_IC, 2, false, true,  624,   "excard"},
};
#undef SANWA_CRP
#undef EXCARD_IC
// clang-format on

static std::mutex s_status_mutex;
static ACCardReader::Status s_status;

static void SetStatusCard(u32 slot, std::string name)
{
	std::unique_lock lock(s_status_mutex);
	s_status.cards[slot] = std::move(name);
	s_status.stacked[slot].clear();
	s_status.last_read[slot] = s_status.last_write[slot] = 0;
}

static void SetStatusCard(u32 slot, const std::vector<std::string>& paths)
{
	SetStatusCard(slot, paths.empty() ? std::string() : std::string(Path::GetFileName(paths[0])));
	std::unique_lock lock(s_status_mutex);
	s_status.stacked[slot] = paths.size() > 1 ? std::string(Path::GetFileName(paths[1])) : std::string();
}

// Update card reader status in the UI.
static void StampStatus(u32 slot, bool write)
{
	std::unique_lock lock(s_status_mutex);
	(write ? s_status.last_write : s_status.last_read)[slot] = std::time(nullptr);
}

std::span<const ACCardReader::ReaderInfo> ACCardReader::GetKnownReaders()
{
	return s_readers;
}

const ACCardReader::ReaderInfo* ACCardReader::GetReaderInfo(std::string_view serial)
{
	for (const ReaderInfo& r : s_readers)
	{
		if (serial == r.serial)
			return &r;
	}
	return nullptr;
}

const char* ACCardReader::GetMediaName(Media media)
{
	return (media == Media::Magnetic) ? "Magnetic / printed card" : "IC card (contactless, NFC class)";
}

ACCardReader::Backend ACCardReader::GetEffectiveBackend(std::string_view serial, Backend want)
{
	const ReaderInfo* info = GetReaderInfo(serial);
	if (!info)
		return Backend::Disabled;
	if (want == Backend::Native && !info->native)
		return Backend::External; // nothing to emulate natively: hand the reader to an external one
	return want;
}

std::string ACCardReader::GetPipePath(std::string_view serial, std::string_view pipe_setting)
{
	std::string name(pipe_setting);
	if (name.empty())
	{
		const ReaderInfo* info = GetReaderInfo(serial);
		name = info ? info->pipe : "cardreader";
	}
	// Accept "unix:/path" as well as a bare path.
	if (name.starts_with("unix:"))
		name.erase(0, 5);
#ifdef _WIN32
	if (!name.starts_with("\\\\"))
		name = "\\\\.\\pipe\\" + name;
#else
	if (!name.starts_with("/"))
		name = "/tmp/" + name + ".sock";
#endif
	return name;
}

std::string ACCardReader::GetCardRoot(std::string_view folder_setting)
{
	if (folder_setting.empty())
		return Path::Combine(EmuFolders::DataRoot, "cards");
	return Path::IsAbsolute(folder_setting) ? std::string(folder_setting) : Path::Combine(EmuFolders::DataRoot, folder_setting);
}

std::string ACCardReader::GetCardDirectory(std::string_view serial, std::string_view folder_setting)
{
	return Path::Combine(GetCardRoot(folder_setting), serial.empty() ? "unknown" : serial);
}

std::vector<std::string> ACCardReader::ListCards(const std::string& dir)
{
	std::vector<std::string> ret;
	FileSystem::FindResultsArray files;
	FileSystem::FindFiles(dir.c_str(), "*", FILESYSTEM_FIND_FILES, &files);
	for (const FILESYSTEM_FIND_DATA& fd : files)
	{
		// An older .bin card is listed until it is converted (then only the new file exists).
		if (ACCardFile::IsCardFile(fd.FileName) ||
			(ACCardFile::IsLegacyCardFile(fd.FileName) && !FileSystem::FileExists(ACCardFile::SavePath(fd.FileName).c_str())))
			ret.emplace_back(Path::GetFileName(fd.FileName));
	}
	std::sort(ret.begin(), ret.end());
	return ret;
}

bool ACCardReader::HasCardRegions(std::string_view serial)
{
	const ReaderInfo* info = GetReaderInfo(serial);
	return info && info->protocol == Protocol::Excard && serial != "NM00027"; // Tekken 5 / 5.1 / DR
}

int ACCardReader::GetCardRegion(const std::string& path)
{
	ACCardFile::Card card;
	return ACCardFile::Load(path, &card, nullptr) ? ACNamcoICCard::Tekken5CardRegion(card.data) : -1;
}

std::string ACCardReader::CreateCard(std::string_view serial, const std::string& dir, std::string_view name, u8 region)
{
	const ReaderInfo* info = GetReaderInfo(serial);
	if (!info || !info->card_size)
		return {};
	if (!FileSystem::EnsureDirectoryExists(dir.c_str(), true))
		return {};
	std::string file(name);
	if (file.ends_with(ACCardFile::EXTENSION))
		file.resize(file.size() - ACCardFile::EXTENSION.size());
	if (file.ends_with(ACCardFile::LEGACY_EXTENSION))
		file.resize(file.size() - ACCardFile::LEGACY_EXTENSION.size());
	const std::string path = Path::Combine(dir, file + std::string(ACCardFile::EXTENSION));
	if (FileSystem::FileExists(path.c_str()) || FileSystem::FileExists(Path::Combine(dir, file + ".bin").c_str()) ||
		FileSystem::FileExists(Path::Combine(dir, file + std::string(ACCardFile::EXTENSION)).c_str()))
		return {};
	// Namco IC: a blank card with UID/signature/serial is formatted by the game on first use.
	std::vector<u8> img(info->card_size, 0);
	if (info->protocol == Protocol::Excard)
	{
		std::random_device rd;
		u8 uid[8];
		for (u8& b : uid)
			b = static_cast<u8>(rd());
		uid[0] = 0x04; // NXP-style manufacturer byte, cosmetic
		const ACNamcoICCard::Title title = HasCardRegions(serial) ? ACNamcoICCard::Title::Tekken5 : ACNamcoICCard::Title::SDBZ;
		img = ACNamcoICCard::NewBlank(uid, rd() % 100000000, title, region);
	}
	ACCardFile::Card card;
	card.data = std::move(img);
	Error error;
	if (ACCardFile::Save(path, card, &error))
		return path;
	Console.Error("CARDRW: cannot create card '%s': %s", path.c_str(), error.GetDescription().c_str());
	return {};
}

// ---------------------------------------------------------------------------
// UART side. A reader's reply goes on the "wire" and reaches the 16550 RX FIFO
// one character time apart at the baud rate acuart programmed into the divisor
// latch, raising the UART interrupt as each byte lands, like a real serial line.
// ---------------------------------------------------------------------------
class CardUartDevice : public ACUARTDevice
{
protected:
	std::deque<u8> m_wire; // sent by the reader, still on the line
	std::deque<u8> m_fifo; // arrived in the 16550 RX FIFO
	u64 m_next_arrival = 0;

	// acuart: divisor = 0x2328000 / (16 * baud) rounded / 2, i.e. baud = 1152000 / divisor.
	// One 8N1 character = 10 bits = 320 * divisor IOP cycles (36.864 MHz).
	static u64 CharCycles()
	{
		const u32 div = (ACUART::DLH << 8) | (ACUART::DLL & 0xff);
		return 320ull * (div ? div : 120);
	}

public:
	bool RxByte(u8& value) override
	{
		if (m_fifo.empty())
			return false;
		value = m_fifo.front();
		m_fifo.pop_front();
		return true;
	}

	bool HasData() const override { return !m_fifo.empty(); }

	void Reset() override
	{
		m_wire.clear();
		m_fifo.clear();
	}

	virtual void Poll() {}

	void Tick(u32) override
	{
		Poll();
		if (m_wire.empty())
			return;
		const u64 now = psxRegs.cycle;
		const u64 step = CharCycles();
		if (m_next_arrival + step < now) // line was idle: the first byte still takes a character time
			m_next_arrival = now + step;
		bool arrived = false;
		while (!m_wire.empty() && now >= m_next_arrival)
		{
			m_fifo.push_back(m_wire.front());
			m_wire.pop_front();
			m_next_arrival += step;
			arrived = true;
		}
		if (arrived && (ACUART::IER & 0x01))
			ACCORE::intr(ACCORE::INTRN_UART);
	}
};

static std::string CardTimeStamp()
{
	const std::time_t t = std::time(nullptr);
	std::tm tm = {};
#ifdef _WIN32
	localtime_s(&tm, &t);
#else
	localtime_r(&t, &tm);
#endif
	char buf[32];
	std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
	return buf;
}

// backups/<name>.<stamp>.bak, keeping the newest 5 per file.
static void BackupCardFile(const std::string& source, const std::string& stamp)
{
	if (!FileSystem::FileExists(source.c_str()))
		return;
	const std::string dir = Path::Combine(Path::GetDirectory(source), "backups");
	const std::string name(Path::GetFileName(source));
	if (!FileSystem::EnsureDirectoryExists(dir.c_str(), false))
		return;
	std::string dest = Path::Combine(dir, fmt::format("{}.{}.bak", name, stamp));
	for (int i = 1; i < 1000 && FileSystem::FileExists(dest.c_str()); i++)
		dest = Path::Combine(dir, fmt::format("{}.{}.{}.bak", name, stamp, i));
	if (!FileSystem::CopyFilePath(source.c_str(), dest.c_str(), false))
		return;
	FileSystem::FindResultsArray found;
	FileSystem::FindFiles(dir.c_str(), (name + ".*.bak").c_str(), FILESYSTEM_FIND_FILES, &found);
	std::vector<std::string> backups;
	for (const FILESYSTEM_FIND_DATA& fd : found)
	{
		const std::string_view n = Path::GetFileName(fd.FileName);
		if (n.size() > name.size() + 1 && n[name.size() + 1] >= '0' && n[name.size() + 1] <= '9') // not "<name>.png..."
			backups.push_back(fd.FileName);
	}
	std::sort(backups.begin(), backups.end());
	for (size_t i = 0; i + 5 < backups.size(); i++)
		FileSystem::DeleteFilePath(backups[i].c_str());
}

// Opt-in (KeepOriginalBin): an old .bin card's own file, kept as backups/<name>.bin when it is
// converted. Outside the 5-backup rotation and never overwritten, so the card can always go back
// to the old format.
static void KeepOriginalCard(const std::string& bin)
{
	if (!EmuConfig.Arcade.CardReaderKeepOriginal)
		return;
	const std::string dir = Path::Combine(Path::GetDirectory(bin), "backups");
	const std::string dest = Path::Combine(dir, Path::GetFileName(bin));
	if (FileSystem::FileExists(dest.c_str()) || !FileSystem::EnsureDirectoryExists(dir.c_str(), false))
		return;
	if (!FileSystem::CopyFilePath(bin.c_str(), dest.c_str(), false))
		Console.Error("CARDRW: could not keep the original '%s'", bin.c_str());
}

// Every file of a card: itself, and what an old .bin card or an external reader keeps beside it.
static std::vector<std::string> CardFiles(const std::string& path)
{
	std::vector<std::string> files = ACCardFile::IsLegacyCardFile(path) ? ACCardFile::LegacyFiles(path) :
	                                                                      std::vector<std::string>{path, path + ".render.png"};
	files.push_back(path + ".meta");
	return files;
}

static bool CardInUse(std::string_view name)
{
	const ACCardReader::Status st = ACCardReader::GetStatus();
	return std::find(std::begin(st.cards), std::end(st.cards), name) != std::end(st.cards) ||
	       std::find(std::begin(st.stacked), std::end(st.stacked), name) != std::end(st.stacked);
}

bool ACCardReader::RenameCard(const std::string& dir, std::string_view name, std::string_view new_name, Error* error)
{
	const std::string path = Path::Combine(dir, name);
	const std::string_view ext = ACCardFile::IsCardFile(name) ? ACCardFile::EXTENSION : ACCardFile::LEGACY_EXTENSION;
	std::string file(new_name);
	if (!file.ends_with(ext))
		file += ext;
	if (file.size() <= ext.size() || !Path::IsValidFileName(file) || ACCardFile::IsCardFile(file) != ACCardFile::IsCardFile(name))
	{
		Error::SetStringView(error, "That is not a valid card name.");
		return false;
	}
	const std::string new_path = Path::Combine(dir, file);
	if (FileSystem::FileExists(new_path.c_str()) || FileSystem::FileExists(ACCardFile::SavePath(new_path).c_str()))
	{
		Error::SetStringView(error, "A card with that name already exists.");
		return false;
	}
	if (CardInUse(name))
	{
		Error::SetStringView(error, "Remove the card from the reader first.");
		return false;
	}
	const std::vector<std::string> from = CardFiles(path), to = CardFiles(new_path);
	for (size_t i = 0; i < from.size(); i++)
	{
		if (FileSystem::FileExists(from[i].c_str()) && !FileSystem::RenamePath(from[i].c_str(), to[i].c_str(), error))
			return false;
	}
	ReplacePreselectedCard(path, new_path);
	return true;
}

bool ACCardReader::DeleteCard(const std::string& dir, std::string_view name, Error* error)
{
	const std::string path = Path::Combine(dir, name);
	if (CardInUse(name))
	{
		Error::SetStringView(error, "Remove the card from the reader first.");
		return false;
	}
	const std::string stamp = CardTimeStamp();
	for (const std::string& f : CardFiles(path))
	{
		if (!FileSystem::FileExists(f.c_str()))
			continue;
		BackupCardFile(f, stamp);
		if (!FileSystem::DeleteFilePath(f.c_str(), error))
			return false;
	}
	ReplacePreselectedCard(path, {});
	return true;
}

static std::atomic<u16> s_port_out{0}; // EXCARD reader latch: bit7 routes the UART to reader 2 (read by the UI too)
static std::atomic<u8> s_presence{0}; // bit0 card on reader 1, bit1 card on reader 2
static std::atomic<u8> s_ic_cards[2] = {}; // native IC: cards on each reader
static std::atomic<bool> s_sanwa_held{false}; // the Sanwa mech holds a card: only the game can eject it (read by the UI too)

// The card lock: latch bit 1 / bit 3 for reader 1 / 2, as SDBZ's driver drives it (card_driver.c
// 0x150478; cardrw_init sets it). 
static bool IcHeld(u32 slot) { return !(s_port_out.load(std::memory_order_relaxed) & (2u << (slot * 2))); }
static bool IcCanInsert(u32 slot) { return !s_ic_cards[slot]; }
static bool IcCanEject(u32 slot) { return s_ic_cards[slot] && !IcHeld(slot); }

class ExcardNativeDevice final : public CardUartDevice
{
public:
	std::array<ACNamcoICCard::Reader, 2> readers;
	std::array<std::vector<std::string>, 2> paths; // per card on the reader, same order as readers[].cards
	std::array<std::vector<ACCardFile::Card>, 2> files; // the inserted cards' art

	void TxByte(u8 value) override
	{
		const u32 slot = (s_port_out & 0x80) ? 1 : 0;
		ACNamcoICCard::Reader& r = readers[slot];
		const int cmd = r.Feed(value, m_wire);
		if (cmd == -2)
			CARD_LOG("IC: reader %u dropped a packet with a bad BCC", slot + 1);
		else if (cmd >= 0)
			CARD_LOG("IC: reader %u command %02X, %zu card(s), selected %d", slot + 1, cmd, r.cards.size(), r.selected);
		if (cmd == 0x34 && r.selected >= 0) // READ_PAGES
			StampStatus(slot, false);
		for (size_t i = 0; i < r.cards.size(); i++)
		{
			if (r.cards[i].dirty)
			{
				r.cards[i].dirty = false;
				Save(slot, i);
			}
		}
	}

private:
	// Written in the card format; an older .bin card is converted (and backed up) on its first write.
	void Save(u32 slot, size_t i)
	{
		const std::string old = paths[slot][i];
		const std::string path = ACCardFile::SavePath(old);
		files[slot][i].data = readers[slot].cards[i].data;
		const bool convert = old != path;
		if (convert)
		{
			KeepOriginalCard(old);
			const std::string stamp = CardTimeStamp();
			for (const std::string& f : ACCardFile::LegacyFiles(old))
				BackupCardFile(f, stamp);
		}
		Error error;
		if (!ACCardFile::Save(path, files[slot][i], &error))
		{
			Console.Error("CARDRW: failed to write card '%s': %s", path.c_str(), error.GetDescription().c_str());
			return;
		}
		if (!convert)
			return StampStatus(slot, true);
		for (const std::string& f : ACCardFile::LegacyFiles(old))
			FileSystem::DeleteFilePath(f.c_str());
		paths[slot][i] = path;
		SetStatusCard(slot, paths[slot]);
		ACCardReader::ReplacePreselectedCard(old, path);
		Console.WriteLn("CARDRW: converted %s to %s", Path::GetFileName(old).data(), Path::GetFileName(path).data());
		StampStatus(slot, true);
	}
};

// Raw byte bridge to an external reader (Windows named pipe / POSIX unix socket). It is the
// server and sees exactly what a reader on the cabinet's serial line would.
class ExternalPipeDevice final : public CardUartDevice
{
	std::string m_path;
	std::vector<u8> m_out;
	bool m_warned = false;
	u64 m_next_try = 0; // psxRegs.cycle before which a failed connect isn't retried

	// EXCARD only: the external reader owns the cards, so the sensor port asks it which readers hold
	// one. The query byte goes out only while no game exchange is in flight, so its
	// one-byte answer is the next thing the reader sends.
	bool m_ic;
	u32 m_tx_need = 0, m_rx_need = 0; // bytes left of the host packet / reply being framed
	std::vector<u8> m_tx_hdr, m_rx_hdr;
	u32 m_awaiting = 0; // host packets whose reply hasn't fully arrived
	u32 m_queries = 0; // presence queries not answered yet
	u64 m_last_rx = 0;
	u64 m_next_query = 0;

#ifdef _WIN32
	HANDLE m_pipe = INVALID_HANDLE_VALUE;
#else
	int m_pipe = -1;
#endif

	static constexpr u64 SECOND = 36864000;

	bool Connected() const
	{
#ifdef _WIN32
		return m_pipe != INVALID_HANDLE_VALUE;
#else
		return m_pipe >= 0;
#endif
	}

	void SetConnected(bool connected)
	{
		std::unique_lock lock(s_status_mutex);
		s_status.pipe_connected = connected;
	}

	void Close()
	{
		if (!Connected())
			return;
#ifdef _WIN32
		CloseHandle(m_pipe);
		m_pipe = INVALID_HANDLE_VALUE;
#else
		close(m_pipe);
		m_pipe = -1;
#endif
		m_awaiting = m_queries = m_tx_need = m_rx_need = 0;
		m_tx_hdr.clear();
		m_rx_hdr.clear();
		s_presence = 0;
		SetConnected(false);
		Console.Warning("CARDRW: external reader disconnected (%s)", m_path.c_str());
	}

	bool Connect()
	{
		if (Connected())
			return true;
		if (psxRegs.cycle < m_next_try)
			return false;
		m_next_try = psxRegs.cycle + SECOND;
#ifdef _WIN32
		const std::wstring wpath = StringUtil::UTF8StringToWideString(m_path);
		m_pipe = CreateFileW(wpath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (m_pipe != INVALID_HANDLE_VALUE)
		{
			DWORD mode = PIPE_READMODE_BYTE;
			SetNamedPipeHandleState(m_pipe, &mode, nullptr, nullptr);
		}
#else
		sockaddr_un addr = {};
		addr.sun_family = AF_UNIX;
		std::strncpy(addr.sun_path, m_path.c_str(), sizeof(addr.sun_path) - 1);
		m_pipe = socket(AF_UNIX, SOCK_STREAM, 0);
		if (m_pipe >= 0 && connect(m_pipe, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
		{
			close(m_pipe);
			m_pipe = -1;
		}
#endif
		if (!Connected())
		{
			if (!m_warned)
				Console.Warning("CARDRW: no external reader at %s yet", m_path.c_str());
			m_warned = true;
			return false;
		}
		Console.WriteLn(Color_StrongGreen, "CARDRW: connected to external reader at %s", m_path.c_str());
		m_warned = false;
		SetConnected(true);
		return true;
	}

	bool Write(const u8* data, size_t size)
	{
		if (!Connect())
			return false;
#ifdef _WIN32
		DWORD put = 0;
		const bool ok = WriteFile(m_pipe, data, static_cast<DWORD>(size), &put, nullptr) && put == size;
#else
		const bool ok = send(m_pipe, data, size, MSG_NOSIGNAL) == static_cast<ssize_t>(size);
#endif
		if (!ok)
			Close();
		return ok;
	}

	size_t Read(u8* data, size_t size)
	{
		if (!Connect())
			return 0;
#ifdef _WIN32
		DWORD avail = 0, got = 0;
		if (!PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &avail, nullptr))
		{
			Close();
			return 0;
		}
		if (!avail)
			return 0;
		if (!ReadFile(m_pipe, data, std::min<DWORD>(avail, static_cast<DWORD>(size)), &got, nullptr))
		{
			Close();
			return 0;
		}
		return got;
#else
		const ssize_t got = recv(m_pipe, data, size, MSG_DONTWAIT);
		if (got == 0 || (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
		{
			Close();
			return 0;
		}
		return got > 0 ? static_cast<size_t>(got) : 0;
#endif
	}

	// Frames 00 CMD LEN_hi LEN_lo body[LEN] BCC in either direction; true at a frame's last byte.
	static bool Frame(u8 b, std::vector<u8>& hdr, u32& need)
	{
		if (need)
			return --need == 0;
		hdr.push_back(b);
		if (hdr.size() < 4)
			return false;
		need = ((hdr[2] << 8) | hdr[3]) + 1;
		hdr.clear();
		return false;
	}

	void UpdatePresence()
	{
		const u64 now = psxRegs.cycle;
		if ((m_awaiting || m_queries) && now - m_last_rx > 3 * SECOND)
		{
			// The reader dropped a packet (MNCARDIF times out too) or doesn't speak the sideband.
			m_awaiting = m_queries = m_rx_need = 0;
			m_rx_hdr.clear();
		}
		if (m_awaiting || m_queries || m_tx_need || !m_tx_hdr.empty() || now < m_next_query)
			return;
		m_next_query = now + SECOND / 10;
		if (Write(&ACNamcoICCard::PRESENCE_QUERY, 1))
		{
			m_queries++;
			m_last_rx = now;
		}
	}

public:
	ExternalPipeDevice(std::string path, bool ic)
		: m_path(std::move(path))
		, m_ic(ic)
	{
	}

	~ExternalPipeDevice() override { Close(); }

	void TxByte(u8 value) override
	{
		m_out.push_back(value);
		if (m_ic && Frame(value, m_tx_hdr, m_tx_need))
		{
			m_awaiting++;
			m_last_rx = psxRegs.cycle;
		}
	}

	void Poll() override
	{
		if (!m_out.empty())
		{
			if (!Write(m_out.data(), m_out.size()) && m_ic)
				m_awaiting = 0; // went nowhere: no reply will come, like an unplugged reader
			CARD_LOG("TX %zu bytes to external reader", m_out.size());
			m_out.clear();
		}

		u8 buf[512];
		for (size_t got; (got = Read(buf, sizeof(buf))) != 0;)
		{
			CARD_LOG("RX %zu bytes from external reader", got);
			m_last_rx = psxRegs.cycle;
			for (size_t i = 0; i < got; i++)
			{
				if (m_ic && m_queries)
				{
					m_queries--;
					if (buf[i] != s_presence)
						Console.WriteLn("CARDRW: card %s reader 1, %s reader 2", (buf[i] & 1) ? "on" : "off", (buf[i] & 2) ? "on" : "off");
					s_presence = buf[i];
					continue;
				}
				if (m_ic && Frame(buf[i], m_rx_hdr, m_rx_need) && m_awaiting)
					m_awaiting--;
				m_wire.push_back(buf[i]);
			}
		}

		if (m_ic)
			UpdatePresence();
	}
};

// ---------------------------------------------------------------------------
// Sanwa CRP-1231 family, native. A card is one ACCardFile ("<card>.card.png"): the non-empty
// magnetic tracks back to back (69 bytes each), the print and the art. Older "<card>.bin" cards
// are converted on their first eject. Each eject backs the previous files up to backups/ (5 kept).
// ---------------------------------------------------------------------------
class SanwaNativeDevice final : public CardUartDevice, ACSanwaCrp::Effects
{
public:
	SanwaNativeDevice(ACSanwaCrp::Mech mech, std::string dir)
		: m_core(mech, *this)
		, m_dir(std::move(dir))
	{
	}
	~SanwaNativeDevice() override { m_core.Shutdown(); } // the mech ejects (and saves) a held card

	ACSanwaCrp::Core& Core() { return m_core; }
	std::string card; // the card the player puts in (full path); a dispensed card gets a new name

	void TxByte(u8 value) override
	{
		m_rx.push_back(value);
		std::vector<u8> tx;
		m_core.Feed(m_rx, tx);
		m_wire.insert(m_wire.end(), tx.begin(), tx.end());
	}

private:
	bool ReadCard(ACSanwaCrp::Tracks& tracks) override
	{
		m_card = {};
		if (!FileSystem::FileExists(card.c_str())) // a new card: blank tracks, nothing printed
		{
			m_printer.InsertCard({});
			return true;
		}
		Error error;
		if (!ACCardFile::Load(card, &m_card, &error))
		{
			Console.Error("CARDRW: cannot read card '%s': %s", card.c_str(), error.GetDescription().c_str());
			return false;
		}
		const std::vector<u8>& data = m_card.data;
		if (data.size() % ACSanwaCrp::TRACK_SIZE != 0 || data.size() > ACSanwaCrp::NUM_TRACKS * ACSanwaCrp::TRACK_SIZE)
		{
			Console.Error("CARDRW: '%s' holds %zu bytes of card data, not whole %zu-byte tracks", card.c_str(), data.size(), ACSanwaCrp::TRACK_SIZE);
			return false;
		}
		for (size_t i = 0; (i + 1) * ACSanwaCrp::TRACK_SIZE <= data.size(); i++)
			tracks[i].assign(data.begin() + i * ACSanwaCrp::TRACK_SIZE, data.begin() + (i + 1) * ACSanwaCrp::TRACK_SIZE);
		m_printer.InsertCard(std::move(m_card.ink));
		CARD_LOG("read %s", Path::GetFileName(card).data());
		StampStatus(0, false);
		return true;
	}

	void WriteCard(const ACSanwaCrp::Tracks& tracks) override
	{
		const std::string old = (m_core.Inserted() && !card.empty()) ? card : std::string();
		std::string path;
		if (old.empty()) // came out of the dispenser: card.N
		{
			for (int i = 0; i < 1000; i++)
			{
				path = Path::Combine(m_dir, fmt::format("card.{}{}", i, ACCardFile::EXTENSION));
				if (!FileSystem::FileExists(path.c_str()) && !FileSystem::FileExists(Path::Combine(m_dir, fmt::format("card.{}.bin", i)).c_str()))
					break;
			}
			m_card = {};
		}
		else
			path = ACCardFile::SavePath(old); // an older .bin card is saved in the new format
		FileSystem::EnsureDirectoryExists(std::string(Path::GetDirectory(path)).c_str(), true);

		m_card.data.clear();
		for (const std::vector<u8>& t : tracks)
			m_card.data.insert(m_card.data.end(), t.begin(), t.end());
		m_card.ink = m_printer.RemoveCard();

		const std::string stamp = CardTimeStamp();
		const bool convert = !old.empty() && old != path;
		if (convert)
			KeepOriginalCard(old);
		for (const std::string& f : convert ? ACCardFile::LegacyFiles(old) : std::vector<std::string>{path})
			BackupCardFile(f, stamp);
		Error error;
		if (!ACCardFile::Save(path, m_card, &error))
		{
			Console.Error("CARDRW: failed to write card '%s': %s", path.c_str(), error.GetDescription().c_str());
			return;
		}
		if (convert)
		{
			for (const std::string& f : ACCardFile::LegacyFiles(old))
				FileSystem::DeleteFilePath(f.c_str());
			ACCardReader::ReplacePreselectedCard(old, path);
			Console.WriteLn("CARDRW: converted %s to %s", Path::GetFileName(old).data(), Path::GetFileName(path).data());
		}
		CARD_LOG("wrote %s", Path::GetFileName(path).data());
		card = path;
		std::unique_lock lock(s_status_mutex);
		s_status.prints++;
		s_status.last_card = path;
		s_status.cards[0] = Path::GetFileName(path);
		s_status.last_write[0] = std::time(nullptr);
	}

	void QueuePrintImage(std::span<const u8> d) override { m_printer.QueuePrintImage(d); }
	void QueuePrintLine(std::span<const u8> d) override { m_printer.QueuePrintLine(d); }
	void RegisterFont(std::span<const u8> d) override { m_printer.RegisterFont(d); }
	void Erase(u8 begin, u8 end) override { m_printer.Erase(begin, end); }
	void CardTaken() override { SetStatusCard(0, std::string()); }

	void Poll() override { s_sanwa_held = m_core.HasCardInMech(); }

	ACSanwaCrp::Core m_core;
	SanwaPrinter m_printer;
	ACCardFile::Card m_card; // the card in the mech: its data and art (the ink is in the printer)
	std::string m_dir;
	std::vector<u8> m_rx;
};

// ---------------------------------------------------------------------------

static ExcardNativeDevice* s_ic = nullptr; // the active native device, if any
static SanwaNativeDevice* s_sanwa = nullptr;

std::unique_ptr<ACUARTDevice> ACCardReader::CreateDevice(const std::string& serial)
{
	s_ic = nullptr;
	s_sanwa = nullptr;
	s_port_out = 0;
	s_presence = 0;
	s_ic_cards[0] = s_ic_cards[1] = 0;
	s_sanwa_held = false;
	{
		std::unique_lock lock(s_status_mutex);
		s_status = {};
	}

	const auto& cfg = EmuConfig.Arcade;
	const Backend backend = GetEffectiveBackend(serial, cfg.CardReaderBackend);
	const ReaderInfo* info = GetReaderInfo(serial); // non-null unless Disabled
	std::unique_ptr<CardUartDevice> dev;
	if (backend == Backend::External)
	{
		const std::string path = GetPipePath(serial, cfg.CardReaderPipe);
		Console.WriteLn(Color_StrongGreen, "CARDRW: %s card reader -> external reader at %s", serial.c_str(), path.c_str());
		dev = std::make_unique<ExternalPipeDevice>(path, info->protocol == Protocol::Excard);
	}
	else if (backend == Backend::Native && info->protocol == Protocol::Excard)
		dev.reset(s_ic = new ExcardNativeDevice());
	else if (backend == Backend::Native && info->protocol == Protocol::SanwaCRP)
		dev.reset(s_sanwa = new SanwaNativeDevice(
			info->mech == Mech::C1231BR ? ACSanwaCrp::Mech::C1231BR : ACSanwaCrp::Mech::C1231LR, GetCardDirectory(serial, cfg.CardReaderFolder)));
	else
		return nullptr;

	const std::string card_dir = (backend == Backend::Native) ? GetCardDirectory(serial, cfg.CardReaderFolder) : std::string();
	{
		std::unique_lock lock(s_status_mutex);
		s_status.serial = serial;
		s_status.backend = backend;
		s_status.pipe_path = (backend == Backend::External) ? GetPipePath(serial, cfg.CardReaderPipe) : std::string();
		s_status.card_dir = card_dir;
	}
	if (backend == Backend::Native)
		Console.WriteLn(Color_StrongGreen, "CARDRW: %s card reader emulated natively, cards in %s", serial.c_str(), card_dir.c_str());
	return dev;
}

void ACCardReader::CheckForConfigChanges(const Pcsx2Config& old_config)
{
	const auto& a = EmuConfig.Arcade;
	const auto& b = old_config.Arcade;
	if (a.CardReaderBackend == b.CardReaderBackend && a.CardReaderPipe == b.CardReaderPipe && a.CardReaderFolder == b.CardReaderFolder)
		return;
	const std::string& serial = ACJV::GetGameId();
	if (!serial.empty())
		ACUART::SetupGameHandler(serial); // replugs the reader; the game sees it reset
}

bool ACCardReader::InsertCard(u32 slot, std::span<const std::string> paths)
{
	if (paths.empty())
		return false;
	std::string names(Path::GetFileName(paths[0]));
	if (s_ic && slot < 2)
	{
		if (!IcCanInsert(slot))
		{
			Console.Error("CARDRW: reader %u already holds a card", slot + 1);
			return false;
		}
		if (paths.size() > ACNamcoICCard::Reader::MAX_CARDS || (paths.size() == 2 && paths[0] == paths[1]))
		{
			Console.Error("CARDRW: reader %u takes one card, or two different cards", slot + 1);
			return false;
		}
		// Loaded first, put on together
		std::vector<ACNamcoICCard::Card> cards;
		std::vector<ACCardFile::Card> files;
		for (const std::string& path : paths)
		{
			ACCardFile::Card file;
			Error error;
			if (!ACCardFile::Load(path, &file, &error))
			{
				Console.Error("CARDRW: cannot read card '%s': %s", path.c_str(), error.GetDescription().c_str());
				return false;
			}
			if (file.data.size() != ACNamcoICCard::CARD_SIZE)
			{
				Console.Error("CARDRW: '%s' is not a %u-byte IC card", path.c_str(), ACNamcoICCard::CARD_SIZE);
				return false;
			}
			if (!cards.empty() && std::memcmp(cards[0].data.data(), file.data.data(), ACNamcoICCard::PAGE) == 0)
			{
				Console.Error("CARDRW: '%s' has the same card ID as '%s': a reader can't tell them apart",
					path.c_str(), paths[0].c_str());
				return false;
			}
			cards.push_back({file.data});
			files.push_back(std::move(file));
		}
		ACNamcoICCard::Reader& r = s_ic->readers[slot];
		r.cards = std::move(cards);
		r.selected = -1;
		s_ic->files[slot] = std::move(files);
		s_ic->paths[slot].assign(paths.begin(), paths.end());
		s_ic_cards[slot] = static_cast<u8>(paths.size());
		s_presence |= 1u << slot;
		SetStatusCard(slot, s_ic->paths[slot]);
		if (paths.size() > 1)
			names += fmt::format(" and {}", Path::GetFileName(paths[1]));
	}
	else if (s_sanwa && slot == 0 && paths.size() == 1)
	{
		// The player hands the card to the slot; the mech takes it on its next poll.
		if (s_sanwa->Core().HasCardInMech())
		{
			Console.Error("CARDRW: the reader still holds a card");
			return false;
		}
		s_sanwa->card = paths[0];
		s_sanwa->Core().SetInserted(true);
		SetStatusCard(slot, names);
	}
	else
		return false;
	Console.WriteLn(Color_StrongGreen, "CARDRW: inserted %s into reader %u", names.c_str(), slot + 1);
	return true;
}

bool ACCardReader::EjectCard(u32 slot)
{
	if (s_ic && slot < 2)
	{
		if (!IcCanEject(slot))
		{
			Console.Error("CARDRW: reader %u is locked: the game is using the card", slot + 1);
			return false;
		}
		s_ic->readers[slot].cards.clear();
		s_ic->readers[slot].selected = -1;
		s_ic->paths[slot].clear();
		s_ic->files[slot].clear();
		s_ic_cards[slot] = 0;
		s_presence &= ~(1u << slot);
	}
	else if (s_sanwa && slot == 0)
	{
		// Only a card not taken in yet can be pulled back; once inside, the game ejects it.
		if (s_sanwa->Core().HasCardInMech())
			return false;
		s_sanwa->Core().SetInserted(false);
	}
	else
		return false;
	SetStatusCard(slot, std::string());
	return true;
}

ACCardReader::Status ACCardReader::GetStatus()
{
	std::unique_lock lock(s_status_mutex);
	Status st = s_status;
	for (u32 slot = 0; s_ic && slot < 2; slot++)
	{
		st.can_insert[slot] = IcCanInsert(slot);
		st.can_eject[slot] = IcCanEject(slot);
	}
	if (s_sanwa)
		st.can_insert[0] = st.can_eject[0] = !s_sanwa_held;
	return st;
}

static std::string s_preselected[ACCardReader::MAX_SLOTS][ACCardReader::MAX_STACKED]; // under s_status_mutex

void ACCardReader::SetPreselectedCard(u32 slot, std::string path, u32 index)
{
	std::unique_lock lock(s_status_mutex);
	std::string (&pre)[MAX_STACKED] = s_preselected[slot];
	pre[index] = std::move(path);
	if (!pre[1].empty() && (pre[1] == pre[0] || pre[0].empty()))
		pre[1].clear(); // the second card stacks on a different first one
}

std::string ACCardReader::GetPreselectedCard(u32 slot, u32 index)
{
	std::unique_lock lock(s_status_mutex);
	return s_preselected[slot][index];
}

std::vector<std::string> ACCardReader::GetPreselectedCards(u32 slot)
{
	std::unique_lock lock(s_status_mutex);
	std::vector<std::string> cards;
	for (const std::string& pre : s_preselected[slot])
	{
		if (!pre.empty())
			cards.push_back(pre);
	}
	return cards;
}

void ACCardReader::ReplacePreselectedCard(const std::string& path, const std::string& new_path)
{
	std::unique_lock lock(s_status_mutex);
	for (auto& reader : s_preselected)
	{
		for (std::string& pre : reader)
		{
			if (pre == path)
				pre = new_path;
		}
		if (reader[0].empty())
			std::swap(reader[0], reader[1]);
	}
}

// EXCARD's reader port. +0 = output latch (reader power; bit7 routes the UART to
// reader 2), +2 = input: bit0/bit2 card ABSENT on reader 1/2, bit1/bit3 reader 1/2 ready.
static constexpr u32 PORT_BASE = 0x10200000;

bool ACCardReader::IsPortRange(u32 addr)
{
	if ((addr & 0x1ffffff0) != PORT_BASE)
		return false;
	const ReaderInfo* info = GetReaderInfo(ACJV::GetGameId());
	return info && info->protocol == Protocol::Excard;
}

u16 ACCardReader::PortRead16(u32 addr)
{
	switch (addr & 0xe)
	{
		case 0x0:
			return s_port_out;
		case 0x2:
		{
			const bool connected = s_ic || GetStatus().backend == Backend::External;
			if (!connected)
				return 0x05; // no reader ready, no card
			return 0x0a | ((s_presence & 1) ? 0 : 0x01) | ((s_presence & 2) ? 0 : 0x04);
		}
		default:
			return 0;
	}
}

void ACCardReader::PortWrite16(u32 addr, u16 value)
{
	if ((addr & 0xe) != 0)
		return;
	const u16 old = s_port_out.exchange(value);
	if ((value ^ old) & 0x80)
		CARD_LOG("UART -> reader %d", (value & 0x80) ? 2 : 1);
	for (u32 slot = 0; slot < 2; slot++)
	{
		const u16 bit = 2u << (slot * 2);
		if (!((value ^ old) & bit))
			continue;
		CARD_LOG("reader %u card lock %s", slot + 1, (value & bit) ? "released" : "holding the card");
		// Releasing pushes the cards out. The game then waits for the slot to read empty.
		if ((value & bit) && s_ic && s_ic_cards[slot] && EjectCard(slot))
			Console.WriteLn(Color_StrongGreen, "CARDRW: reader %u ejected its card", slot + 1);
	}
}
