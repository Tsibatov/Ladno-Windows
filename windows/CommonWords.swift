// An immutable, exact UTF-8 lookup table for common.tsv. Keep one compact
// copy of the sorted rows and 4 bytes per offset. Never allocate a Swift
// String or a Set entry for every dictionary word at startup.
struct CommonWords {
    private let bytes: [UInt8]
    private let english: [UInt32]
    private let russian: [UInt32]

    init?(_ source: UnsafeBufferPointer<UInt8>) {
        guard !source.isEmpty, source.count <= 16 * 1024 * 1024 else { return nil }
        var storage = [UInt8]()
        storage.reserveCapacity(source.count)
        var en = [UInt32](), ru = [UInt32]()
        en.reserveCapacity(source.count / 56)
        ru.reserveCapacity(source.count / 24)
        var lastEn: Range<Int>?, lastRu: Range<Int>?
        var start = 0
        while start < source.count {
            var next = start
            while next < source.count && source[next] != 10 { next += 1 }
            defer { start = next + 1 }
            let end = next > start && source[next - 1] == 13 ? next - 1 : next
            if end == start || source[start] == 35 { continue }
            guard (4...51).contains(end - start), source[start + 2] == 9 else { return nil }
            let isEnglish = source[start] == 101 && source[start + 1] == 110
            guard isEnglish || (source[start] == 114 && source[start + 1] == 117) else { return nil }
            let word = source[(start + 3)..<end]
            if let last = (isEnglish ? lastEn : lastRu) {
                guard source[last].lexicographicallyPrecedes(word) else { return nil }
            }
            let span = (start + 3)..<end
            if isEnglish {
                lastEn = span
                en.append(UInt32(storage.count))
            } else {
                lastRu = span
                ru.append(UInt32(storage.count))
            }
            for byte in word {
                guard byte > 32 else { return nil }
                storage.append(byte)
            }
            storage.append(0)
        }
        guard !en.isEmpty && !ru.isEmpty else { return nil }
        bytes = storage
        english = en
        russian = ru
    }

    // Words are zero-terminated. Full equality is required even if one
    // spelling is a prefix of another.
    func contains(_ word: String, _ language: String) -> Bool {
        guard language == "en" || language == "ru" else { return false }
        let offsets = language == "en" ? english : russian
        var token = word
        return token.withUTF8 { key in
            var lo = 0, hi = offsets.count
            while lo < hi {
                let mid = lo + (hi - lo) / 2
                let base = Int(offsets[mid])
                var i = 0
                while i < key.count && bytes[base + i] != 0 && bytes[base + i] == key[i] { i += 1 }
                if i == key.count {
                    if bytes[base + i] == 0 { return true }
                    hi = mid
                } else if bytes[base + i] < key[i] {
                    lo = mid + 1
                } else {
                    hi = mid
                }
            }
            return false
        }
    }
}
