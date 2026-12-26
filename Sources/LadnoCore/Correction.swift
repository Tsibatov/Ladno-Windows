#if !os(Windows)
import Foundation
#endif

public enum Layout: String, CaseIterable {
    case english = "com.apple.keylayout.US"
    case russian = "com.apple.keylayout.RussianWin"
    public var other: Layout { self == .english ? .russian : .english }
}

public struct KeyboardMap {
    private let keys: [Character: Character]

    public init(pairs: [(Character, Character)]) {
        keys = Dictionary(pairs, uniquingKeysWith: { first, _ in first })
    }

    public func convert(_ word: String) -> String? {
        var output = ""
        for character in word {
            guard let translated = keys[character] else { return nil }
            output.append(translated)
        }
        return output == word ? nil : output
    }
}

public struct Correction: Equatable {
    public let range: NSRange
    public let original: String
    public let replacement: String
    public let delimiter: String

    public init(range: NSRange, original: String, replacement: String, delimiter: String) {
        self.range = range
        self.original = original
        self.replacement = replacement
        self.delimiter = delimiter
    }

    public var inverse: Correction {
        Correction(range: NSRange(location: range.location, length: replacement.utf16.count),
                   original: replacement, replacement: original, delimiter: delimiter)
    }
    public var caret: Int { NSMaxRange(range) + delimiter.utf16.count }
}

public struct Recognizer {
    private static let builtIn: Vocabulary = {
        #if os(Windows)
        return Vocabulary(tsv: bundledWordList())
        #else
        #if LADNO_APP_BUNDLE
        let url = Bundle.main.url(forResource: "words", withExtension: "tsv")
        #else
        let url = Bundle.module.url(forResource: "words", withExtension: "tsv")
        #endif
        return Vocabulary(tsv: url.flatMap { try? String(contentsOf: $0, encoding: .utf8) } ?? "")
        #endif
    }()
    private let personal: Vocabulary
    public init(personal: Vocabulary = Vocabulary(tsv: "")) { self.personal = personal }

    /// Optional sentence boundary handling. Try the entire token first: a comma
    /// or a period on the US keyboard can also be the last letter of a word.
    public func sentenceCorrection(prefix: String, offset: Int, layout: Layout,
                                   map: KeyboardMap, manual: Bool) -> Correction? {
        let exact = correction(prefix: prefix, offset: offset, layout: layout, map: map, manual: manual)
        guard exact == nil, !manual, let space = prefix.last, space == " " || space == "\u{00a0}" else {
            return exact
        }
        var text = prefix.dropLast()
        let punctuation = ".,!?:;…"
        var suffix = ""
        while let last = text.last, punctuation.contains(last), suffix.count < 3 {
            suffix.insert(text.removeLast(), at: suffix.startIndex)
        }
        guard !suffix.isEmpty,
              let edit = correction(prefix: String(text) + String(space), offset: offset,
                                    layout: layout, map: map, manual: false) else { return nil }
        let source = (edit.original + suffix).lowercased()
        guard source.utf16.count <= 64,
              !personal.contains(source, category: "keep"),
              !personal.contains(source, category: layout == .english ? "en" : "ru") else { return nil }
        return Correction(range: edit.range, original: edit.original, replacement: edit.replacement,
                          delimiter: suffix + edit.delimiter)
    }

    /// prefix ends at the insertion point; offset is its AX UTF-16 location in the field.
    public func correction(prefix: String, offset: Int, layout: Layout,
                           map: KeyboardMap, manual: Bool) -> Correction? {
        var text = prefix[...]
        var delimiter = ""
        if text.last == " " || text.last == "\u{00a0}" {
            delimiter = String(text.removeLast())
        } else if !manual { return nil }
        let word = String(text.reversed().prefix { !$0.isWhitespace }.reversed())
        guard !word.isEmpty, word.utf16.count <= 64,
              offset == 0 || word.utf16.count < text.utf16.count,
              let result = map.convert(word) else { return nil }
        if !manual {
            let source = word.lowercased()
            let target = result.lowercased()
            if personal.contains(source, category: "keep") { return nil }
            if personal.contains(source, category: "switch") {
                return Correction(range: NSRange(location: offset + text.utf16.count - word.utf16.count,
                                                 length: word.utf16.count),
                                  original: word, replacement: result, delimiter: delimiter)
            }
            let from = layout == .english ? "en" : "ru"
            let to = layout == .english ? "ru" : "en"
            guard word.count >= 2, !word.contains("@"), !word.contains("/"),
                  word != word.uppercased(),
                  !personal.contains(source, category: from), !Self.builtIn.contains(source, category: from),
                  personal.contains(target, category: to) || Self.builtIn.contains(target, category: to) else { return nil }
        }
        let range = NSRange(location: offset + text.utf16.count - word.utf16.count,
                            length: word.utf16.count)
        return Correction(range: range, original: word, replacement: result, delimiter: delimiter)
    }
}

public struct Vocabulary {
    private var groups: [String: Set<String>] = [:]
    #if os(Windows)
    // The Windows bridge can supply an additional, read-only word index.
    // Personal keep/switch rules and correction decisions stay in this core.
    var indexedWords: ((String, String) -> Bool)?
    #endif
    public init(tsv: String) {
        for line in tsv.split(whereSeparator: { $0.isNewline }) {
            let fields = line.split(separator: "\t", omittingEmptySubsequences: false)
            guard fields.count == 2, ["en","ru","keep","switch"].contains(fields[0]),
                  !fields[1].isEmpty, !fields[1].contains(where: { $0.isWhitespace }) else { continue }
            groups[String(fields[0]), default: []].insert(fields[1].lowercased())
        }
    }
    public func contains(_ word: String, category: String) -> Bool {
        #if os(Windows)
        if indexedWords?(word, category) == true { return true }
        #endif
        return groups[category]?.contains(word) == true
    }
}
