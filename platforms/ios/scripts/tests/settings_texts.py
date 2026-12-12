"""Finds the English texts the settings screens show, and the rows that have no info text.

Run it to list what Localizable.xcstrings still lacks:
    python3 settings_texts.py [--json]
"""

import json
import re
import sys
from pathlib import Path

from ios_source import ASSETS, SWIFT, read

SCOPE_DIRS = ("Settings", "Controls", "Appearance", "Shaders", "Textures", "Gameplay", "Diagnostics", "Cheats")
SCOPE_FILES = ("App/HelpView.swift",)
CATALOG = ASSETS / "resources" / "Localizable.xcstrings"
LANGUAGES = ("ar", "ckb", "de", "es", "fr", "it", "ja", "ko", "pt", "zh-Hans")

ROW_CALLS = (
    "SettingsToggle", "SettingsPicker", "SettingsButton", "SettingsLabel", "SettingsGroup", "SettingsNote",
    "SettingsInfoButton", "NumberRow", "NumberSetting", "DynamicControlSlider", "particleSlider", "controlSlider",
    "hackPicker", "modePicker", "dumpToggle", "dnsRow", "Text", "Button", "Label", "Toggle", "Section",
    "navigationTitle", "localized", "alert", "confirmationDialog", "TextField",
    "title", "colourPicker", "inversion", "PerGameToggle", "PerGamePicker", "PerGameButton", "PerGameGroup",
    "PerGameNote", "HelpItem", "optionalRolePalettePicker", "statusRow", "SettingsGroupTitle", "controllerPrompt",
    "BackgroundControlSection", "controlToggle", "xmbMartSettingGroup", "dynamicSettingsGroup",
    "ConfirmedSettingsResetButton", "baseRate", "caption", "tile", "scopeRow", "stepper", "sizeStepper",
    "zoneStepper", "l", "ask", "runtimeConfirmation", "ContentUnavailableView", "Picker", "ColorPicker",
)
LABELS = ("title", "line", "info", "note", "hint", "label", "caption", "summary", "detail", "subtitle",
          "message", "placeholder", "prompt", "toggleTitle", "statusTitle", "statusLine", "question", "answer",
          "spoken", "confirm", "text", "confirmationTitle", "confirmationMessage", "completionMessage", "fallback")
TITLE_PROPERTIES = ("title", "titleKey", "label", "displayName", "detail", "details", "summary", "caption", "subtitle",
                    "shortTitle", "confirmationMessage")
# Computed texts in the settings files themselves: hardcoreStatus, selectedSkinDetail and the like.
TITLE_VAR = re.compile(r"\bvar\s+(?!accessibility)\w+(?:Title|Label|Name|Detail|Status|Message|Summary|Caption|Reason)\s*:\s*String\??\s*\{")
# Enums whose raw value is the shown name.
SHOWN_RAW_VALUES = ("BuiltInSettingsPreset", "BuiltInDynamicControlPreset", "Page")

LITERAL = r'"((?:[^"\\\n]|\\.)*)"'
CALL_LITERAL = re.compile(r"\b(?:%s)\(\s*(?:title:\s*)?(?:\.\w+,\s*)?%s" % ("|".join(ROW_CALLS), LITERAL))
LABEL_LITERAL = re.compile(r"\b(?:%s):\s*(?:[^,()\n\"]*\?\?\s*)?%s" % ("|".join(LABELS), LITERAL))
# A fixed pop-up text kept in a state variable until it is shown: resultMessage = "No archive was selected."
MESSAGE_ASSIGN = re.compile(r"\b\w+(?:Message|Title)\s*=\s*%s" % LITERAL)
TERNARY_LITERAL = re.compile(r"\?\s*%s\s*:\s*%s" % (LITERAL, LITERAL))
TITLE_TERNARY = re.compile(r"\btitle:\s*[\w.!]+\s*\?\s*%s\s*:" % LITERAL)
NAME_DICT = re.compile(r"\b(?:let|var)\s+(?:labels|names)\s*=\s*\[")
OPTION_TUPLE = re.compile(r"\(\s*(?:id:\s*)?[^(),\[\]\n]{1,80},\s*(?:title:\s*)?%s\s*\)" % LITERAL)
OPTION_ARRAY = re.compile(r"(?:options:\s*|\(\s*id:\s*\w+,\s*title:\s*String\)\]\s*=\s*|\.append\()[\[(]")
LABEL_ARRAY = re.compile(r"\bstatic let \w+Labels\s*=\s*\[([^\]]*)\]")
STRING_FUNC = re.compile(r"\bfunc \w*(?:[Tt]itle|[Ll]abel|[Nn]ame|[Ee]xplanation)\w*\([^)]*\)\s*->\s*String\??\s*\{")
ALL_CASES = re.compile(r"\b([A-Z]\w+)\.allCases\b")
CASE_LITERAL = re.compile(r"\bcase\s+[^:\n]+:\s*(?:return\s+)?%s" % LITERAL)
RETURN_LITERAL = re.compile(r"\breturn\s+%s" % LITERAL)
RAW_VALUE = re.compile(r"\bcase\s+\w+\s*=\s*%s" % LITERAL)
STATUS_VALUE = re.compile(r"\bstatusRow\([^()\n]*value:\s*%s" % LITERAL)
DICT_VALUE = re.compile(r'"[a-z0-9]+":\s*%s' % LITERAL)
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)



def strip_comments(text):
    return COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


def scope_files():
    files = [p for d in SCOPE_DIRS for p in sorted((SWIFT / d).rglob("*.swift"))]
    return files + [SWIFT / f for f in SCOPE_FILES]


def span(text, open_at):
    """Index just past the bracket that closes the one at open_at, skipping string literals."""
    pairs = {"(": ")", "[": "]", "{": "}"}
    depth, i = 0, open_at
    while i < len(text):
        c = text[i]
        if c == '"':
            i += 1
            while i < len(text) and text[i] != '"':
                i += 2 if text[i] == "\\" else 1
        elif c in pairs:
            depth += 1
        elif c in pairs.values():
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return len(text)


def unescape(s):
    s = re.sub(r"\\u\{([0-9A-Fa-f]+)\}", lambda m: chr(int(m.group(1), 16)), s)
    return json.loads('"%s"' % s)


IDENTIFIER = re.compile(r"\S*(?:[a-z][A-Z]|[._/$={}#]|[a-z]-[a-z0-9])\S*|[a-z0-9]+")


def wanted(s):
    words = re.sub(r"%[-+#0-9.]*(?:ll|l)?[a-z@]", "", s)
    return re.search(r"[^\W\d_]{2}", words) and not IDENTIFIER.fullmatch(s)


def enum_files(scope_texts):
    names = {n for t in scope_texts for n in ALL_CASES.findall(t)}
    found = []
    for path in sorted(SWIFT.rglob("*.swift")):
        text = read(path)
        if path.name != "AppLanguage.swift" and any(re.search(r"\benum\s+%s\b" % n, text) for n in names):
            found.append(path)
    return found


def body_texts(text, m):
    body = text[m.end() - 1:span(text, m.end() - 1)]
    yield from CASE_LITERAL.findall(body)
    yield from RETURN_LITERAL.findall(body)


def enum_titles(text):
    for prop in TITLE_PROPERTIES:
        for m in re.finditer(r"\bvar\s+%s\s*:\s*String\??\s*\{" % prop, text):
            yield from body_texts(text, m)
    for name in SHOWN_RAW_VALUES:
        for m in re.finditer(r"\benum\s+%s\b[^{]*\{" % name, text):
            yield from RAW_VALUE.findall(text[m.end() - 1:span(text, m.end() - 1)])


def option_titles(text):
    for m in OPTION_ARRAY.finditer(text):
        body = text[m.end() - 1:span(text, m.end() - 1)]
        for lit in OPTION_TUPLE.findall(body):
            yield lit
    for m in NAME_DICT.finditer(text):
        yield from DICT_VALUE.findall(text[m.end() - 1:span(text, m.end() - 1)])
    for m in LABEL_ARRAY.finditer(text):
        yield from re.findall(LITERAL, m.group(1))
    for m in STRING_FUNC.finditer(text):
        yield from body_texts(text, m)
        yield from DICT_VALUE.findall(text[m.end() - 1:span(text, m.end() - 1)])
    for m in TITLE_VAR.finditer(text):
        yield from body_texts(text, m)
    yield from STATUS_VALUE.findall(text)


def texts():
    """{English text: sorted source files} for every text the settings screens show."""
    found = {}
    scope = {p: strip_comments(read(p)) for p in scope_files()}

    def add(lit, path):
        if "\\(" in lit:
            return
        s = unescape(lit)
        if wanted(s):
            found.setdefault(s, set()).add(str(path.relative_to(SWIFT)))

    for path, text in scope.items():
        for pattern in (CALL_LITERAL, LABEL_LITERAL, MESSAGE_ASSIGN, TITLE_TERNARY):
            for lit in pattern.findall(text):
                add(lit, path)
        for pair in TERNARY_LITERAL.findall(text):
            for lit in pair:
                add(lit, path)
        for lit in option_titles(text):
            add(lit, path)
        for lit in enum_titles(text):
            add(lit, path)
        if path.name == "SettingsHelp.swift":
            for lit in re.findall(r":\s*%s,?\s*$" % LITERAL, text, re.M):
                add(lit, path)
    for path in enum_files(scope.values()):
        if path not in scope:
            for lit in enum_titles(strip_comments(read(path))):
                add(lit, path)
    return {k: sorted(v) for k, v in found.items()}


SPECIFIER = re.compile(r"%(?:\d+\$)?[-+#0-9.]*(?:ll|l)?[a-z@%]")


def placeholder_mismatches(strings=None):
    """[(key, language)] where a translation's format specifiers differ from the key's."""
    strings = catalog() if strings is None else strings
    bad = []
    def kinds(text, reorder):
        found = SPECIFIER.findall(text)
        return sorted(re.sub(r"\d+\$", "", s) for s in found) if reorder else sorted(found)

    for key, entry in strings.items():
        # String(format:) takes %1$@ for reordering; a lone %@ is often swapped by replacingOccurrences.
        reorder = len(SPECIFIER.findall(key)) > 1
        want = kinds(key, reorder)
        for lang, loc in entry.get("localizations", {}).items():
            value = loc.get("stringUnit", {}).get("value", "")
            if lang in LANGUAGES and kinds(value, reorder) != want:
                bad.append((key, lang))
    return bad


def catalog():
    return json.loads(read(CATALOG))["strings"]


def missing_languages(found=None, strings=None, same=(), same_in=None):
    """{text: [languages it lacks]} for settings texts that need a translation.

    A value equal to the English counts as missing, unless the text is in `same` (reads the same
    in every language) or the language is in `same_in[text]` (a word that language shares)."""
    found = texts() if found is None else found
    strings = catalog() if strings is None else strings
    same_in = same_in or {}
    gaps = {}
    for s in found:
        if s in same:
            continue
        have = strings.get(s, {}).get("localizations", {})
        values = {lang: have.get(lang, {}).get("stringUnit", {}).get("value") for lang in LANGUAGES}
        shared = same_in.get(s, "").split()
        lacking = [lang for lang, v in values.items() if not v or (v == s and lang not in shared)]
        if lacking:
            gaps[s] = lacking
    return gaps


INFO_ROWS = re.compile(r"\b(SettingsToggle|SettingsPicker|SettingsButton|NumberRow|DynamicControlSlider|PerGamePicker|"
                       r"PerGameToggle|dumpToggle|inversion|hackPicker|modePicker|dnsRow)\(")
HAS_INFO = re.compile(r"\binfo:\s*(?!nil\b|\"\")\S")


def help_titles():
    text = read(SWIFT / "Settings" / "SettingsHelp.swift")
    return set(re.findall(r'^\s*"((?:[^"\\]|\\.)*)"\s*:', text, re.M))


def number_setting_titles():
    text = read(SWIFT / "Settings" / "NumberSettings.swift")
    return dict(re.findall(r'static let (\w+) = NumberSetting\(\s*"([^"]+)"', text))


def rows_without_info(sources=None):
    """[(file, title)] for rows with a literal title and no info text anywhere."""
    table, numbers, gaps = help_titles(), number_setting_titles(), []
    if sources is None:
        sources = {str(p.relative_to(SWIFT)): read(p) for p in scope_files()}
    for name, source in sources.items():
        text = strip_comments(source)
        for m in INFO_ROWS.finditer(text):
            end = span(text, m.end() - 1)
            call = text[m.end():end]
            lit = re.match(r"\s*(?:title:\s*)?%s" % LITERAL, call)
            member = re.match(r"\s*\.(\w+)\b", call)
            if lit:
                title = unescape(lit.group(1))
            elif m.group(1) == "NumberRow" and member and member.group(1) in numbers:
                title = numbers[member.group(1)]
            else:
                continue
            chained = re.match(r"(?:\s*\.(?!settingsRow)\w+(?:\([^()]*(?:\([^()]*\)[^()]*)*\))?)*\s*\.settingsRow\(", text[end:])
            row_info = chained and HAS_INFO.search(text[end + chained.end() - 1:span(text, end + chained.end() - 1)])
            if HAS_INFO.search(call) or row_info or title in table:
                continue
            gaps.append((name, title))
    return gaps


if __name__ == "__main__":
    from test_ios_settings_translations import SAME_IN_EVERY_LANGUAGE, SAME_IN_SOME_LANGUAGES
    found = texts()
    gaps = missing_languages(found, same=SAME_IN_EVERY_LANGUAGE, same_in=SAME_IN_SOME_LANGUAGES)
    if "--json" in sys.argv:
        print(json.dumps({s: {"lacks": l, "files": found[s]} for s, l in gaps.items()}, indent=1, ensure_ascii=False))
    else:
        print("%d settings texts, %d lack a language, %d rows without info" % (len(found), len(gaps), len(rows_without_info())))
