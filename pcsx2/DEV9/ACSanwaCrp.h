// SPDX-FileCopyrightText: 2020-2025 wutno (https://github.com/GXTX), 2022-2023 tugpoat,

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).
// 2023 moonmagian, 2025-2026 PeanutNeko, 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Sanwa CRP-1231 magnetic card reader-printer (with card dispenser), protocol core.
// Port of Hi-Touch's internal/proto (itself a Go port of YACardEmu's CardIo), quirks included:
// Hi-Touch is the reference, and its transcripts replay against this core byte for byte
// (tests/ctest/core/sanwa_crp_tests.cpp). Pure: bytes in, bytes out, side effects via Effects.

#pragma once

#include "common/Pcsx2Types.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ACSanwaCrp
{
	static constexpr u8 STX = 0x02, ETX = 0x03, ENQ = 0x05, ACK = 0x06, NACK = 0x15;

	// Three 69-byte magnetic tracks.
	static constexpr size_t TRACK_SIZE = 0x45;
	static constexpr size_t NUM_TRACKS = 3;
	static constexpr size_t CARD_SIZE = TRACK_SIZE * NUM_TRACKS;

	using Tracks = std::array<std::vector<u8>, NUM_TRACKS>; // empty = blank track

	// C1231LR (reader-printer with card dispenser), C1231BR (adds the 0xD0 shutter, bitfield R byte).
	enum class Mech : u8
	{
		C1231LR,
		C1231BR,
	};

	enum class Position : u8
	{
		NoCard,
		Eject,
		ReadWriteHead,
		ThermalHead,
		DispenserThermal,
	};

	enum class Status : u8
	{
		Okay,
		SizeError,
		SyncError,
		SyntaxError,
		ChecksumError,
		ServerWaitingReply,
	};

	// P (error) status.
	static constexpr u8 P_NO_ERR = 0x30, P_READ_ERR = 0x31, P_MOTOR_ERR = 0x34, P_PRINT_ERR = 0x35,
						P_ILLEGAL_ERR = 0x38, P_SYSTEM_ERR = 0x41, P_TRACK_2_AND_3_READ_ERR = 0x56;
	// S (job) status.
	static constexpr u8 S_NO_JOB = 0x30, S_ILLEGAL_COMMAND = 0x32, S_RUNNING_COMMAND = 0x33,
						S_WAITING_FOR_CARD = 0x34, S_DISPENSER_EMPTY = 0x35, S_CARD_FULL = 0x37;

	// Everything the core does outside itself.
	struct Effects
	{
		virtual ~Effects() = default;
		// Loads the selected card's tracks. false = the file has a bad size (read error).
		virtual bool ReadCard(Tracks& tracks) = 0;
		// Flushes the tracks to the card file (on eject).
		virtual void WriteCard(const Tracks& tracks) = 0;
		virtual void QueuePrintImage(std::span<const u8>) {}
		virtual void QueuePrintLine(std::span<const u8>) {}
		virtual void RegisterFont(std::span<const u8>) {}
		virtual void Erase(u8 /*begin*/, u8 /*end*/) {}
		virtual std::time_t Now() { return std::time(nullptr); }
		// The card physically entering the mech / being ejected / taken out of the slot by the player.
		virtual void CardInserted() {}
		virtual void CardEjected() {}
		virtual void CardTaken() {}
	};

	class Core
	{
	public:
		Core(Mech mech, Effects& fx)
			: m_mech(mech)
			, m_fx(fx)
			, m_shutter(mech == Mech::C1231BR)
			, m_start(fx.Now())
		{
		}

		// Consumes at most one message (ENQ, one frame or one garbage byte) from the front of rx and
		// appends any reply to tx. Call until it stops making progress.
		Status Process(std::vector<u8>& rx, std::vector<u8>& tx)
		{
			const Status st = ReceivePacket(rx);
			if (st == Status::Okay)
				tx.push_back(ACK);
			else if (st == Status::ChecksumError)
				tx.push_back(NACK);
			else if (st == Status::ServerWaitingReply)
				BuildPacket(tx);
			return st;
		}

		// Feeds everything in rx, as a serial line would deliver it.
		void Feed(std::vector<u8>& rx, std::vector<u8>& tx)
		{
			while (!rx.empty())
			{
				const size_t before = rx.size(), out = tx.size();
				const Status st = Process(rx, tx);
				if (st == Status::SyntaxError || st == Status::SizeError)
					break;
				if (rx.size() == before && tx.size() == out)
					break;
			}
		}

		// The player puts a card in the slot (taken by the mech on the next poll).
		void SetInserted(bool v) { m_inserted = v; }
		bool Inserted() const { return m_inserted; }
		void SetDispenserEmpty(bool v) { m_dispenser_empty = v; }
		bool DispenserEmpty() const { return m_dispenser_empty; }
		bool WaitingForCard() const { return m_waiting_for_card; }
		bool HasCardInMech() const { return m_r != Position::NoCard; }
		Position GetPosition() const { return m_r; }
		// Flushes a held card (the mech ejects on shutdown).
		void Shutdown() { EjectCard(); }

	private:
		static void PopFront(std::vector<u8>& v, size_t n) { v.erase(v.begin(), v.begin() + std::min(n, v.size())); }

		Status ReceivePacket(std::vector<u8>& b)
		{
			if (b.empty())
				return Status::SizeError;
			if (b[0] == ENQ)
			{
				PopFront(b, 1);
				HandlePacket();
				return Status::ServerWaitingReply;
			}
			if (b[0] != STX)
			{
				PopFront(b, 1); // discard and resync
				return Status::SyncError;
			}
			if (b.size() < 8) // the shortest well-formed frame: STX COUNT CMD R P S ETX SUM
				return Status::SyntaxError;

			const size_t count = b[1];
			if (count < 2) // too short to ever complete: drop the STX and resync
			{
				PopFront(b, 1);
				return Status::SyncError;
			}
			if (count > b.size() - 2) // COUNT counts itself; the buffer also holds STX and SUM
				return Status::SizeError;
			if (b[count] != ETX)
			{
				PopFront(b, count); // the bad ETX and sum get resynced away a byte at a time
				return Status::ChecksumError;
			}

			// Checksum = COUNT ^ payload ^ ETX.
			u8 actual = static_cast<u8>(count);
			std::vector<u8> pkt(b.begin() + 2, b.begin() + 2 + (count - 2)); // payload, ETX excluded
			for (u8 v : pkt)
				actual ^= v;
			actual ^= ETX;
			const u8 sum = b[count + 1];
			PopFront(b, count + 2);

			// Quirk: a frame replaces the running command's arguments even when its checksum is bad.
			m_packet = pkt;
			if (sum != actual)
				return Status::ChecksumError;
			if (pkt.empty())
				return Status::Okay;

			// MT2EXP "Transfer Card Data" interrupts Eject and needs the eject done at receive time.
			// Only an eject still running: once it is done, the next card in must stay (Dragon Chronicle's
			// PRINT TEST right after its CARD DISPENSER TEST lost the card it had just been given).
			if (m_command == 0x80 && m_running)
				EjectCard();

			m_command = pkt[0];
			if (pkt.size() >= 4)
				m_packet.assign(pkt.begin() + 4, pkt.end()); // drop CMD and the host's three status bytes
			else
				m_packet.clear();

			// 0x7B continuation frames (sub 0x31) queue at receive time; there is no ENQ between them.
			if (m_command == 0x7B && !m_packet.empty() && m_packet[0] == 0x31)
				m_fx.QueuePrintImage(m_packet);

			SoftReset();
			m_s = S_RUNNING_COMMAND;
			m_running = true;
			m_step = 0;
			m_reply = {m_command, PositionValue(), m_p, m_s};
			return Status::Okay;
		}

		// Runs on every ENQ.
		void HandlePacket()
		{
			if (!m_running && m_s != S_ILLEGAL_COMMAND)
				m_s = S_NO_JOB;

			ProcessNewPosition();

			if (!m_running)
				return;
			m_waiting_for_card = false;
			// clang-format off
			switch (m_command)
			{
				case 0x10: CmdInitialize(); break;
				case 0x20: SoftReset(); m_running = false; break; // read status
				case 0x33: Cmd33ReadData2(); break;
				case 0x35: Cmd35GetData(); break;
				case 0x40: SoftReset(); m_running = false; break; // cancel
				case 0x53: Cmd53WriteData2(); break;
				case 0x78: SoftReset(); m_running = false; break; // print settings 2
				case 0x7A: m_fx.RegisterFont(m_packet); SoftReset(); m_running = false; break;
				case 0x7B: Cmd7BPrintImage(); break;
				case 0x7C: Cmd7CPrintLine(); break;
				case 0x7D: Cmd7DErase(); break;
				case 0x7E: Cmd7EPrintBarcode(); break;
				case 0x80: Cmd80EjectCard(); break;
				case 0xA0: CmdA0Clean(); break;
				case 0xB0: CmdB0DispenseCard(); break;
				case 0xC0: SoftReset(); m_running = false; break; // LED
				case 0xC1: SoftReset(); m_running = false; break; // print retry
				case 0xD0: CmdShutter(); break;
				case 0xE1: CmdE1SetRTC(); break;
				case 0xF0: CmdF0GetVersion(); break;
				case 0xF1: CmdF1GetRTC(); break;
				case 0xF5: SoftReset(); m_running = false; break; // battery
				default: SetSError(S_ILLEGAL_COMMAND); break;
			}
			// clang-format on
			m_step++;
		}

		void BuildPacket(std::vector<u8>& tx)
		{
			m_reply[1] = PositionValue();
			m_reply[2] = m_p;
			m_reply[3] = m_s;
			const u8 count = static_cast<u8>(m_reply.size() + 2);
			u8 sum = count;
			tx.push_back(STX);
			tx.push_back(count);
			for (u8 n : m_reply)
			{
				tx.push_back(n);
				sum ^= n;
			}
			tx.push_back(ETX);
			tx.push_back(sum ^ ETX);
		}

		void SoftReset()
		{
			m_p = P_NO_ERR;
			m_s = S_NO_JOB;
		}
		void SetPError(u8 code)
		{
			m_p = code;
			m_running = false;
		}
		void SetSError(u8 code)
		{
			m_s = code;
			m_running = false;
		}

		void EjectCard()
		{
			if (m_r == Position::NoCard)
				return;
			m_r = Position::Eject;
			WriteCard(); // the eject is what flushes the card
			m_fx.CardEjected();
		}

		void DispenseCard()
		{
			if (m_r != Position::NoCard)
				SetSError(S_ILLEGAL_COMMAND);
			else
				m_r = Position::DispenserThermal;
		}

		void ReadCard()
		{
			m_tracks = {};
			if (!m_fx.ReadCard(m_tracks))
			{
				m_tracks = {};
				SetPError(P_READ_ERR);
			}
		}

		void WriteCard()
		{
			m_fx.WriteCard(m_tracks);
			m_tracks = {};
		}

		// --- per-model behaviour ---

		u8 PositionValue() const
		{
			if (m_mech != Mech::C1231BR)
			{
				static constexpr u8 lr[] = {0x30, 0x34, 0x31, 0x32, 0x33}; // ASCII R byte
				return lr[static_cast<u8>(m_r)];
			}
			static constexpr u8 br[] = {0b00000, 0b00001, 0b11000, 0b00111, 0b11100};
			u8 v = m_shutter ? (1 << 7) : (1 << 6);
			if (!m_dispenser_empty)
				v |= 1 << 5;
			return v | br[static_cast<u8>(m_r)];
		}

		bool HasCard() const
		{
			if (m_mech == Mech::C1231BR)
				return m_r != Position::NoCard; // a card presented at the gate still counts
			return m_r != Position::NoCard && m_r != Position::Eject;
		}

		void ProcessNewPosition()
		{
			if (m_mech != Mech::C1231BR)
			{
				if (m_r == Position::Eject) // the player takes the ejected card
				{
					m_inserted = false;
					m_r = Position::NoCard;
					m_fx.CardTaken();
				}
				if (m_inserted && m_r == Position::NoCard)
				{
					m_fx.CardInserted();
					ReadCard();
					m_r = Position::ReadWriteHead;
					if (m_running && m_s == S_WAITING_FOR_CARD)
						m_s = S_RUNNING_COMMAND;
				}
				return;
			}
			if (m_command != 0xD0 && m_command != 0x33 && m_r == Position::Eject)
			{
				m_inserted = false;
				m_r = Position::NoCard;
				m_fx.CardTaken();
			}
			if (m_inserted && m_r == Position::NoCard)
			{
				m_fx.CardInserted();
				ReadCard();
				m_r = Position::Eject; // presented at the front, not taken in
				if (m_running && m_s == S_WAITING_FOR_CARD)
				{
					m_shutter = true;
					m_s = S_RUNNING_COMMAND;
				}
			}
		}

		void CmdInitialize()
		{
			if (m_mech != Mech::C1231BR)
			{
				// The mode argument is ignored on the LR: it ejects regardless.
				EjectCard();
				SoftReset();
				m_running = false;
				return;
			}
			if (!m_packet.empty() && m_packet[0] == 0x31) // eject after
				m_shutter = true;
			// BR init moves to the gate without flushing tracks or clearing P/S.
			m_r = Position::Eject;
			m_running = false;
		}

		void CmdShutter()
		{
			if (m_mech != Mech::C1231BR)
			{
				SetSError(S_ILLEGAL_COMMAND);
				return;
			}
			if (!m_packet.empty())
				m_shutter = m_packet[0] == 0x31; // open
			m_running = false;
		}

		// --- commands ---

		static std::pair<size_t, size_t> PairTracks(u8 track)
		{
			if (track == 0x33)
				return {0, 1};
			if (track == 0x34)
				return {0, 2};
			return {1, 2};
		}

		void Append(const std::vector<u8>& v) { m_reply.insert(m_reply.end(), v.begin(), v.end()); }

		void WaitForCard()
		{
			m_s = S_WAITING_FOR_CARD;
			m_waiting_for_card = true;
			m_step--;
		}

		void Cmd33ReadData2()
		{
			if (m_packet.size() < 3)
				return SetPError(P_SYSTEM_ERR);
			const u8 mode = m_packet[0], track = m_packet[2];
			if (m_step == 1)
			{
				if (mode == 0x32) // card capture: pull the card in, no data
				{
					if (!HasCard())
						WaitForCard();
					else
						m_r = Position::ReadWriteHead;
				}
				else if (!HasCard())
					WaitForCard();
				else
				{
					m_r = Position::ReadWriteHead;
					switch (track)
					{
						case 0x30:
						case 0x31:
						case 0x32:
							if (m_tracks[track - 0x30].empty())
								return SetPError(P_READ_ERR);
							Append(m_tracks[track - 0x30]);
							break;
						case 0x33:
						case 0x34:
						case 0x35:
						{
							const auto [a, b] = PairTracks(track);
							if (m_tracks[a].empty() || m_tracks[b].empty())
								return SetPError(P_READ_ERR);
							Append(m_tracks[a]);
							Append(m_tracks[b]);
							break;
						}
						case 0x36:
							for (const std::vector<u8>& t : m_tracks)
							{
								if (t.empty())
									SetPError(P_TRACK_2_AND_3_READ_ERR); // whichever track is empty (C++ quirk)
								else
									Append(t);
							}
							break;
						default:
							return SetPError(P_ILLEGAL_ERR);
					}
				}
			}
			if (m_step > 1)
				m_running = false;
		}

		void Cmd35GetData()
		{
			if (m_step == 1) // not at step 0: some hosts dislike an immediate reply
			{
				if (!HasCard())
					return SetPError(P_ILLEGAL_ERR);
				for (const std::vector<u8>& t : m_tracks)
				{
					if (t.empty())
						return SetPError(P_READ_ERR);
					Append(t);
				}
			}
			if (m_step > 1)
				m_running = false;
		}

		void Cmd53WriteData2()
		{
			if (m_packet.size() < 3)
				return SetPError(P_SYSTEM_ERR);
			const u8 mode = m_packet[0], track = m_packet[2];
			if (m_step == 1)
			{
				if (!HasCard() || mode == 0x31) // 0x31 = variable length, unimplemented
					SetPError(P_ILLEGAL_ERR);
				else
				{
					const std::vector<u8> data(m_packet.begin() + 3, m_packet.end());
					switch (track)
					{
						case 0x30:
						case 0x31:
						case 0x32:
							m_tracks[track - 0x30] = data;
							break;
						case 0x33:
						case 0x34:
						case 0x35:
						{
							if (data.size() < TRACK_SIZE + 1) // one more than a track (C++ quirk)
								return SetPError(P_SYSTEM_ERR);
							const auto [a, b] = PairTracks(track);
							m_tracks[a].assign(data.begin(), data.begin() + TRACK_SIZE);
							m_tracks[b].assign(data.begin() + TRACK_SIZE, data.end());
							break;
						}
						case 0x36:
							if (data.size() < CARD_SIZE)
								return SetPError(P_SYSTEM_ERR);
							for (size_t i = 0; i < NUM_TRACKS; i++)
								m_tracks[i].assign(data.begin() + i * TRACK_SIZE, data.begin() + (i + 1) * TRACK_SIZE);
							break;
						default:
							return SetPError(P_ILLEGAL_ERR);
					}
				}
			}
			if (m_step > 1)
				m_running = false;
		}

		// 7B / 7C: queue at step 0 and move to the thermal head, back to the R/W head at step 1.
		void PrintStep(size_t min_args, bool line)
		{
			if (m_packet.size() < min_args)
				return SetPError(P_SYSTEM_ERR);
			if (m_step == 0)
			{
				if (!HasCard())
					return SetPError(P_PRINT_ERR);
				if (line)
					m_fx.QueuePrintLine(m_packet);
				else
					m_fx.QueuePrintImage(m_packet);
				m_r = Position::ThermalHead;
			}
			else if (m_step == 1)
				m_r = Position::ReadWriteHead;
			if (m_step > 1)
				m_running = false;
		}
		void Cmd7BPrintImage() { PrintStep(8, false); }
		void Cmd7CPrintLine() { PrintStep(3, true); }

		void Cmd7DErase()
		{
			if (m_packet.size() < 2)
				return SetPError(P_SYSTEM_ERR);
			if (m_step == 0)
			{
				if (!HasCard())
					return SetPError(P_PRINT_ERR);
				m_r = Position::ThermalHead;
			}
			else if (m_step == 1) // the erase fires one step after the head move
			{
				m_fx.Erase(m_packet[0], m_packet[1]);
				m_r = Position::ReadWriteHead;
			}
			if (m_step > 1)
				m_running = false;
		}

		void Cmd7EPrintBarcode()
		{
			if (m_step == 1 && !HasCard())
				SetPError(P_ILLEGAL_ERR);
			if (m_step > 1)
				m_running = false;
		}

		void Cmd80EjectCard()
		{
			// MT2EXP "Transfer Card Data" needs two RUNNING replies before the card leaves.
			if (m_step == 2)
				EjectCard();
			if (m_step > 2)
				m_running = false;
		}

		void CmdA0Clean()
		{
			if (m_step == 1 && !HasCard())
			{
				m_s = S_WAITING_FOR_CARD; // unlike 0x33, no waitingForCard flag (C++ quirk)
				m_step--;
			}
			else if (m_step == 2)
				m_r = Position::ThermalHead;
			else if (m_step == 3)
				EjectCard();
			if (m_step > 3)
				m_running = false;
		}

		void CmdB0DispenseCard()
		{
			const u8 mode = m_packet.empty() ? 0x31 : m_packet[0];
			if (m_step == 1)
			{
				if (mode == 0x32) // check only
					m_s = m_dispenser_empty ? S_DISPENSER_EMPTY : S_CARD_FULL;
				else if (m_s != S_ILLEGAL_COMMAND)
				{
					if (HasCard())
						SetSError(S_ILLEGAL_COMMAND);
					else if (m_dispenser_empty)
						m_s = S_DISPENSER_EMPTY;
					else
						DispenseCard();
				}
			}
			else if (m_step == 2)
			{
				if (m_r == Position::DispenserThermal)
					m_r = Position::ReadWriteHead;
				else if (!m_dispenser_empty)
					SetPError(P_MOTOR_ERR);
			}
			if (m_step > 2)
				m_running = false;
		}

		static bool ParseRTC(std::span<const u8> s, std::tm& tm)
		{
			int v[6];
			for (int i = 0; i < 6; i++)
			{
				if (s[i * 2] < '0' || s[i * 2] > '9' || s[i * 2 + 1] < '0' || s[i * 2 + 1] > '9')
					return false;
				v[i] = (s[i * 2] - '0') * 10 + (s[i * 2 + 1] - '0');
			}
			tm = {};
			tm.tm_year = v[0] + 100; // yy = 20yy
			tm.tm_mon = v[1] - 1;
			tm.tm_mday = v[2];
			tm.tm_hour = v[3];
			tm.tm_min = v[4];
			tm.tm_sec = v[5];
			tm.tm_isdst = -1;
			return true;
		}

		void CmdE1SetRTC()
		{
			// The C++ parses its own reply buffer here; this takes the yymmddHHMMSS argument as intended.
			std::tm tm;
			if (m_packet.size() >= 12 && ParseRTC(m_packet, tm))
				m_set_time = std::mktime(&tm);
			SoftReset();
			m_running = false;
		}

		void CmdF0GetVersion()
		{
			static constexpr std::string_view version = "AP:S1234-5678,OS:S9012-3456,0000";
			m_reply.insert(m_reply.end(), version.begin(), version.end());
			SoftReset();
			m_running = false;
		}

		void CmdF1GetRTC()
		{
			const std::time_t now = m_fx.Now();
			const std::time_t t = m_set_time ? m_set_time + (now - m_start) : now;
			std::tm tm = {};
#ifdef _WIN32
			localtime_s(&tm, &t);
#else
			localtime_r(&t, &tm);
#endif
			char buf[16];
			std::strftime(buf, sizeof(buf), "%y%m%d%H%M%S", &tm);
			m_reply.insert(m_reply.end(), buf, buf + 12); // the C++ emits 12 zero bytes here (no room for NUL)
			SoftReset();
			m_running = false;
		}

		Mech m_mech;
		Effects& m_fx;
		bool m_shutter;

		Position m_r = Position::NoCard;
		u8 m_p = P_NO_ERR;
		u8 m_s = S_NO_JOB;
		Tracks m_tracks;

		int m_step = 0;
		u8 m_command = 0;
		bool m_running = false;
		std::vector<u8> m_packet; // args of the current command (after CMD and the 3 host status bytes)
		std::vector<u8> m_reply = {0, 0, 0, 0}; // CMD R P S [DATA...]

		std::time_t m_start;
		std::time_t m_set_time = 0; // 0 = never set through 0xE1

		bool m_inserted = false;
		bool m_waiting_for_card = false;
		bool m_dispenser_empty = false;
	};
} // namespace ACSanwaCrp
