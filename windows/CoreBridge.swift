// The editor worker is the sole caller. Compile alongside the unmodified LadnoCore sources.
import WinSDK

// Keep the public UTF-16 range contract without linking Foundation/ICU on Windows.
public struct NSRange: Equatable {
    public let location: Int
    public let length: Int
}

func NSMaxRange(_ range: NSRange) -> Int { range.location + range.length }

// Resource 101 in Ladno.rc is the same words.tsv shipped by SwiftPM.
func bundledWordList() -> String {
    guard let resource = FindResourceW(nil, UnsafePointer<WCHAR>(bitPattern: 101),
                                       UnsafePointer<WCHAR>(bitPattern: 10)), // RT_RCDATA
          let handle = LoadResource(nil, resource), let data = LockResource(handle) else { return "" }
    let bytes = data.assumingMemoryBound(to: UInt8.self)
    return String(decoding: UnsafeBufferPointer(start: bytes, count: Int(SizeofResource(nil, resource))),
                  as: UTF8.self)
}
private let latin = #"`1234567890-=qwertyuiop[]\asdfghjkl;'zxcvbnm,./~!@#$%^&*()_+QWERTYUIOP{}|ASDFGHJKL:"ZXCVBNM<>?"#
private let cyrillic = #"ё1234567890-=йцукенгшщзхъ\фывапролджэячсмитьбю.Ё!"№;%:?*()_+ЙЦУКЕНГШЩЗХЪ/ФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,"#
// A manual single-line selection can contain several words. Preserve their spacing.
private let spacing: [(Character, Character)] = [(" ", " "), ("\t", "\t"), ("\u{00a0}", "\u{00a0}")]
private let fromUS = KeyboardMap(pairs: Array(zip(latin, cyrillic)) + spacing)
private let fromRU = KeyboardMap(pairs: Array(zip(cyrillic, latin)) + spacing)
private var recognizer = Recognizer()

@_cdecl("ladno_load")
public func loadVocabulary(_ bytes: UnsafePointer<UInt8>, _ size: Int32) -> Int32 {
    loadIndexedVocabulary(bytes, size, nil, 0)
}

@_cdecl("ladno_load_indexed")
public func loadIndexedVocabulary(_ bytes: UnsafePointer<UInt8>, _ size: Int32,
                                  _ common: UnsafePointer<UInt8>?, _ count: Int32) -> Int32 {
    guard size >= 0, count >= 0 else { return 0 }
    // Warm both maps and check the bundled words independently of personal exceptions.
    let base = Recognizer()
    guard latin.count == cyrillic.count,
          base.correction(prefix: "ghbdtn ", offset: 0, layout: .english, map: fromUS,
                          manual: false)?.replacement == "привет",
          base.correction(prefix: "руддщ ", offset: 0, layout: .russian, map: fromRU,
                          manual: false)?.replacement == "hello" else { return 0 }
    let text = String(decoding: UnsafeBufferPointer(start: bytes, count: Int(size)), as: UTF8.self)
    var vocabulary = Vocabulary(tsv: text)
    if let common {
        guard let index = CommonWords(UnsafeBufferPointer(start: common, count: Int(count))) else { return 0 }
        vocabulary.indexedWords = index.contains
    } else if count != 0 { return 0 }
    recognizer = Recognizer(personal: vocabulary)
    return 1
}

// Return the number of UTF-16 units to replace, including the original delimiter.
// Standard US and Russian PC keys are one-to-one. No ownership crosses the ABI.
// Return the recognizer's original token length separately. Stripping
// punctuation in the client would also strip letters such as the US "," = "б".
@_cdecl("ladno_plan")
public func propose(_ prefix: UnsafePointer<UInt16>, _ count: Int32, _ offset: UInt32,
                    _ english: Int32, _ manual: Int32, _ output: UnsafeMutablePointer<UInt16>,
                    _ capacity: Int32, _ token: UnsafeMutablePointer<Int32>) -> Int32 {
    token.pointee = 0
    guard count > 0, count <= 128 else { return 0 }
    let text = String(decoding: UnsafeBufferPointer(start: prefix, count: Int(count)), as: UTF16.self)
    let map = english != 0 ? fromUS : fromRU
    if manual == 2 {
        guard count <= 64, count <= capacity, let converted = map.convert(text),
              converted.utf16.count == count else { return 0 }
        for (i, unit) in converted.utf16.enumerated() { output[i] = unit }
        return count
    }
    guard let edit = recognizer.sentenceCorrection(prefix: text, offset: Int(offset),
                                                   layout: english != 0 ? .english : .russian,
                                                   map: map, manual: manual != 0),
          edit.caret == Int(offset) + Int(count) else { return 0 }
    let result = (edit.replacement + edit.delimiter).utf16
    guard result.count == edit.caret - edit.range.location, result.count <= capacity else { return 0 }
    if manual == 0 { token.pointee = Int32(edit.original.utf16.count) }
    for (i, unit) in result.enumerated() { output[i] = unit }
    return Int32(result.count)
}
