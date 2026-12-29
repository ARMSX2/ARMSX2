// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The files of the Onimusha games: packed data, files with numbered parts, and their two kinds of pictures.

#pragma once

#include "GamePanels/Panel.h"

namespace GamePanels
{
	/// What a file that begins with "CPK" holds. A file of another kind comes back as it is, and one that is damaged as nothing.
	Buffer UnpackOnimusha(Bytes file);

	/// The part with this number of a file that begins with "LINK", unpacked, or nothing. Of several with one number it is the first.
	Buffer PartOfOnimusha(Bytes file, u32 number);

	/// Decodes and publishes one of the pictures in a file that begins with "OIM3". Several can share the colours. A picture with 16 of
	/// them can have more than one set, and `set` is the number of the one to use. False when there is no such picture.
	bool PublishOnimushaPicture(Bytes file, u32 which, const char* name, const Publish& publish, u32 set = 0);

	/// Decodes and publishes a picture in the form that the console's own film decoder takes, "ipum". False when it is none.
	bool PublishOnimushaStill(Bytes file, const char* name, const Publish& publish);

	/// The archive on the disc that has all files of a game. It begins with a list of where each is and how long.
	class OnimushaArchive
	{
	public:
		OnimushaArchive(const SectorReader& read, const Extent& list) : m_read(read), m_sector(list.sector), m_list(Read(read, list)) {}

		/// Whether it is the one that it should be.
		explicit operator bool() const { return !m_list.empty(); }

		/// The file with this number, unpacked, or nothing.
		Buffer File(u32 number) const;

		/// Where that file begins, to read several in the order in which they lie on the disc. An image of a disc can be packed in
		/// blocks of a megabyte, and then going back and forth unpacks each of them many times.
		u32 Place(u32 number) const;

	private:
		const SectorReader& m_read;
		u32 m_sector;
		Buffer m_list;
	};

	/// The icon of a thing or a weapon is a file of 256 by 128 with much room around it. This is what an icon has of that.
	inline constexpr int ONIMUSHA_ICON_LEFT = 52, ONIMUSHA_ICON_TOP = 11, ONIMUSHA_ICON_WIDTH = 152, ONIMUSHA_ICON_HEIGHT = 104;
	inline constexpr int ONIMUSHA_ICON_COLUMNS = 6;

	/// Publishes the icons in these files as one picture with a cell for each, in their order. The game adds their light to what is behind
	/// them, so what is black in a file is clear in the picture.
	bool PublishOnimushaIcons(const OnimushaArchive& archive, std::span<const u16> files, const char* name, const Publish& publish);
} // namespace GamePanels
