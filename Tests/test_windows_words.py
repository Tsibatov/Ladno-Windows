import importlib.util
from pathlib import Path
import re
import unittest

WINDOWS = Path(__file__).resolve().parents[1] / "windows"
spec = importlib.util.spec_from_file_location("make_dictionary", WINDOWS / "tools/make_dictionary.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class WindowsDictionaryTests(unittest.TestCase):
    def test_frequency_filters_and_yo(self):
        source = ["ёжики 6", "ёжики 6", "счёт 60", "ещё 9900", "всем 59", "текст 5",
                  "хааа 100", "слово abc", "к-oд 700", "admin 100", "ключ 60 extra"]
        self.assertEqual(module.select(source, "ru"), {"ёжики", "ежики", "счёт", "счет"})
        self.assertEqual(module.select(["cats 120", "news 119", "field 20", "guess 19",
                                        "hi 800000", "mix3d 501", "okay! 500"], "en"), {"cats", "field"})

    def test_sorted_index_contract(self):
        # Match the bytewise, per-language search in CommonWords.swift.
        last = {"ru": b"", "en": b""}
        counts = {"ru": 0, "en": 0}
        allowed = {lang: re.compile(data[1] + "{4,24}") for lang, data in module.LANGUAGES.items()}
        with (WINDOWS / "common.tsv").open(encoding="utf-8") as data:
            for line in data:
                if line.startswith("#"):
                    continue
                lang, word = line.rstrip("\n").split("\t")
                raw = word.encode()
                self.assertGreater(raw, last[lang])
                self.assertRegex(word, allowed[lang])
                last[lang] = raw
                counts[lang] += 1
        self.assertGreater(counts["ru"], 290_000)
        self.assertGreater(counts["en"], 120_000)

    def test_greetings_available_without_expansion(self):
        base = WINDOWS.parent / "Sources/LadnoCore/Resources/words.tsv"
        small = set((WINDOWS / "desktop.tsv").read_text(encoding="utf-8").splitlines())
        small.update(base.read_text(encoding="utf-8").splitlines())
        for word in ["ru\tсалам", "ru\tсалям", "ru\tхай", "ru\tхэй", "ru\tхей",
                     "ru\tпривет", "en\thi", "en\they", "en\tok", "en\thello"]:
            self.assertIn(word, small)
        for wrong in ["en\tcfkfv", "en\t[fq", "ru\tрш", "ru\tрун", "ru\tщл"]:
            self.assertNotIn(wrong, small)


if __name__ == "__main__":
    unittest.main()
