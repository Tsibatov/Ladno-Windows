"""Reproduce the Windows word list from the pinned OpenSubtitles frequency tables."""
from hashlib import sha256
from pathlib import Path
import re
import sys

REV = "525f9b560de45753a5ea01069454e72e9aa541c6"
SOURCE = f"https://github.com/hermitdave/FrequencyWords/tree/{REV}/content/2018"
# Very short words are reviewed separately in desktop.tsv. Four-letter
# names and abbreviations in the long tail need stronger evidence too.
LANGUAGES = {
    "ru": ("32dfd94138aea2667ec455dcc8512029e39bd4b8ea70b09410d569b69d511a30", "[а-яё]", 60, 6),
    "en": ("7fea67ab954e2c01df6c608c9826e594cf36f8823b3243554f88245fb75dc506", "[a-z]", 120, 20),
}


def select(lines, lang):
    _, alphabet, short, normal = LANGUAGES[lang]
    valid = re.compile(alphabet + "{4,24}")
    stretched = re.compile(r"(.)\1\1")
    words = set()
    for line in lines:
        fields = line.split()
        if len(fields) != 2 or not fields[1].isdecimal():
            continue
        word, count = fields
        if int(count) < (short if len(word) == 4 else normal):
            continue
        if valid.fullmatch(word) and not stretched.search(word):
            words.add(word)
            if "ё" in word:
                words.add(word.replace("ё", "е"))
    return words


def main():
    if len(sys.argv) != 3:
        sys.exit(f"Pass ru/ru_full.txt and en/en_full.txt from {SOURCE}")
    data = [
        "# Additional Ladno vocabulary, a separate CC BY-SA 4.0 data file.",
        "# Based on FrequencyWords by Hermit Dave (OpenSubtitles 2018, OPUS).",
        "# https://opus.nlpl.eu/OpenSubtitles2018.php",
        "# " + SOURCE,
        "# Filtered by alphabet, length and frequency. No triple repeats. Also accept е for ё.",
        "# Sorted within each language, counts removed. Short words are in desktop.tsv.",
        "# https://creativecommons.org/licenses/by-sa/4.0/",
    ]
    for filename, lang in zip(sys.argv[1:], LANGUAGES):
        source = Path(filename).read_bytes()
        if sha256(source).hexdigest() != LANGUAGES[lang][0]:
            sys.exit(f"Unexpected {lang} data. Check the revision and preserve original line endings.")
        words = select(source.decode("utf-8").splitlines(), lang)
        data.extend(f"{lang}\t{word}" for word in sorted(words))
        print(lang, len(words))
    dest = Path(__file__).resolve().parents[1] / "common.tsv"
    dest.write_bytes(("\n".join(data) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main()
