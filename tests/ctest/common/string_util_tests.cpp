// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "common/Pcsx2Defs.h"
#include "common/StringUtil.h"
#include <locale>
#include <clocale>
#include <gtest/gtest.h>

TEST(StringUtil, ToChars)
{
	ASSERT_EQ(StringUtil::ToChars(false), "false");
	ASSERT_EQ(StringUtil::ToChars(true), "true");
	ASSERT_EQ(StringUtil::ToChars(0), "0");
	ASSERT_EQ(StringUtil::ToChars(-1337), "-1337");
	ASSERT_EQ(StringUtil::ToChars(1337), "1337");
	ASSERT_EQ(StringUtil::ToChars(1337u), "1337");
	ASSERT_EQ(StringUtil::ToChars(13.37f), "13.37");
	ASSERT_EQ(StringUtil::ToChars(255, 16), "ff");
}

TEST(StringUtil, FromChars)
{
	ASSERT_EQ(StringUtil::FromChars<bool>("false").value_or(true), false);
	ASSERT_EQ(StringUtil::FromChars<bool>("true").value_or(false), true);
	ASSERT_EQ(StringUtil::FromChars<int>("0").value_or(-1), 0);
	ASSERT_EQ(StringUtil::FromChars<int>("-1337").value_or(0), -1337);
	ASSERT_EQ(StringUtil::FromChars<int>("1337").value_or(0), 1337);
	ASSERT_EQ(StringUtil::FromChars<u32>("1337").value_or(0), 1337);
	ASSERT_TRUE(std::abs(StringUtil::FromChars<float>("13.37").value_or(0.0f) - 13.37) < 0.01f);
	ASSERT_EQ(StringUtil::FromChars<int>("ff", 16).value_or(0), 255);
}

TEST(StringUtil, FromCharsBoolTakesWholeWordsOnly)
{
	for (const char* word : {"true", "yes", "on", "1", "enabled", "TRUE", "Yes", "eNaBlEd"})
		EXPECT_EQ(StringUtil::FromChars<bool>(word), std::optional<bool>(true)) << word;
	for (const char* word : {"false", "no", "off", "0", "disabled", "FALSE", "No", "dIsAbLeD"})
		EXPECT_EQ(StringUtil::FromChars<bool>(word), std::optional<bool>(false)) << word;

	for (const char* word : {"", "t", "y", "o", "en", "f", "n", "of", "dis", "true1", "10", "00", "offf", "trux", " on", "2"})
		EXPECT_EQ(StringUtil::FromChars<bool>(word), std::nullopt) << '"' << word << '"';

	// The word may be part of a longer text.
	EXPECT_EQ(StringUtil::FromChars<bool>(std::string_view("offline").substr(0, 3)), std::optional<bool>(false));
	EXPECT_EQ(StringUtil::FromChars<bool>(std::string_view("true").substr(0, 3)), std::nullopt);
}

TEST(StringUtil, FromCharsWithEndPtr)
{
	using namespace std::literals;

	std::string_view endptr;
	ASSERT_EQ(StringUtil::FromChars<u32>("123x456", 16, &endptr), std::optional<u32>(0x123));
	ASSERT_EQ(endptr, "x456"sv);

	ASSERT_EQ(StringUtil::FromChars<u32>("0x1234", 16, &endptr), std::optional<u32>(0u));
	ASSERT_EQ(endptr, "x1234"sv);

	ASSERT_EQ(StringUtil::FromChars<u32>("1234", 16, &endptr), std::optional<u32>(0x1234u));
	ASSERT_TRUE(endptr.empty());

	ASSERT_EQ(StringUtil::FromChars<u32>("abcdefg", 16, &endptr), std::optional<u32>(0xabcdef));
	ASSERT_EQ(endptr, "g"sv);

	ASSERT_EQ(StringUtil::FromChars<u32>("123abc", 10, &endptr), std::optional<u32>(123));
	ASSERT_EQ(endptr, "abc"sv);

	ASSERT_EQ(StringUtil::FromChars<float>("1.0g", &endptr), std::optional<float>(1.0f));
	ASSERT_EQ(endptr, "g"sv);

	ASSERT_EQ(StringUtil::FromChars<float>("2x", &endptr), std::optional<float>(2.0f));
	ASSERT_EQ(endptr, "x"sv);

	ASSERT_EQ(StringUtil::FromChars<float>(".1p", &endptr), std::optional<float>(0.1f));
	ASSERT_EQ(endptr, "p"sv);

	ASSERT_EQ(StringUtil::FromChars<float>("1", &endptr), std::optional<float>(1.0f));
	ASSERT_TRUE(endptr.empty());
}

#if 0
// NOTE: These tests are disabled, because they require the da_DK locale to actually be present.
// Which probably isn't going to be the case on the CI.

TEST(StringUtil, ToCharsIsLocaleIndependent)
{
	const auto old_locale = std::locale();
	std::locale::global(std::locale::classic());

	std::string classic_result(StringUtil::ToChars(13.37f));

	std::locale::global(std::locale("da_DK"));

	std::string dk_result(StringUtil::ToChars(13.37f));

	std::locale::global(old_locale);

	ASSERT_EQ(classic_result, dk_result);
}

TEST(StringUtil, FromCharsIsLocaleIndependent)
{
	const auto old_locale = std::locale();
	std::locale::global(std::locale::classic());

	const float classic_result = StringUtil::FromChars<float>("13.37").value_or(0.0f);

	std::locale::global(std::locale("da_DK"));

	const float dk_result = StringUtil::FromChars<float>("13.37").value_or(0.0f);

	std::locale::global(old_locale);

	ASSERT_EQ(classic_result, dk_result);
}

#endif

TEST(StringUtil, Ellipsise)
{
	ASSERT_EQ(StringUtil::Ellipsise("HelloWorld", 6, "..."), "Hel...");
	ASSERT_EQ(StringUtil::Ellipsise("HelloWorld", 7, ".."), "Hello..");
	ASSERT_EQ(StringUtil::Ellipsise("HelloWorld", 20, ".."), "HelloWorld");
	ASSERT_EQ(StringUtil::Ellipsise("", 20, "..."), "");
	ASSERT_EQ(StringUtil::Ellipsise("Hello", 10, "..."), "Hello");
}

TEST(StringUtil, EllipsiseInPlace)
{
	std::string s;
	s = "HelloWorld";
	StringUtil::EllipsiseInPlace(s, 6, "...");
	ASSERT_EQ(s, "Hel...");
	s = "HelloWorld";
	StringUtil::EllipsiseInPlace(s, 7, "..");
	ASSERT_EQ(s, "Hello..");
	s = "HelloWorld";
	StringUtil::EllipsiseInPlace(s, 20, "..");
	ASSERT_EQ(s, "HelloWorld");
	s = "";
	StringUtil::EllipsiseInPlace(s, 20, "...");
	ASSERT_EQ(s, "");
	s = "Hello";
	StringUtil::EllipsiseInPlace(s, 10, "...");
	ASSERT_EQ(s, "Hello");
}

TEST(StringUtil, StartsAndEndsWithNoCase)
{
	EXPECT_TRUE(StringUtil::StartsWithNoCase("HelloWorld", "hello"));
	EXPECT_TRUE(StringUtil::StartsWithNoCase("hello", "HELLO"));
	EXPECT_FALSE(StringUtil::StartsWithNoCase("HelloWorld", "world"));
	EXPECT_FALSE(StringUtil::StartsWithNoCase("", "hello"));

	EXPECT_TRUE(StringUtil::EndsWithNoCase("HelloWorld", "WORLD"));
	EXPECT_FALSE(StringUtil::EndsWithNoCase("World", "HelloWorld"));

	// A view shorter than the prefix does not start with it, whatever follows the view in memory.
	EXPECT_FALSE(StringUtil::StartsWithNoCase(std::string_view("HelloWorld").substr(0, 5), "helloworld"));
}

TEST(StringUtil, WildcardMatchIgnoresCaseUnlessAskedNotTo)
{
	for (const char* name : {"game.iso", "GAME.ISO", "Game.Iso", ".iso", "a.iso.iso"})
	{
		EXPECT_TRUE(StringUtil::WildcardMatch(name, "*.iso")) << name;
		EXPECT_TRUE(StringUtil::WildcardMatch(name, "*.ISO")) << name;
	}
	for (const char* name : {"game.chd", "game.iso.txt", "iso", ""})
		EXPECT_FALSE(StringUtil::WildcardMatch(name, "*.iso")) << name;

	EXPECT_TRUE(StringUtil::WildcardMatch("SLUS-12345_AABBCCDD.PNACH", "slus-?????_*.pnach"));
	EXPECT_FALSE(StringUtil::WildcardMatch("SLUS-1234_AABBCCDD.pnach", "slus-?????_*.pnach"));

	// The file picker of Big Picture (ImGuiFullscreen::PopulateFileSelectorItems) asks like this.
	EXPECT_TRUE(StringUtil::WildcardMatch("GAME.ISO", "*.iso", false));
	EXPECT_TRUE(StringUtil::WildcardMatch("Disc.Chd", "*.chd", false));

	EXPECT_TRUE(StringUtil::WildcardMatch("game.iso", "*.iso", true));
	EXPECT_FALSE(StringUtil::WildcardMatch("GAME.ISO", "*.iso", true));
	EXPECT_FALSE(StringUtil::WildcardMatch("Game.iso", "game.*", true));
}
