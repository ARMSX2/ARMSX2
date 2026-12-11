// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace LibretroCore
{
class AudioBatch
{
public:
	void Clear() { m_offset = m_remaining = 0; }

	// Only pull a new stereo block once the frontend has accepted the previous one.
	template <typename Stream, typename Submit>
	void Drain(Stream& stream, Submit submit)
	{
		auto available = stream.GetBufferedFramesRelaxed();
		while (m_remaining || available)
		{
			if (!m_remaining)
			{
				const auto frames = stream.PullFrames(m_input.data(), std::min(available, BLOCK_FRAMES));
				if (!frames)
					break;
				available -= frames;
				for (std::size_t i = 0; i < frames * 2; ++i)
					m_samples[i] = static_cast<std::int16_t>(std::clamp(m_input[i], -1.0f, 1.0f) * 32767.0f);
				m_offset = 0;
				m_remaining = frames;
			}
			const auto sent = std::min<std::size_t>(m_remaining, submit(m_samples.data() + m_offset * 2, m_remaining));
			if (!sent)
				break;
			m_offset += sent;
			m_remaining -= sent;
		}
	}

private:
	static constexpr std::uint32_t BLOCK_FRAMES = 2048;
	std::array<float, BLOCK_FRAMES * 2> m_input;
	std::array<std::int16_t, BLOCK_FRAMES * 2> m_samples;
	std::size_t m_offset = 0;
	std::size_t m_remaining = 0;
};
}
