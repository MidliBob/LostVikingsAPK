#!/usr/bin/env python3
"""Unit tests of tools/assets/locale_audit.py — the local translation audit:
structural checks against the EXE texts and the glyph cache, the optional
reference comparison, the report and the exit codes. Standard library only;
the reference fixtures are synthetic, so the tests do not need content/ and
run on Windows and Linux from the repository root.

    python3 tests/test_locale_audit.py"""
import json
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools", "assets")
sys.path.insert(0, TOOLS)
import locale_audit as audit  # noqa: E402

AUDIT = os.path.join(TOOLS, "locale_audit.py")
RU = os.path.join(ROOT, "locale", "ru.json")
GLYPHS = os.path.join(TOOLS, "ps2p_glyphs.json")
EXE = os.path.join(ROOT, "exe_static.bin")
PY = sys.executable
ENV = dict(os.environ, PYTHONIOENCODING="utf-8")


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def read_text(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def run_audit(*args):
    return subprocess.run([PY, AUDIT, *args], capture_output=True, text=True,
                          encoding="utf-8", env=ENV)


def mutated_doc(**changes):
    """A copy of the real translation with the given pc changes applied."""
    doc = load(RU)
    for key, value in changes.items():
        if value is None:
            doc["pc"].pop(key, None)
        else:
            doc["pc"][key] = value
    return doc


class LocaleAuditTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.base = load(RU)
        cls.glyphs = load(GLYPHS)
        cls.en = audit.load_en(EXE)
        with open(RU, "rb") as f:
            cls.base_bytes = f.read()

    def test_real_ru_without_reference_passes(self):
        """The real translation, structural-only (no reference): exit 0."""
        with tempfile.TemporaryDirectory() as td:
            report = os.path.join(td, "ru.md")
            r = run_audit("--lang", "ru", "--locale-dir", os.path.join(ROOT, "locale"),
                          "--exe-static", EXE, "--reference", os.path.join(td, "no.json"),
                          "--report", report)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertIn("0 hard errors", r.stdout)
            self.assertIn("0 compared with the reference", r.stdout)
            text = read_text(report)
            self.assertIn("hard errors: 0", text)
            self.assertIn("review flags: 0", text)
            self.assertIn("compared with reference: 0", text)
            self.assertIn("the reference was not used", text)
            with open(RU, "rb") as f:
                self.assertEqual(f.read(), self.base_bytes)

    def test_structural_failures_are_hard_errors(self):
        """Each structural violation exits 1 and lands in the report."""
        cases = [
            ("missing key", {"10": None}, "missing keys"),
            ("lowercase", {"10": "ТЕСТ ё"}, "lowercase"),
            ("forbidden glyph", {"10": "КЛЮЧ €"}, "without a glyph"),
            ("extra key", {"390": "X"}, "extra keys"),
            ("token mismatch", {"64": "НАЖМИ 'F'."}, "tokens"),
            ("too long raw", {"255": "ОЧЕНЬ ДЛИННОЕ МЕНЮ СЛОВО ДАЛЕЕ"}, "at most 24"),
        ]
        for name, changes, needle in cases:
            with self.subTest(name):
                with tempfile.TemporaryDirectory() as td:
                    locale_dir = os.path.join(td, "locale")
                    os.makedirs(locale_dir)
                    with open(os.path.join(locale_dir, "ru.json"), "w", encoding="utf-8") as f:
                        json.dump(mutated_doc(**changes), f, ensure_ascii=False)
                    report = os.path.join(td, "ru.md")
                    r = run_audit("--lang", "ru", "--locale-dir", locale_dir,
                                  "--exe-static", EXE, "--reference", os.path.join(td, "no.json"),
                                  "--report", report)
                    self.assertEqual(r.returncode, 1, f"{name}: {r.stdout}")
                    self.assertIn("hard errors:", r.stderr)
                    text = read_text(report)
                    self.assertIn("## Hard errors", text)
                    self.assertIn(needle, text)

    def test_identical_reference_has_no_flags(self):
        """A reference equal to the translation: every string compared, no flags."""
        with tempfile.TemporaryDirectory() as td:
            ref = os.path.join(td, "ref.json")
            with open(ref, "w", encoding="utf-8") as f:
                json.dump({"pc": {"ru": dict(self.base["pc"])}}, f, ensure_ascii=False)
            report = os.path.join(td, "ru.md")
            r = run_audit("--lang", "ru", "--locale-dir", os.path.join(ROOT, "locale"),
                          "--exe-static", EXE, "--reference", ref, "--report", report)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertIn("0 review flags", r.stdout)
            text = read_text(report)
            self.assertIn("compared with reference: 390", text)
            self.assertIn("review flags: 0", text)
            self.assertIn("- none", text)

    def test_divergent_reference_is_flagged_not_fatal(self):
        """A clearly divergent reference string raises a review flag (exit 0),
        and --strict turns the flag into a failure."""
        ref_doc = {"pc": {"ru": dict(self.base["pc"])}}
        ref_doc["pc"]["ru"]["7"] = "QQQQQQQQQQQQ"
        ref_doc["pc"]["ru"]["64"] = "НАЖМИ 'F'."
        with tempfile.TemporaryDirectory() as td:
            ref = os.path.join(td, "ref.json")
            with open(ref, "w", encoding="utf-8") as f:
                json.dump(ref_doc, f, ensure_ascii=False)
            report = os.path.join(td, "ru.md")
            r = run_audit("--lang", "ru", "--locale-dir", os.path.join(ROOT, "locale"),
                          "--exe-static", EXE, "--reference", ref, "--report", report)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertIn("2 review flags", r.stdout)
            text = read_text(report)
            self.assertIn("review flags: 2", text)
            self.assertIn("| 7 |", text)
            self.assertIn("similarity", text)
            self.assertIn("tokens differ", text)
            r = run_audit("--lang", "ru", "--locale-dir", os.path.join(ROOT, "locale"),
                          "--exe-static", EXE, "--reference", ref, "--report", report,
                          "--strict")
            self.assertEqual(r.returncode, 1, r.stdout)

    def test_require_reference_without_reference_fails(self):
        with tempfile.TemporaryDirectory() as td:
            r = run_audit("--lang", "ru", "--locale-dir", os.path.join(ROOT, "locale"),
                          "--exe-static", EXE, "--reference", os.path.join(td, "no.json"),
                          "--report", os.path.join(td, "ru.md"), "--require-reference")
            self.assertEqual(r.returncode, 1, r.stdout)
            self.assertIn("no usable reference", r.stderr)

    def test_structural_errors_directly(self):
        """The structural function itself catches the violations."""
        errs = audit.structural_errors(mutated_doc(**{"10": "ТЕСТ ё"}), "ru", self.en, self.glyphs)
        self.assertTrue(any("lowercase" in e for e in errs))
        errs = audit.structural_errors(mutated_doc(**{"390": "X"}), "ru", self.en, self.glyphs)
        self.assertTrue(any("extra keys" in e for e in errs))
        errs = audit.structural_errors(self.base, "ru", self.en, self.glyphs)
        self.assertEqual(errs, [])


if __name__ == "__main__":
    unittest.main()