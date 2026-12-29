#!/usr/bin/env python3
"""locale_audit.py — local check of a repository translation.

Reads locale/<lang>.json (the repository's own translation) and checks it two
ways, without ever modifying the translation and without any BAC/ROM dependency:

  1. structural checks — the rules the built-in bank build uses
     (tools/assets/build_locale_builtin.py, tests/test_locale_translation.py):
     390 keys "0".."389", only 6 and 257 blank, no lowercase letters, no line
     breaks, no leading/trailing spaces, every character in the glyph cache
     (the 8x8 one, or the Unifont 16x16 one for CJK codes), non-raw strings keep
     the English digits and single-quoted tokens, raw menu strings 255..272
     (257 aside) are single lines of <= 24 characters. Failures are hard
     errors and make the exit code 1.

  2. reference comparison (optional) — the official Blizzard Arcade Collection
     Russian from content/bac_lv_locale.json, which is NOT part of the
     repository: for every index the reference carries, digits and quoted
     tokens must match, and the strings are compared by similarity
     (difflib.SequenceMatcher) and length ratio. Review flags are raised for
     similarity < 0.5, length ratio > 2x, or differing tokens/digits; stylistic
     differences are NOT errors. The reference is never copied into the
     translation.

Usage:
  python3 tools/assets/locale_audit.py --lang ru [--locale-dir locale]
      [--exe-static exe_static.bin] [--reference content/bac_lv_locale.json]
      [--report content/locale_audit/ru.md] [--require-reference] [--strict]

The reference defaults to content/bac_lv_locale.json when it exists, else the
comparison is skipped with a notice; "--report -" prints the report to stdout
instead of writing a file. Standard library only; runs on Windows and Linux.
"""
import argparse
import difflib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import texts_exe  # noqa: E402

NSTR = 390                  # the translation covers exactly the EXE texts 0..389
EMPTY_OK = {6, 257}         # the blank trio: the only members allowed to be empty
RAW = {4, 5, 6}             # raw strings like the originals, tokens not comparable
MENU = set(range(255, 273))  # the title/options words at fixed cells; 257 is blank
MAX_RAW_LEN = 24            # the longest menu word the fixed cells carry
TOKEN = re.compile(r"'([^'\s]+)'")
DIGITS = re.compile(r'\d+')
CJK = {"ja", "ko", "zh-CN", "zh-TW"}
GLYPH8 = os.path.join(HERE, "ps2p_glyphs.json")
GLYPH16 = os.path.join(HERE, "unifont16_glyphs.json")
EXE_STATIC = os.path.join(ROOT, "exe_static.bin")
LOCALE_DIR = os.path.join(ROOT, "locale")
REFERENCE_DEFAULT = os.path.join(ROOT, "content", "bac_lv_locale.json")
REPORT_DIR = os.path.join(ROOT, "content", "locale_audit")
SIMILARITY_MIN = 0.5        # below this the strings count as noticeably divergent
LENGTH_RATIO_MAX = 2.0      # a string more than 2x the length of the other counts too


def load_json(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def load_glyphs(lang):
    """The glyph cache the language draws with: Unifont 16x16 for CJK codes."""
    return load_json(GLYPH16 if lang in CJK else GLYPH8)


def load_en(exe_path):
    """The English source texts of the static EXE image, by index."""
    doc = texts_exe.extract(texts_exe.load_image(exe_path))
    return {e["i"]: e["text"] for e in doc["entries"]}


def structural_errors(doc, lang, en, glyphs):
    """The hard structural rules; returns a list of error strings."""
    errs = []
    if not isinstance(doc, dict):
        return ["the translation file is not a JSON object"]
    code = doc.get("code")
    if code != lang:
        errs.append(f"code is {code!r}, expected {lang!r}")
    pc = doc.get("pc")
    if not isinstance(pc, dict):
        errs.append("the 'pc' table is missing or not an object")
        return errs
    keys = set(pc)
    expected = {str(i) for i in range(NSTR)}
    missing = sorted(expected - keys, key=int)
    extra = sorted(keys - expected, key=int)
    if missing:
        errs.append(f"pc is missing keys: {', '.join(missing)}")
    if extra:
        errs.append(f"pc has extra keys: {', '.join(extra)}")
    for i in range(NSTR):
        s = pc.get(str(i))
        if not isinstance(s, str):
            errs.append(f"pc[{i}] is not a string")
            continue
        if bool(s) == (i in EMPTY_OK):
            if i in EMPTY_OK:
                errs.append(f"pc[{i}] must be empty, it is {s!r}")
            else:
                errs.append(f"pc[{i}] is empty, only 6 and 257 may be")
            continue
        if "\n" in s or "\r" in s:
            errs.append(f"pc[{i}] contains a line break")
        if s != s.strip():
            errs.append(f"pc[{i}] has leading/trailing spaces")
        low = [c for c in s if c.isalpha() and c.islower()]
        if low:
            errs.append(f"pc[{i}] has lowercase letters: {''.join(low)!r}")
        bad = [c for c in s if c not in glyphs and c != " "]
        if bad:
            errs.append(f"pc[{i}] has characters without a glyph: {''.join(bad)!r}")
        if i not in RAW and i not in MENU:
            if TOKEN.findall(en[i]) != TOKEN.findall(s):
                errs.append(f"pc[{i}] tokens {TOKEN.findall(s)} != English {TOKEN.findall(en[i])}")
            if DIGITS.findall(en[i]) != DIGITS.findall(s):
                errs.append(f"pc[{i}] digits {DIGITS.findall(s)} != English {DIGITS.findall(en[i])}")
        if i in MENU and i != 257 and len(s) > MAX_RAW_LEN:
            errs.append(f"pc[{i}] is {len(s)} chars, the fixed cells carry at most {MAX_RAW_LEN}")
    return errs


def reference_table(ref, lang):
    """The reference's string table for one language, or None when unusable."""
    if not isinstance(ref, dict):
        return None
    pc = ref.get("pc")
    if not isinstance(pc, dict):
        return None
    table = pc.get(lang)
    if not isinstance(table, dict):
        return None
    return table


def review_flags(strings, ref, en):
    """Compare our strings with the reference; returns review flag dicts."""
    flags = []
    for i in range(NSTR):
        if i in EMPTY_OK:
            continue                      # the blank trio is not compared
        r = ref.get(str(i))
        if r is None:
            continue
        s = strings[str(i)].strip()
        rs = str(r).strip()
        sim = difflib.SequenceMatcher(None, s, rs).ratio()
        lens = (len(s), len(rs))
        ratio = max(lens) / max(min(lens), 1)
        reasons = []
        if TOKEN.findall(s) != TOKEN.findall(rs):
            reasons.append("tokens differ")
        if DIGITS.findall(s) != DIGITS.findall(rs):
            reasons.append("digits differ")
        if sim < SIMILARITY_MIN:
            reasons.append(f"similarity {sim:.2f} < {SIMILARITY_MIN}")
        if ratio > LENGTH_RATIO_MAX:
            reasons.append(f"length ratio {ratio:.1f}x > {LENGTH_RATIO_MAX}x")
        if reasons:
            flags.append({"i": i, "en": en[i], "ours": s, "ref": str(r),
                          "sim": sim, "ratio": ratio, "reasons": reasons})
    return flags


def _cell(text, width=90):
    """One markdown table cell: no pipes, no line breaks, capped length."""
    out = str(text).replace("|", "\\|").replace("\n", " / ").replace("\r", " / ")
    if len(out) > width:
        out = out[: width - 1] + "…"
    return out


def render_report(lang, translation_path, en, glyphs_name, n_glyphs, ref_path, ref_lang,
                  ref_table, flags, hard_errors, warnings, missing_ref_indices):
    """The markdown report: summary, hard errors, warnings, missing indices, flags."""
    lines = [f"# Locale audit: {lang}", ""]
    lines.append("Generated by tools/assets/locale_audit.py. Read-only: the "
                 "translation is never modified and the reference is never copied into it.")
    lines.append("")
    lines.append(f"- translation: {translation_path} ({NSTR} strings)")
    lines.append(f"- english source: exe_static.bin ({len(en)} texts)")
    lines.append(f"- glyph cache: {glyphs_name} ({n_glyphs} glyphs)")
    if ref_table is not None:
        lines.append(f"- reference: {ref_path} ({len(ref_table)} {ref_lang} strings)")
    else:
        lines.append("- reference: not used")
    lines.append("")
    lines.append("## Summary")
    lines.append("")
    compared = 0 if ref_table is None else sum(1 for i in range(NSTR) if str(i) in ref_table)
    lines.append(f"- strings: {NSTR}")
    lines.append(f"- compared with reference: {compared}")
    lines.append(f"- review flags: {len(flags)}")
    lines.append(f"- hard errors: {len(hard_errors)}")
    lines.append(f"- warnings: {len(warnings)}")
    lines.append("")
    lines.append("## Hard errors")
    lines.append("")
    if hard_errors:
        lines.extend(f"- {e}" for e in hard_errors)
    else:
        lines.append("- none")
    lines.append("")
    lines.append("## Warnings")
    lines.append("")
    if warnings:
        lines.extend(f"- {w}" for w in warnings)
    else:
        lines.append("- none")
    lines.append("")
    lines.append("## Indices without reference")
    lines.append("")
    if ref_table is None:
        lines.append("- the reference was not used; all indices lack one")
    elif missing_ref_indices:
        lines.append("- " + ", ".join(str(i) for i in missing_ref_indices))
    else:
        lines.append("- none")
    lines.append("")
    lines.append("## Review flags")
    lines.append("")
    if flags:
        lines.append("| index | EN | our | official | similarity | reason |")
        lines.append("|---|---|---|---|---|---|")
        for f in flags:
            lines.append(f"| {f['i']} | {_cell(f['en'])} | {_cell(f['ours'])} "
                         f"| {_cell(f['ref'])} | {f['sim']:.2f} | {'; '.join(f['reasons'])} |")
    else:
        lines.append("- none")
    lines.append("")
    return "\n".join(lines)


def main(argv=None):
    """The CLI: parse, audit, report, exit code."""
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--lang", required=True, help="the language code of the translation")
    ap.add_argument("--locale-dir", default=LOCALE_DIR, help="directory with <lang>.json")
    ap.add_argument("--exe-static", default=EXE_STATIC, help="the static EXE image")
    ap.add_argument("--reference", default=None,
                    help="the BAC locale JSON (default: content/bac_lv_locale.json if it exists)")
    ap.add_argument("--report", default=None,
                    help="markdown report path ('-' prints to stdout; default: content/locale_audit/<lang>.md)")
    ap.add_argument("--require-reference", action="store_true",
                    help="exit nonzero when no usable reference is available")
    ap.add_argument("--strict", action="store_true",
                    help="exit nonzero when review flags exist")
    args = ap.parse_args(argv)

    translation = os.path.join(args.locale_dir, f"{args.lang}.json")
    if not os.path.exists(translation):
        print(f"locale_audit: error: {translation} is missing", file=sys.stderr)
        return 1
    try:
        doc = load_json(translation)
    except (OSError, json.JSONDecodeError) as exc:
        print(f"locale_audit: error: cannot read {translation}: {exc}", file=sys.stderr)
        return 1
    try:
        en = load_en(args.exe_static)
    except (OSError, ValueError) as exc:
        print(f"locale_audit: error: cannot read {args.exe_static}: {exc}", file=sys.stderr)
        return 1
    glyphs = load_glyphs(args.lang)

    hard_errors = structural_errors(doc, lang=args.lang, en=en, glyphs=glyphs)

    ref_path = args.reference or REFERENCE_DEFAULT
    ref = None
    ref_table = None
    warnings = []
    if args.reference and not os.path.exists(ref_path):
        warnings.append(f"reference file {ref_path} is missing; comparison skipped")
    elif os.path.exists(ref_path):
        try:
            ref = load_json(ref_path)
        except (OSError, json.JSONDecodeError) as exc:
            warnings.append(f"reference {ref_path} is unreadable: {exc}")
    else:
        warnings.append(f"reference not found at {ref_path}; comparison skipped")
    if ref is not None:
        ref_table = reference_table(ref, args.lang)
        if ref_table is None:
            warnings.append(f"reference {ref_path} has no '{args.lang}' table; comparison skipped")
            ref = None
    if args.require_reference and ref is None:
        hard_errors.append("no usable reference (--require-reference)")

    missing = [i for i in range(NSTR) if ref is not None and str(i) not in ref_table] \
        if ref is not None else list(range(NSTR))
    flags = review_flags(doc["pc"], ref_table, en) if ref is not None else []

    report_path = args.report or os.path.join(REPORT_DIR, f"{args.lang}.md")
    report = render_report(args.lang, translation, en,
                           os.path.basename(GLYPH16 if args.lang in CJK else GLYPH8),
                           len(glyphs), ref_path, args.lang, ref_table,
                           flags, hard_errors, warnings, missing)
    if report_path == "-":
        print(report)
    else:
        os.makedirs(os.path.dirname(report_path), exist_ok=True)
        with open(report_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(report)

    compared = 0 if ref is None else sum(1 for i in range(NSTR) if str(i) in ref_table)
    print(f"locale_audit: {args.lang} — {NSTR} strings, {compared} compared with the reference, "
          f"{len(hard_errors)} hard errors, {len(flags)} review flags")
    if hard_errors:
        print(f"locale_audit: hard errors:", file=sys.stderr)
        for e in hard_errors:
            print(f"  - {e}", file=sys.stderr)
    if report_path != "-":
        print(f"locale_audit: report -> {report_path}")

    if hard_errors:
        return 1
    if args.strict and flags:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())