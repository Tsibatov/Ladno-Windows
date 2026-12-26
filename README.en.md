# Ladno · RU ↔ EN

[Download for Windows x64](https://github.com/Tsibatov/Ladno-Windows/releases/latest/download/Ladno-Windows-x64.zip) · [Release notes and SHA-256](https://github.com/Tsibatov/Ladno-Windows/releases/latest) · [Русский](README.md)

Type `ghbdtn` and press Space. Ladno replaces the word with `привет` and switches to the Russian layout. In the other direction, `руддщ` becomes `hello`. Ladno works offline. The current interface is in Russian.

<img src="docs/settings.png" width="390" alt="Ladno settings with mode, shortcuts, dictionary and app support">

## Get started

1. Enable the standard US English and Russian ЙЦУКЕН keyboard layouts in Windows. Quit any other automatic layout switcher.
2. Extract **the entire ZIP** and run `Ladno.exe` as a regular user. The executable is unsigned. The [release page](https://github.com/Tsibatov/Ladno-Windows/releases/latest) includes the SHA-256 checksum.
3. Click **Проверить** (Test), choose an example and press Space in the test field. Click the tray icon «Л» to reopen settings.

Choose **Автозамена** for correction after Space, **Вручную** for shortcut-only correction or **Пауза** to pause.

| Action | Default shortcut |
| --- | --- |
| Correct the last word or a short single-line selection | `Ctrl + Alt + L` |
| Immediately restore the word and previous layout | `Ctrl + Alt + X` |
| Switch layouts or toggle pause | Assign in settings |

Click a shortcut and press a new key combination. `Esc` cancels capture and `Delete` clears the binding.

## How it works

Ladno maps the same physical keys to the other layout and looks up both forms. The included lists cover more than 426,000 word forms. A recognized original stays as typed, as do two unknown forms. For example, `here` and `руку` are both valid. Use manual correction to choose the other one.

Undo the same automatic correction three times within 30 minutes and Ladno will ask whether to keep that word as typed. Only confirmed exceptions are saved. The **Исключения** menu also lets you exclude an application.

## Compatibility and privacy

- Standard Windows Edit and RichEdit fields are supported. The Codex for Windows input field is in beta. Chrome and Edge support is experimental and off by default. Some custom editors may skip corrections.
- Ladno receives keyboard events through Windows Raw Input. It reads a limited text region around the caret in supported fields and uses Windows UI Automation for web editors. It skips fields identified as password or read-only. You can exclude sensitive apps entirely.
- Text stays on your computer. Ladno does not log keystrokes or use the clipboard. The last correction and undo counters are in memory. Settings and approved exceptions live in `%LOCALAPPDATA%\Ladno\settings.ini`. The optional personal dictionary is `personal.tsv` in the same folder.
- To update, quit from the tray and extract the new release into a fresh folder. Re-enable startup if the location changes. To uninstall, disable startup, exit Ladno and remove the extracted folder. You can keep your settings.

## Add a keyboard layout

Ladno currently supports the standard US English ↔ Russian PC pair. Contributions for other languages and layouts are welcome. [Propose a pair](https://github.com/Tsibatov/Ladno-Windows/issues/new?template=layout.yml) or [build, test and contribute](CONTRIBUTING.md).

The original code uses the [MIT License](LICENSE). The separate `common.tsv` data file uses [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). See [third-party notices](NOTICE.txt).
