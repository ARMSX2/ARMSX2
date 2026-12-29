// PadMacroPlayer.h — plays and records the pad in game time, one step per input poll
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <string>
#include <utility>
#include <vector>

/// Each stick is an X and a Y byte, left stick in the low half. A centred stick stays the player's.
struct PadMacroInput
{
	static constexpr uint32_t CENTRED = 0x7f7f7f7f;

	uint32_t buttons = 0;
	uint32_t sticks = CENTRED;

	void Add(const PadMacroInput& other)
	{
		buttons |= other.buttons;
		for (uint32_t half : {0x0000ffffu, 0xffff0000u})
		{
			if ((other.sticks ^ CENTRED) & half)
				sticks = (sticks & ~half) | (other.sticks & half);
		}
	}

	/// Each stick goes from what a macro `set` back to the `player`'s, unless a finger has moved it since.
	static uint32_t GiveBack(uint32_t now, uint32_t set, uint32_t player)
	{
		for (uint32_t half : {0x0000ffffu, 0xffff0000u})
		{
			if (!((now ^ set) & half))
				now = (now & ~half) | (player & half);
		}
		return now;
	}
};

class PadMacroPlayer
{
public:
	/// Holds `input` for a random time between the two, rounded to whole polls and at least one.
	struct Phase
	{
		PadMacroInput input;
		double min_ms;
		double max_ms;
	};

	/// `repeats` 0 plays until stopped.
	void Start(std::string name, std::vector<Phase> phases, uint32_t repeats)
	{
		Stop(name);
		if (!phases.empty())
			m_tracks.push_back({std::move(name), std::move(phases), repeats});
	}

	void Stop(const std::string& name)
	{
		std::erase_if(m_tracks, [&](const Track& track) { return track.name == name; });
	}

	void StopAll() { m_tracks.clear(); }

	bool IsPlaying() const { return !m_tracks.empty(); }

	bool IsPlaying(const std::string& name) const
	{
		return std::any_of(m_tracks.begin(), m_tracks.end(), [&](const Track& track) { return track.name == name; });
	}

	/// How long it has played, negative when it doesn't.
	double Elapsed(const std::string& name) const
	{
		const auto track = std::find_if(m_tracks.begin(), m_tracks.end(), [&](const Track& track) { return track.name == name; });
		return track == m_tracks.end() ? -1 : track->elapsed_ms;
	}

	/// The input to hold until the next poll, `poll_ms` later.
	PadMacroInput Poll(double poll_ms)
	{
		PadMacroInput input;
		for (auto track = m_tracks.begin(); track != m_tracks.end();)
		{
			if (track->left_ms < poll_ms / 2)
			{
				if (track->started && ++track->phase == track->phases.size())
				{
					track->phase = 0;
					if (track->repeats && --track->repeats == 0)
					{
						track = m_tracks.erase(track);
						continue;
					}
				}
				track->started = true;
				const Phase& phase = track->phases[track->phase];
				// The overshoot carries over, so the pattern keeps its average speed.
				track->left_ms = std::max(track->left_ms, -poll_ms) +
					std::uniform_real_distribution<double>(phase.min_ms, phase.max_ms)(m_random);
			}
			track->left_ms -= poll_ms;
			track->elapsed_ms += poll_ms;
			input.Add(track->phases[track->phase].input);
			++track;
		}
		return input;
	}

private:
	struct Track
	{
		std::string name;
		std::vector<Phase> phases;
		uint32_t repeats;
		size_t phase = 0;
		double left_ms = 0;
		double elapsed_ms = 0;
		bool started = false;
	};

	std::vector<Track> m_tracks;
	std::minstd_rand m_random{std::random_device{}()};
};

class PadMacroRecorder
{
public:
	void Start(double limit_ms, size_t limit_phases)
	{
		*this = {};
		m_limit_ms = limit_ms;
		m_limit_phases = limit_phases;
	}

	/// False once the recording is full.
	bool Add(PadMacroInput input, double poll_ms)
	{
		// A resting thumb is never quite still, and every new position is a step to edit.
		if (!m_phases.empty() && input.sticks != PadMacroInput::CENTRED && IsNear(input.sticks, m_phases.back().input.sticks))
			input.sticks = m_phases.back().input.sticks;
		else if (IsNear(input.sticks, PadMacroInput::CENTRED))
			input.sticks = PadMacroInput::CENTRED;

		const bool same = !m_phases.empty() && m_phases.back().input.buttons == input.buttons && m_phases.back().input.sticks == input.sticks;
		if (m_elapsed_ms + poll_ms > m_limit_ms || (!same && m_phases.size() == m_limit_phases))
			return false;
		if (!same)
			m_phases.push_back({input, 0, 0});
		m_elapsed_ms += poll_ms;
		m_phases.back().max_ms = m_phases.back().min_ms += poll_ms;
		return true;
	}

	double Elapsed() const { return m_elapsed_ms; }
	const std::vector<PadMacroPlayer::Phase>& Phases() const { return m_phases; }

private:
	static bool IsNear(uint32_t a, uint32_t b)
	{
		for (uint32_t shift = 0; shift < 32; shift += 8)
		{
			if (std::abs(static_cast<int>((a >> shift) & 0xff) - static_cast<int>((b >> shift) & 0xff)) > 16)
				return false;
		}
		return true;
	}

	std::vector<PadMacroPlayer::Phase> m_phases;
	double m_elapsed_ms = 0;
	double m_limit_ms = 0;
	size_t m_limit_phases = 0;
};
