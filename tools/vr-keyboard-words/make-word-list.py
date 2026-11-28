#!/usr/bin/env python3
#
#  make-word-list.py
#  tools/vr-keyboard-words
#
#  Makes the VR screen keyboard's suggestion words (interface/resources/qml/darkride/words/WordList.js) from SCOWLv2's
#  data (scowl-pre.txt + data/basic, with data/exclude applied): the American words at SCOWL size 35 ("small"), single
#  words and contractions with their inflections, capitalised ones (days, months, languages, peoples, faiths, places)
#  kept capitalised. Nothing of SCOWL's code is run. Left out: any word in a group SCOWL marks offensive or vulgar, and,
#  given a never-suggest list (base64, one word a line), any word in a group holding one of its words (a line written
#  "=word" leaves out that one form only, its group's other words stay: a plural for people, not the adjective). Optional inputs:
#  an include list (plain text: words of our own, in the everyday band or offered ahead once four letters are typed,
#  and SCOWL words left out though not offensive) and a demote list (roots whose words are offered only once the typed
#  letters spell the root).
#
#  usage: python3 -I make-word-list.py --scowl <SCOWL data dir> --words <out words.txt> --report <out report.txt>
#             [--js <out WordList.js>] [--never <never-suggest.b64>] [--include <include.txt>] [--demote <demote.txt>]
#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
import argparse
import base64
import re

parser = argparse.ArgumentParser(description="the VR keyboard's suggestion words from SCOWLv2's data")
parser.add_argument("--scowl", required=True, help="SCOWLv2's data folder (scowl-pre.txt, basic, exclude)")
parser.add_argument("--words", required=True, help="out: the words, one a line, in order")
parser.add_argument("--report", required=True, help="out: counts")
parser.add_argument("--js", help="out: WordList.js")
parser.add_argument("--never", help="never-suggest list, base64 of one word a line")
parser.add_argument("--include", help="our own words: plain text, [core] and [first] sections")
parser.add_argument("--demote", help="roots whose words are offered only once the root is typed, one a line")
args = parser.parse_args()

data = args.scowl
NEVER = set()        # a word's whole group is left out
NEVER_FORMS = set()  # "=word": that form only
if args.never:
    for entry in base64.b64decode(open(args.never, "rb").read()).decode("utf-8").lower().split():
        if entry.startswith("="):
            NEVER_FORMS.add(entry[1:])
        else:
            NEVER.add(entry)
OURS35 = set()     # word forms at size 35 left out by the never-suggest list

SIZE_MAX = 35
# capitalised words (countries, languages, faiths, cities, first names) from larger sizes: to 40 in the everyday band,
# to 50 after the everyday words (8,000 or so: names and places, offered as more letters are typed)
CAPITALISED_CORE_SIZE_MAX = 40
CAPITALISED_SIZE_MAX = 50
BANNED_NOTES = {"offensive-1", "offensive-2", "vulgar-1", "vulgar-3"}
SKIP_POS = {"pre", "suf", "abbr", "x"}
BAD_ANNOTATIONS = set("-@!~")          # uncommon, archaic, infrequent, inapplicable ('*' and the export's '†' are fine)
OK_LEVELS = {"", "."}                  # non-variant, or 'include' (both forms in the default list)
WORD = re.compile(r"^[a-z]+(?:'[a-z]+)?$")
CAPITALISED = re.compile(r"^[A-Z][a-z]+(?:'[a-z]+)?$")   # "Tuesday", "English"; not "USA", "TV", "McDonald"
OURS = re.compile(r"^[A-Za-z]+(?:'[a-z]+)?$")              # an include list's word: "lol", "Latina", "VR"
VARIANT = re.compile(r"^(?:[ABZCD_][.=?v~V\-@x]?)(?: [ABZCD_][.=?v~V\-@x]?)*(?: \{\d+\})?$|^\+$")
LEMMA = re.compile(r"^(?P<lemma>\S+)(?: <(?P<pos>[^>]*)>)?(?: \{(?P<defn>[^}]*)\})?(?: \((?P<usage>[^)]*)\))?\s*$")

def size_ok(info, size_max=SIZE_MAX):
    # "35 [] [12dicts] [ukfreq] 40 [3esl] 70 [3of6]" or "60 US [town]": a size, then an optional region, then tags.
    # Returns (at size 35 for America, CORE): CORE = the untagged "[]" source at size 35, undocumented in SCOWL's docs;
    # its ~2,500 lines read as the everyday words (a guess, said so in CREDITS)
    tokens = info.split()
    ok, core = False, False
    i = 0
    while i < len(tokens):
        if tokens[i].isdigit():
            size = int(tokens[i])
            region = None
            j = i + 1
            if j < len(tokens) and tokens[j] in ("US", "GB", "CA", "AU"):
                region = tokens[j]
                j += 1
            if size <= size_max and region in (None, "US"):
                ok = True
                while j < len(tokens) and not tokens[j].isdigit():
                    if tokens[j] == "[]":
                        core = True
                    j += 1
        i += 1
    return ok, core

def us_ok(variant):
    # no variant info: every dialect. Otherwise an American ('A') or other ('_') spelling at a default level
    if variant is None or variant == "+":
        return True
    for code in re.sub(r" \{\d+\}$", "", variant).split():
        spelling, level = code[0], code[1:]
        if spelling in ("A", "_") and level in OK_LEVELS:
            return True
    return False

def strip_annotation(word):
    if word and word[-1] in "*†":
        word = word[:-1]
    if word and word[-1] in BAD_ANNOTATIONS:
        return None
    return word

def derived_forms(entries):
    # "did, done, doing, -" or "(did | @: didst), done": parenthesized alternatives may carry variant info
    forms = []
    depth, cur = 0, ""
    parts = []
    for ch in entries:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        parts.append(cur.strip())
    for part in parts:
        if part.startswith("(") and part.endswith(")"):
            for alt in part[1:-1].split("|"):
                alt = alt.strip()
                variant = None
                if ": " in alt:
                    variant, alt = alt.split(": ", 1)
                    variant = variant.strip()
                    # a derived variant info may be a bare level ('@'): not American-default
                    if variant and variant[0] not in "ABZCD_":
                        continue
                    if variant and not us_ok(variant):
                        continue
                forms.append(alt)
        else:
            forms.append(part)
    return [f for f in forms if f and f != "-"]

def read_groups(path):
    group = []
    with open(path, encoding="utf-8") as f:
        for raw in f:
            line = raw.rstrip("\n")
            if line.startswith("#:") and "::" in line:
                continue   # a file-format header
            if not line.strip():
                if group:
                    yield group
                group = []
                continue
            if line.startswith("##"):
                continue
            group.append(line)
    if group:
        yield group

def parse(path, words, banned, counts, cores):
    for group in read_groups(path):
        group_banned = False
        lemma_word = None
        kept = []
        for line in group:
            text = re.sub(r"\s#.*$", "", line)   # '#!' warnings and '#' comments
            parts = text.split(": ")
            if len(parts) < 2:
                continue
            info = parts[0]
            rest = parts[1:]
            variant = None
            if VARIANT.match(rest[0].strip()) and len(rest) > 1:
                variant = rest[0].strip()
                rest = rest[1:]
            m = LEMMA.match(rest[0].strip())
            if not m:
                counts["unparsed"] = counts.get("unparsed", 0) + 1
                continue
            usage = (m.group("usage") or "").strip()
            if usage in BANNED_NOTES:
                group_banned = True
            lemma = m.group("lemma")
            if lemma != "-":
                if lemma[0] in "-@!":
                    lemma_word = None   # the group's lemma is uncommon, archaic or infrequent
                else:
                    lemma_word = strip_annotation(lemma)
            pos = (m.group("pos") or "").split("/")[0]
            if pos in SKIP_POS:
                continue
            ok, core = size_ok(info)
            capitalised_core = False
            if lemma_word and CAPITALISED.match(lemma_word):
                capitalised_core = size_ok(info, CAPITALISED_CORE_SIZE_MAX)[0]
                ok = ok or size_ok(info, CAPITALISED_SIZE_MAX)[0]
            if path.endswith("/basic"):
                core = True   # data/basic: the determiners, pronouns and other basic words SCOWL adds at 35
            if not ok or not us_ok(variant):
                continue
            forms = []
            entries = ": ".join(rest[1:]).strip()
            if lemma != "-" and lemma_word:
                forms.append(lemma_word)
            if lemma != "-" and lemma_word:
                BASES.add(lemma_word)
            if entries:
                for form in derived_forms(entries):
                    form = strip_annotation(form)
                    if form:
                        forms.append(form)
            for form in forms:
                if "'" in form and pos != "s":
                    continue   # a possessive ("color's"); contractions are <s>
                if WORD.match(form) or CAPITALISED.match(form):
                    kept.append(form)
                    if core or (capitalised_core and CAPITALISED.match(form)):
                        cores.add(form)
        ours = bool(NEVER & {w.lower() for w in set(kept) | ({lemma_word} if lemma_word else set())})
        if ours and not group_banned:
            OURS35.update(kept)
        if group_banned or ours:
            banned.update(kept)
            if group_banned:
                BANNED35.update(kept)
            if lemma_word:
                banned.add(lemma_word)
            counts["banned groups"] = counts.get("banned groups", 0) + 1
        else:
            words.update(kept)

def read_exclude(path):
    out = set()
    with open(path, encoding="utf-8") as f:
        for line in f:
            m = re.match(r"^([A-Za-z'][^\s<]*)", line)
            if m and not line.startswith("="):
                out.add(m.group(1).lower())
    return out

BANNED35 = set()   # word forms at size 35 in a group SCOWL marks offensive or vulgar
BASES = set()      # words that are a group's lemma somewhere (not only an inflection: "jewel", not "jewels")
words, banned, counts, cores = set(), set(), {}, set()
parse(data + "/scowl-pre.txt", words, banned, counts, cores)
parse(data + "/basic", words, banned, counts, cores)
excluded = read_exclude(data + "/exclude")
banned_35 = banned & (words | cores) | {w for w in banned if WORD.match(w) or CAPITALISED.match(w)}
dropped_banned = len(words & banned)
words -= banned
dropped_excluded = len({w for w in words if w.lower() in excluded})
words = {w for w in words if w.lower() not in excluded}
dropped_forms = len({w for w in words if w.lower() in NEVER_FORMS})
words = {w for w in words if w.lower() not in NEVER_FORMS}
# a capitalised word with a lower-case twin ("May", "march", "Polish"): the lower-case one only, as typed it keeps the
# typed capital ("Mar" gives "March")
twins = {w for w in words if w[0].isupper() and w.lower() in words}
words -= twins
capitalised = {w for w in words if w[0].isupper()}

def read_include(path):
    sections = {"core": [], "first": [], "leave-out": []}
    section = None
    for raw in open(path, encoding="utf-8"):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line in ("[core]", "[first]", "[leave-out]"):
            section = line[1:-1]
            continue
        assert section, "a word before a section: " + line
        for word in line.split():
            assert OURS.match(word), "not a word: " + word
            sections[section].append(word)
    return sections

include = {"core": [], "first": [], "leave-out": []}
if args.include:
    include = read_include(args.include)
# SCOWL's words we don't offer though they aren't offensive (plurals nobody types: "Januaries"), exactly as written
left_out = set(include["leave-out"]) & words
words -= left_out
ours_words = include["core"] + include["first"]
for word in ours_words:
    assert word.lower() not in NEVER | NEVER_FORMS, "an include word is on the never-suggest list"
    # ours replaces SCOWL's spelling of the same word ("vr" never; "Indigenous" over "indigenous")
    words -= {w for w in words if w.lower() == word.lower()}
    words.add(word)
    cores.add(word)
    BASES.add(word)
first = sorted(set(include["first"]), key=lambda w: (len(w), w.lower()))

demote = []
if args.demote:
    demote = [w.lower() for line in open(args.demote, encoding="utf-8") for w in line.split("#", 1)[0].split()]
    for root in demote:
        assert WORD.match(root), "not a root: " + root
demoted = {w for w in words if any(w.lower().startswith(root) for root in demote)}

def order(word):
    # no frequency is in SCOWL's size: the everyday band, then the rest; each shorter first, a base word before an
    # inflected one of the same length ("Jewish" before "jewels"), then A to Z
    return (0 if word in cores else 1, len(word), 0 if word in BASES else 1, word.lower(), word)

ordered = sorted(words, key=order)
with open(args.words, "w", encoding="utf-8") as f:
    for w in ordered:
        f.write(w + "\n")
with open(args.report, "w", encoding="utf-8") as f:
    f.write("words %d (capitalised %d; capitalised twins of a lower-case word left out %d)\n"
            % (len(ordered), len(capitalised), len(twins)))
    f.write("removed by SCOWL's offensive/vulgar marks %d (forms in %d marked groups)\n"
            % (dropped_banned, counts.get("banned groups", 0)))
    f.write("removed by data/exclude %d\nunparsed lines (open compounds, not kept) %d\n" % (dropped_excluded, counts.get("unparsed", 0)))
    f.write("marked word forms at size 35 left out %d (lemmas and forms of any size never offered: %d)\ncore band %d\n"
            % (len(BANNED35), len(banned_35), len(words & cores)))
    f.write("never-suggest list: %d words (groups) + %d single forms; word forms at size 35 it left out %d; single forms left out %d\n"
            % (len(NEVER), len(NEVER_FORMS), len(OURS35), dropped_forms))
    f.write("include list: %d in the everyday band, %d offered ahead from the fourth letter, %d of SCOWL's left out\n"
            % (len(set(include["core"])), len(first), len(left_out)))
    f.write("demoted roots %d; words offered only once a root is typed %d\n" % (len(demote), len(demoted)))

HEADER = """//
//  WordList.js
//  interface/resources/qml/darkride/words
//
//  The VR keyboard's suggestion words (ScreenKeyWords.js): %d words, the everyday ones first. Generated by
//  tools/vr-keyboard-words/make-word-list.py from SCOWLv2 (Spell Checker Oriented Word Lists, version 2), release
//  2026.02.25 (none of SCOWL's own tools were run), with %d words of Darkride's own (tools/vr-keyboard-words/
//  include.txt): CREDITS.txt beside this file says what was taken, what was left out and how they're ordered. SCOWL's
//  words are SCOWL's, not Darkride's: SCOWL's notice follows, and its whole Copyright file is SCOWL-Copyright.txt
//  beside this file.
//
//  Copyright 2000-2026 by Kevin Atkinson
//
//  Permission to use, copy, modify, distribute, and sell any part of SCOWLv2, or
//  word lists created from it, is hereby granted without fee, provided that the
//  above copyright notice appears in all copies and that both the above
//  copyright notice and this notice appear in supporting documentation.  Kevin
//  Atkinson makes no representations about the suitability of this database for
//  any purpose.  It is provided "as is" without express or implied warranty.
//

.pragma library

// the words by their first letter (lower case), each letter's in order (the everyday ones first), a space between, in
// lines short enough to read: a letter's are joined and split the first time a word starting with it is typed
// (ScreenKeyWords.js). A capitalised word is offered capitalised whatever the case typed
var LETTERS = {
"""

def js_list(words):
    return "[" + ", ".join('"%s"' % w for w in words) + "]"

if args.js:
    letters = {}
    for w in ordered:
        letters.setdefault(w[0].lower(), []).append(w)
    blocks, total = [], 0
    for letter in sorted(letters):
        lines, cur = [], ""
        for w in letters[letter]:
            if cur and len(cur) + 1 + len(w) > 108:
                lines.append(cur)
                cur = w
            else:
                cur = w if not cur else cur + " " + w
        if cur:
            lines.append(cur)
        for line in lines:
            assert '"' not in line and "\\" not in line
        total += len(lines)
        blocks.append('    "%s": [\n' % letter + ",\n".join('        "%s"' % line for line in lines) + "\n    ]")
    everyday = {}
    for w in ordered:
        if w in cores:
            everyday[w[0].lower()] = everyday.get(w[0].lower(), 0) + 1
    first_by_letter, demote_by_letter = {}, {}
    for w in first:
        first_by_letter.setdefault(w[0].lower(), []).append(w)
    for root in sorted(set(demote)):
        demote_by_letter.setdefault(root[0], []).append(root)
    with open(args.js, "w", encoding="utf-8") as f:
        f.write(HEADER % (len(ordered), len(set(ours_words))))
        f.write(",\n".join(blocks))
        f.write("\n};\n\n")
        f.write("// Darkride's own words offered ahead of the rest once four letters of one are typed (include.txt's [first]),\n")
        f.write("// by first letter, shorter first\nvar FIRST = {\n")
        f.write(",\n".join('    "%s": %s' % (k, js_list(v)) for k, v in sorted(first_by_letter.items())))
        f.write("\n};\n\n")
        f.write("// how many of each letter's words (the first ones) are the everyday band: only one of these is put first for\n")
        f.write("// being what's typed ('jan' gives January before the name Jan)\nvar EVERYDAY = {\n")
        f.write(",\n".join('    "%s": %d' % (k, v) for k, v in sorted(everyday.items())))
        f.write("\n};\n\n")
        f.write("// roots whose words are offered only once the typed letters spell the root in full, by first letter\n")
        f.write("var SPELLED = {\n")
        f.write(",\n".join('    "%s": %s' % (k, js_list(v)) for k, v in sorted(demote_by_letter.items())))
        f.write("\n};\n")
    with open(args.report, "a", encoding="utf-8") as f:
        f.write("module lines %d, letters %d\n" % (total, len(letters)))
print(open(args.report).read())
