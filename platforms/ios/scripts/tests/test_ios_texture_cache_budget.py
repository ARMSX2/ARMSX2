import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import ROOT, block, without_comments


REPLACEMENTS = ROOT / "pcsx2/GS/Renderers/HW/GSTextureReplacements.cpp"

# The cache's own code, with integer names and no console or OSD behind it.
DRIVER = r"""
#include <cassert>
#include <cstdint>
#include <list>
#include <mutex>
#include <unordered_map>
#include <vector>

#define TRANSLATE_FS(context, text) text
#define ICON_FA_CIRCLE_EXCLAMATION ""
using TextureName = int;
namespace fmt { template <typename... T> int format(T&&...) { return 0; } }
struct { template <typename... T> void WarningFmt(T&&...) {} } Console;
namespace Host { constexpr int OSD_WARNING_DURATION = 0; template <typename... T> void AddIconOSDMessage(T&&...) {} }

namespace GSTextureReplacements
{
	struct ReplacementTexture { std::vector<uint8_t> data; bool generated = false; };
	std::unordered_map<TextureName, ReplacementTexture> s_replacement_texture_cache;
	std::mutex s_replacement_texture_cache_mutex;
	size_t s_replacement_texture_cache_bytes = 0, s_replacement_texture_cache_budget = 0;
	std::list<TextureName> s_replacement_texture_lru;
	std::unordered_map<TextureName, std::list<TextureName>::iterator> s_replacement_texture_lru_map;
	bool s_replacement_cache_budget_hit = false;
	std::vector<TextureName> s_async_loaded_textures;
	size_t ReplacementTextureBytes(const ReplacementTexture& tex) { return tex.data.size(); }
	size_t GetReplacementCacheBudget() { return s_replacement_texture_cache_budget; }
	const TextureName shared_name = 13, its_owner = 3;
	const TextureName& GetFileOwner(const TextureName& name) { return name == shared_name ? its_owner : name; }
	const ReplacementTexture* InsertReplacementCacheLocked(const TextureName& name, ReplacementTexture& tex);
	void ResetReplacementCacheLocked();
	void TrimReplacementCache();
}
%s
int main()
{
	using namespace GSTextureReplacements;
	s_replacement_texture_cache_budget = 100;
	for (int name = 0; name < 5; name++)
	{
		ReplacementTexture tex{std::vector<uint8_t>(20, uint8_t(name))};
		InsertReplacementCacheLocked(name, tex);
	}
	s_async_loaded_textures = {shared_name, shared_name, 9};
	TrimReplacementCache();
	assert(s_replacement_texture_cache.size() == 1 && s_replacement_texture_cache.at(3).data == std::vector<uint8_t>(20, 3));
	assert(s_replacement_texture_cache_bytes == 20 && s_replacement_texture_cache_budget == 0);
	assert(s_replacement_texture_lru.size() == 1 && *s_replacement_texture_lru_map.at(3) == 3);

	// The trimmed cache still evicts its oldest entry first.
	s_replacement_texture_cache_budget = 40;
	for (int name = 5; name < 7; name++)
	{
		ReplacementTexture tex{std::vector<uint8_t>(20)};
		InsertReplacementCacheLocked(name, tex);
	}
	assert(!s_replacement_texture_cache.count(3) && s_replacement_texture_cache.size() == 2);
}
"""


class TextureCacheBudget(unittest.TestCase):
    def test_ios_sizes_the_cache_from_the_app_memory_limit(self):
        code = without_comments(REPLACEMENTS.read_text(encoding="utf-8"))
        budget = block(code, "size_t GSTextureReplacements::GetReplacementCacheBudget()")
        self.assertIn(
            "os_proc_available_memory()", budget,
            "iOS kills an app long before physical RAM runs out, so the budget has to come "
            "from what the app may still allocate")

    def test_low_memory_keeps_only_textures_waiting_for_their_upload(self):
        code = without_comments(REPLACEMENTS.read_text(encoding="utf-8"))
        functions = []
        for name in ("InsertReplacementCacheLocked(", "ResetReplacementCacheLocked()", "TrimReplacementCache()"):
            start = re.search(r"^(const |void ).*GSTextureReplacements::" + re.escape(name), code, re.M).start()
            functions.append(code[start:code.index("\n}\n", start) + 3])
        with tempfile.TemporaryDirectory() as build:
            source = Path(build) / "main.cpp"
            source.write_text(DRIVER % "\n".join(functions), encoding="utf-8")
            subprocess.run(["xcrun", "clang++", "-std=c++20", str(source), "-o", build + "/driver"], check=True)
            subprocess.run([build + "/driver"], check=True)


if __name__ == "__main__":
    unittest.main()
