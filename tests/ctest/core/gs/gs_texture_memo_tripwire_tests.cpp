// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The texture cache remembers a draw's lookup and the invalidations after it (GSTextureCache::LookupSourceForDraw,
// InvalidateVideoMemType) for as long as two generations and the page lists' versions stand. That is only right while
// every write to what those answers read moves one of them, so the writes go through a few helpers that do. This
// test reads the GS sources and fails on a direct write to that state anywhere but in those helpers' bodies, naming
// the file, the line and the helper to use. It sees writes, not reads, and only the forms below; a helper that
// forgets its own bump is the random-sequence test's to find (gs_texture_memo_sequence_tests.cpp).

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	/// One kind of direct write. A line matching `write` is allowed only inside the body of a definition whose
	/// first line matches one of `helpers` (or on that line, for a declaration or a one-line definition).
	struct Rule
	{
		const char* what;
		const char* key; ///< a line can only match `write` if it holds this
		const char* write;
		std::vector<const char*> helpers;
		const char* use;
		const char* only_in = nullptr; ///< if set, only files whose path contains this are read
	};

	const std::vector<Rule>& Rules()
	{
		static const std::vector<Rule> rules = {
			{"a texture cache generation written", "generation",
				R"((\+\+|--)\s*s_(target_)?generation\b|\bs_(target_)?generation\s*(\+\+|--|[-+*/|&^]?=[^=]))",
				{R"(static void Bump(Target)?Generation\(\))", R"(static inline u64 s_(target_)?generation =)"},
				"GSTextureCache::BumpGeneration() or BumpTargetGeneration()"},
			{"a page list's version written", "m_page_version",
				R"(\bm_page_version\s*(\[[^\]]*\]\s*(\+\+|--|[-+|&^]?=[^=])|=[^=]|\.fill\b|\.swap\b)|(\+\+|--)\s*[\w.>-]*m_page_version)",
				{R"(GSTextureCache::SourceMap::(Add|RemoveAt)\()", R"(std::array<u32, GS_MAX_PAGES> m_page_version = \{\};)"},
				"GSTextureCache::SourceMap::Add or RemoveAt"},
			{"a source's count of dropped blocks written", "m_blocks_dropped",
				R"((\+\+|--)\s*[\w.>-]*m_blocks_dropped\b|\bm_blocks_dropped\s*(\+\+|--|[-+|&^]?=[^=]))",
				{R"(GSTextureCache::SourceMap::ClearBlocks\()", R"(^\s*u32 m_blocks_dropped = 0;)"},
				"GSTextureCache::SourceMap::ClearBlocks"},
			{"a target list held outside TargetList", "FastList",
				R"(FastList\s*<\s*(GSTextureCache::)?Target\s*\*\s*>)",
				{R"(\bclass TargetList\b)"},
				"GSTextureCache::TargetList, whose changes move the target generation"},
			{"a source page list changed outside SourceMap", "m_map",
				R"(\bm_map\s*\[[^\]]*\]\s*\.\s*(InsertFront|push_front|EraseIndex|erase|pop_back|clear)\b)",
				{R"(GSTextureCache::SourceMap::(Add|RemoveAt|RemoveAll)\()"},
				"GSTextureCache::SourceMap::Add, RemoveAt or RemoveAll", "Renderers/HW/"},
			{"a source's valid blocks or complete layers dropped", "m_",
				R"(\bm_complete_layers\s*(&=|=\s*0\b)|\bm_valid\s*\[[^\]]*\]\s*(&=|=[^=])|\bu32\s*\*\s*(RESTRICT\s+)?\w+\s*=\s*[\w.>-]*m_valid\.get\(\))",
				{R"(GSTextureCache::SourceMap::ClearBlocks\()", R"(^\s*u8 m_complete_layers = 0;)"},
				"GSTextureCache::SourceMap::ClearBlocks", "Renderers/HW/"},
			{"a source's TEX0 or TEXA written", "m_TEX",
				R"(\b(s|src|source|tex)\s*->\s*m_TEX(0|A)\b(\.\w+|\[\w+\])*\s*([-+|&^]?=[^=]))",
				{R"(GSTextureCache::SetSourceTexture\()"},
				"GSTextureCache::SetSourceTexture (a pointer by this name that is a target needs another name)"},
			{"a surface's base block written outside SetTBP0 and SetTEX0", "m_TEX0",
				R"(\bm_TEX0(\.TBP0|\.U64|\.U32\[0\])?\s*=[^=])",
				{R"(\bvoid SetTBP0\()", R"(\bvoid SetTEX0\()", R"(GSTextureCache::Source::Source\()",
					R"(GSTextureCache::Source::UpdateLayer\()", R"(^\s*GIFRegTEX0 m_TEX0 = \{\};)"},
				"Surface::SetTBP0 or SetTEX0, which move the target generation through RangeChanged", "Renderers/HW/"},
			{"the temporary Z replaced", "m_temporary_z",
				R"(\bm_temporary_z\s*=[^=])",
				{R"(GSTextureCache::(SetTemporaryZ|InvalidateTemporaryZ)\()", R"(GSTexture\* m_temporary_z = nullptr;)"},
				"GSTextureCache::SetTemporaryZ or InvalidateTemporaryZ", "Renderers/HW/GSTextureCache"},
			{"the held pages changed", "m_held",
				R"(\bm_held\s*(\.\s*(push_back|emplace_back|erase|clear|insert|pop_back|resize|swap|assign)\b|=[^=]))",
				{R"(GSTextureCache::(HoldPages|DropHold|MaterialiseHold)\()"},
				"GSTextureCache::HoldPages, DropHold or MaterialiseHold", "Renderers/HW/GSTextureCache"},
			{"the deferred scratch copies changed", "m_deferred_scratch_copies",
				R"(\bm_deferred_scratch_copies\s*(\.\s*(push_back|emplace_back|erase|clear|insert|pop_back|resize|swap|assign)\b|=[^=]))",
				{R"(GSRendererHW::(TryDeferScratchCopy|MaterializeDeferredScratchCopyAt)\()", R"(\bvoid DropAllDeferredScratchCopies\(\))"},
				"GSRendererHW::TryDeferScratchCopy, MaterializeDeferredScratchCopyAt or DropAllDeferredScratchCopies"},
			{"an invalidation held back by the burst memo", "pending_rects",
				R"(\bpending_rects\s*\[[^\]]*\]\s*=[^=])",
				{R"(GSRendererHW::BurstMemoInvalidate\()"},
				"GSRendererHW::BurstMemoInvalidate"},
		};
		return rules;
	}

	struct Violation
	{
		std::string file;
		size_t line;
		std::string text;
		const Rule* rule;
	};

	/// The file's lines with comments, string literals and character literals blanked out, so that neither a write
	/// named in a comment nor a brace in a string is seen.
	std::vector<std::string> CodeLines(const std::string& text)
	{
		std::vector<std::string> lines(1);
		bool block = false;
		for (size_t i = 0; i < text.size(); i++)
		{
			const char c = text[i];
			const char n = i + 1 < text.size() ? text[i + 1] : '\0';
			if (c == '\n')
			{
				lines.emplace_back();
				continue;
			}
			if (block)
			{
				if (c == '*' && n == '/')
				{
					block = false;
					i++;
				}
				lines.back() += ' ';
				continue;
			}
			if (c == '/' && n == '*')
			{
				block = true;
				i++;
				lines.back() += ' ';
				continue;
			}
			if (c == '/' && n == '/')
			{
				while (i + 1 < text.size() && text[i + 1] != '\n')
					i++;
				continue;
			}
			if (c == '"' || c == '\'')
			{
				// A raw string literal is not needed in the files read, so it is not handled.
				lines.back() += c;
				for (i++; i < text.size() && text[i] != c && text[i] != '\n'; i++)
				{
					if (text[i] == '\\')
						i++;
				}
				lines.back() += c;
				continue;
			}
			lines.back() += c;
		}
		return lines;
	}

	/// The lines [first, last] of the definition whose first line is `head`: up to the brace that closes the first
	/// one opened, or the head line alone when a ';' comes before any '{'.
	std::pair<size_t, size_t> Body(const std::vector<std::string>& lines, size_t head)
	{
		int depth = 0;
		bool opened = false;
		for (size_t l = head; l < lines.size(); l++)
		{
			for (const char c : lines[l])
			{
				if (c == '{')
				{
					depth++;
					opened = true;
				}
				else if (c == '}')
				{
					if (--depth == 0 && opened)
						return {head, l};
				}
				else if (c == ';' && !opened)
					return {head, head};
			}
		}
		return {head, lines.size() - 1};
	}

	void Scan(const std::string& name, const std::string& text, std::vector<Violation>& out)
	{
		const std::vector<std::string> lines = CodeLines(text);
		for (const Rule& rule : Rules())
		{
			if ((rule.only_in && name.find(rule.only_in) == std::string::npos) || text.find(rule.key) == std::string::npos)
				continue;
			const std::regex write(rule.write);
			std::vector<std::regex> helpers;
			for (const char* h : rule.helpers)
				helpers.emplace_back(h);

			std::vector<bool> allowed(lines.size(), false);
			for (size_t l = 0; l < lines.size(); l++)
			{
				for (const std::regex& h : helpers)
				{
					if (!std::regex_search(lines[l], h))
						continue;
					const auto [first, last] = Body(lines, l);
					std::fill(allowed.begin() + first, allowed.begin() + last + 1, true);
				}
			}
			for (size_t l = 0; l < lines.size(); l++)
			{
				if (!allowed[l] && lines[l].find(rule.key) != std::string::npos && std::regex_search(lines[l], write))
					out.push_back({name, l + 1, lines[l], &rule});
			}
		}
	}

	std::string Message(const std::vector<Violation>& v)
	{
		std::ostringstream ss;
		for (const Violation& x : v)
		{
			std::string text = x.text;
			text.erase(0, text.find_first_not_of(" \t"));
			ss << x.file << ":" << x.line << ": " << x.rule->what << ": `" << text << "`\n    use " << x.rule->use
			   << "\n";
		}
		return ss.str();
	}
} // namespace

// The scanner itself: a write outside its helper is found, the same write in the helper's body is not, nor is a
// read, nor a write named in a comment.
TEST(GSTextureMemoTripwire, TheScannerFindsAWriteOutsideItsHelper)
{
	const std::string text =
		"void GSTextureCache::SourceMap::Add(Source* s, const GIFRegTEX0& TEX0)\n"
		"{\n"
		"\tm_page_version[page]++;\n"
		"}\n"
		"\n"
		"void GSTextureCache::Elsewhere()\n"
		"{\n"
		"\tconst u32 v = m_src.m_page_version[page];\n"
		"\tif (m_src.m_page_version[page] != v) {}\n"
		"\t// m_page_version[page]++ belongs in Add\n"
		"\tm_src.m_page_version[page]++;\n"
		"\ts_generation++;\n"
		"}\n";
	std::vector<Violation> v;
	Scan("Renderers/HW/GSTextureCache.cpp", text, v);
	std::sort(v.begin(), v.end(), [](const Violation& a, const Violation& b) { return a.line < b.line; });
	ASSERT_EQ(v.size(), 2u) << Message(v);
	EXPECT_EQ(v[0].line, 11u);
	EXPECT_STREQ(v[0].rule->what, "a page list's version written");
	EXPECT_EQ(v[1].line, 12u);
	EXPECT_STREQ(v[1].rule->what, "a texture cache generation written");
}

// Every GS source file: the state a remembered lookup or invalidation reads is written only in its helpers.
TEST(GSTextureMemoTripwire, TheStateTheMemoReadsIsWrittenOnlyThroughItsHelpers)
{
	const std::filesystem::path root(GS_SOURCE_DIR);
	ASSERT_TRUE(std::filesystem::is_directory(root)) << root;

	std::vector<std::filesystem::path> files;
	for (const auto& e : std::filesystem::recursive_directory_iterator(root))
	{
		const std::string ext = e.path().extension().string();
		if (e.is_regular_file() && (ext == ".cpp" || ext == ".h" || ext == ".inl"))
			files.push_back(e.path());
	}
	std::sort(files.begin(), files.end());

	std::vector<Violation> v;
	bool saw_cache = false;
	for (const std::filesystem::path& f : files)
	{
		std::ifstream in(f, std::ios::binary);
		std::stringstream ss;
		ss << in.rdbuf();
		const std::string name = std::filesystem::relative(f, root.parent_path()).generic_string();
		saw_cache |= name.find("GSTextureCache.cpp") != std::string::npos;
		Scan(name, ss.str(), v);
	}
	EXPECT_TRUE(saw_cache) << "GSTextureCache.cpp not found under " << root;
	EXPECT_TRUE(v.empty()) << "Direct writes to what the texture cache's remembered answers read:\n" << Message(v);
}
