# Как помочь · Contributing to Ladno

Пишите по-русски или по-английски. Для новой языковой пары достаточно [описать раскладки](https://github.com/Tsibatov/Ladno-Windows/issues/new?template=layout.yml), показать несколько вымышленных примеров в обе стороны и указать слова, которые стоит сохранить. Если есть подходящий словарь, приложите ссылку на источник и лицензию. Личные словари, настройки и содержимое настоящей переписки оставьте у себя.

English and Russian contributions are welcome. The current mapping is US English ↔ Russian PC. A new language needs a keyboard mapping, vocabulary, Windows layout identification and tests. The notes below describe the current two-layout implementation.

## Build on Windows x64

Use Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, Swift for Windows x64 and Python 3. The release build uses Swift 6.2.3, MSVC v143 and Python 3.13. Run from the repository root in an **x64 Native Tools Command Prompt for VS 2022**.

```bat
windows\build.cmd
python -B -m unittest discover -s Tests
windows\test-native.cmd
windows\test-words.cmd
```

The build looks for `swiftc.exe` and the matching Swift runtime on `PATH`. Set `SWIFT_RUNTIME` to the directory containing `swiftCore.dll` if the runtime lives elsewhere. The C++ runtime comes from the x64 redistributable folder of Visual Studio 2022. The staging script checks the dependencies with `dumpbin`.

- Run `dist\Ladno.exe` to open the tray app. Use a regular user account.
- The native tests need both Windows layouts installed. They use their own Edit and RichEdit controls. Run `windows\test-native.cmd --benchmark` for timing measurements.
- `windows\test-words.cmd` checks the dictionary in both directions and verifies that recognized words stay unchanged.
- `windows\test-web.cmd` runs a local HTML fixture with Chrome installed under Program Files. It creates a separate desktop and browser profile in `.build`. The suite covers delayed selection, rapid typing, focus changes, undo and protected fields. It does not use a live chat.
- `python -B windows\tools\package.py` writes a ZIP and its SHA-256 file to `.build\windows`. The packager accepts only the reviewed release list. Test executables stay in `.build\windows\test-bin`.

## Propose another language

1. **Specify the layout pair.** Name the exact Windows keyboard variants and the languages. Two layouts for the same script may assign different letters to the same physical key. Include lowercase and Shift examples, punctuation, a common greeting and an ambiguous word in each direction.
2. **Check the physical keys.** [CoreBridge.swift](windows/CoreBridge.swift) pairs the US and Russian key rows. [editor.hpp](windows/editor.hpp) identifies installed physical layouts and chooses the destination. Unknown layouts must stay untouched. For additional pairs, make the choice explicit throughout the worker and the bridge. The current ABI uses a two-way flag.
3. **Keep one decision engine.** [Correction.swift](Sources/LadnoCore/Correction.swift) owns the layout pair, vocabulary categories, punctuation and exception precedence. Its ranges use UTF-16 units. Check the length assumptions before adding dead keys, combining marks or multi-character output. Keep manual correction and undo reversible.
4. **Document vocabulary rights.** Use a source and license that permit redistribution. Keep third-party data and attribution separate from the MIT code. [CommonWords.swift](windows/CommonWords.swift) expects strictly sorted UTF-8 rows for each language. The current index and the generator both know only `en` and `ru`.
5. **Test in both directions.** Add cases to [native tests](windows/tests.cpp) and the [independent word audit](windows/tests/words.cpp). Cover mixed case, punctuation, spaces, unchanged valid words, unknown words, personal rules and undo. For a Ukrainian layout, for instance, cover the physical positions of `і`, `ї`, `є` and `ґ` in the proposed variant.
6. **Keep editor operations safe.** Test a change of focus or caret during replacement. Skip the edit if the target is uncertain. Use synthetic input only. Never include user dictionaries, settings, profiles or typed text from real sessions in a pull request.

## Rebuild the large word list

Get the unmodified [Russian](https://raw.githubusercontent.com/hermitdave/FrequencyWords/525f9b560de45753a5ea01069454e72e9aa541c6/content/2018/ru/ru_full.txt) and [English](https://raw.githubusercontent.com/hermitdave/FrequencyWords/525f9b560de45753a5ea01069454e72e9aa541c6/content/2018/en/en_full.txt) tables from the pinned FrequencyWords revision. Keep them outside the repository and preserve line endings. The generator verifies both hashes before writing `windows/common.tsv`.

```bat
python -B windows\tools\make_dictionary.py ..\ru_full.txt ..\en_full.txt
```

See [NOTICE.txt](NOTICE.txt) for the data license. For small changes, start with a few synthetic examples and the hand-picked list in [desktop.tsv](windows/desktop.tsv). Rebuild and rerun the tests after changing vocabulary.
