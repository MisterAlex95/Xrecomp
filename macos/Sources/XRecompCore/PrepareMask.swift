import Foundation

/// What a failed Prepare's report may say about the player's files: nothing but their type (the Android app's
/// PrepareMask.java in Swift: the same patterns, in the same order, with the same test vectors). No folder and no file
/// name of the player's leaves, in a home folder, on a drive or at a network address (`<path>/<name>.iso`); the
/// launcher's own folder (`<app:xboxrecomp>/…`), the system's, and the names of our own files (default.xbe, x.py) stay.
///
/// A name with spaces has no sure end in a log line, so a path goes on until something that cannot be part of it: too
/// much is masked rather than too little. It fails closed: `log` and `message` give nil when the text cannot be read
/// or a path is still there, and the report leaves without.
public enum PrepareMask {
    /// Read of a log at most: its first CrashReport.logHead and its end, cut between lines.
    public static let readMax = 8 * CrashReport.logMax
    static let lineMax = 16 * 1024
    /// Names looked for outside paths, at most.
    static let namesMax = 64

    /// The log at url, masked; nil when there is none, it cannot be read, or a path is left. sources: the game's file.
    public static func log(_ url: URL?, sources: [String] = []) -> Data? {
        guard let raw = read(url, max: readMax), !raw.isEmpty,
              let s = checked(String(decoding: raw, as: UTF8.self), sources) else { return nil }
        return Data(s.utf8)
    }

    /// The failure's message, masked; nil when a path is left in it.
    public static func message(_ text: String, sources: [String] = []) -> String? { checked(text, sources) }

    private static func checked(_ text: String, _ sources: [String]) -> String? { safe(mask(text, sources: sources)) }

    /// s, unless it still names one of the player's places.
    public static func safe(_ s: String) -> String? { find(roots, s) == nil && find(openUri, s) == nil ? s : nil }

    /// At most max bytes of the file, cut between lines: half a path would not look like one.
    public static func read(_ url: URL?, max: Int) -> Data? {
        guard let url, let h = FileHandle(forReadingAtPath: url.path) else { return nil }
        defer { try? h.close() }
        guard let size = try? h.seekToEnd(), (try? h.seek(toOffset: 0)) != nil else { return nil }
        if size <= UInt64(max) { return try? h.readToEnd() }
        let headLen = Swift.min(CrashReport.logHead, max / 4), tailLen = max - headLen
        guard let head = try? h.read(upToCount: headLen), (try? h.seek(toOffset: size - UInt64(tailLen))) != nil,
              let tail = try? h.read(upToCount: tailLen) else { return nil }
        let first = head.lastIndex(of: 0x0A).map { Data(head[head.startIndex...$0]) } ?? Data()
        let last = tail.firstIndex(of: 0x0A).map { Data(tail[tail.index(after: $0)...]) } ?? Data()
        return first + Data("# ---- \(Int(size) - first.count - last.count) bytes cut ----\n".utf8) + last
    }

    // ---- The patterns ----------------------------------------------------------------------------------------------

    private static func re(_ p: String, _ o: NSRegularExpression.Options = []) -> NSRegularExpression {
        try! NSRegularExpression(pattern: p, options: o)
    }

    /// File types a game comes as: kept after a masked name, and what makes a bare name one of the player's.
    private static let gameExt = "iso|xiso|xbe|xex|cue|bin|img|chd|gcm|rvz|wia|ciso|cso|gcz|dol|gba|gbc|gb"
        + "|z64|n64|v64|zip|7z|rar|pbp|ccd|mdf|m3u|nds|3ds|cia|cci|gdi|cdi|wbfs"
    private static let ext = re(#"(?i)\.("# + gameExt + #")(?![A-Za-z0-9]|_parser)"#)   // not « tools.xbe_parser »
    private static let ours: Set<String> = [
        "default.xbe", "default.xex", "disc.iso", "disc.gcm", "rom.z64", "rom.gba", "game.dol", "source.xex",
        "python-stdlib.zip", "sysroot.zip", "toolkit.zip", "prepare.log", "launcher-prepare.log",
    ]
    private static let code = re(#"^[A-Za-z0-9_.+-]+\.(?:py|c|h|cc|cpp|m|mm|swift|o|a|so|dylib)$"#)
    private static let appDir = re(#"/data/(?:user/\d+|data)/(fr\.adserver\.xrecomp[A-Za-z0-9_.]*)/"#)
    private static let macAppDir = re(#"(?:/Users/[^/\n]+|~)/Library/Application Support/xboxrecomp/"#)
    private static let root = "/(?:storage|sdcard|mnt|media|Users|home|Volumes|data/media)/"
    private static let roots = re(root)
    private static let openUri = re("(?:content|file|smb|ftps?|sftp|nfs|davs?)://(?!<)")
    private static let start = re(
        #"(?<![A-Za-z0-9])([A-Za-z][A-Za-z0-9+.-]{1,15}://)[^/\s"'<>]*"#
            + "|" + root
            + #"|(?<![^\s=:@('",\[])~?/(?=[^\s/*])"#
            + #"|(?<![A-Za-z0-9])[A-Za-z]:[\\/]+(?i:users)[\\/]"#)
    private static let system = re(
        #"^/(?:data/app|usr|system|system_ext|apex|vendor|product|odm|proc|sys|dev|bin|sbin|lib|lib64|etc|opt"#
            + #"|Applications/XRecomp\.app|Applications/Xcode[^/ ]*\.app|Library/Developer)/[^\s"']*"#)
    private static let end = #"\t|: |:$|:(?=\d+(?:[:,\s]|$))| -> (?=[</])| copied to (?=[</])"#
        + #"| --[a-z][a-z-]+(?=[ =]|$)| -m tools\.| <app:"#
    private static let endPlain = re(end)
    private static let endSingle = re(end + #"|'(?=[\s,):;\]]|$)"#)
    private static let endDouble = re(end + #"|"(?=[\s,):;\]]|$)"#)
    private static let separator = re(#"[/\\]|%(?i:2F|3A|5C)"#)
    private static let bareName = re(
        #"(?<=^|[:=("',\[] ?|\.(?i:(?:"# + gameExt + #")) )([^\t"<>|:]{0,300}?)\.(?i:("# + gameExt + #"))(?![A-Za-z0-9]|_parser)"#)

    /// tools.prepare's own lines: what is before the message holds no name.
    private static let protocolLine = re("^XBA_(?:PROGRESS|RESULT) .*? ?msg=")

    // ---- Masking ---------------------------------------------------------------------------------------------------

    /// text with the player's folders and file names masked, then CrashReport.scrub's addresses and links.
    public static func mask(_ text: String, sources: [String] = []) -> String {
        if text.isEmpty { return "" }
        var names: [String] = []
        for s in sources { addNames(&names, s) }
        // By scalars: « \r\n » is one Character.
        var lines = text.unicodeScalars.split(separator: "\n", omittingEmptySubsequences: false).map { String($0) }
        for i in lines.indices {
            let u = lines[i].utf16
            if u.count > lineMax { lines[i] = String(decoding: u.prefix(lineMax), as: UTF16.self) + " (line cut)" }
            lines[i] = paths(lines[i], &names)
        }
        let known = names.sorted { $0.utf16.count > $1.utf16.count }.map {   // « Halo 2 » before « Halo »
            re(#"(?<![\p{L}\p{N}])"# + NSRegularExpression.escapedPattern(for: $0) + #"(?![\p{L}\p{N}])"#,
               [.caseInsensitive])
        }
        for i in lines.indices {
            for k in known { lines[i] = replace(k, lines[i], "<name>") }
            lines[i] = bare(lines[i])
        }
        return CrashReport.scrub(lines.joined(separator: "\n"))
    }

    private static func all(_ s: String) -> NSRange { NSRange(location: 0, length: (s as NSString).length) }

    private static func find(_ r: NSRegularExpression, _ s: String, from: Int = 0) -> NSTextCheckingResult? {
        let n = (s as NSString).length
        // Transparent bounds: what is before from still counts for a look-behind; the anchors are the line's.
        return r.firstMatch(in: s, options: [.withTransparentBounds, .withoutAnchoringBounds],
                            range: NSRange(location: from, length: n - from))
    }

    private static func replace(_ r: NSRegularExpression, _ s: String, _ template: String) -> String {
        r.stringByReplacingMatches(in: s, range: all(s), withTemplate: template)
    }

    private static func paths(_ line: String, _ names: inout [String]) -> String {
        let l = replace(macAppDir, replace(appDir, line, "<app:$1>/"), "<app:xboxrecomp>/")
        let ns = l as NSString
        var out = "", at = 0
        while at < ns.length, let m = find(start, l, from: at) {
            out += ns.substring(with: NSRange(location: at, length: m.range.location - at))
            let scheme = m.range(at: 1)
            if scheme.location == NSNotFound {
                let rest = ns.substring(from: m.range.location)
                if let s = find(system, rest) {
                    let kept = (rest as NSString).substring(with: s.range)
                    if find(roots, kept) == nil {
                        out += kept
                        at = m.range.location + s.range.length
                        continue
                    }
                }
            }
            let before = m.range.location > 0 ? ns.substring(with: NSRange(location: m.range.location - 1, length: 1)) : " "
            let stop = find(before == "'" ? endSingle : before == "\"" ? endDouble : endPlain, l,
                            from: m.range.location + m.range.length)?.range.location ?? ns.length
            let path = ns.substring(with: NSRange(location: m.range.location, length: stop - m.range.location))
            addNames(&names, path)
            if scheme.location != NSNotFound { out += ns.substring(with: scheme) }
            out += "<path>" + kept(path)
            at = stop
        }
        return out + ns.substring(from: at)
    }

    private static func lastPart(_ path: String) -> String {
        let ns = path as NSString
        let m = separator.matches(in: path, range: all(path)).last
        return ns.substring(from: m.map { $0.range.location + $0.range.length } ?? 0)
            .trimmingCharacters(in: .whitespaces)
    }

    private static func kept(_ path: String) -> String {
        let last = lastPart(path)
        if ours.contains(last) || find(code, last) != nil { return "/" + last }
        guard let m = ext.matches(in: last, range: all(last)).last else { return "" }
        return "/<name>." + (last as NSString).substring(with: m.range(at: 1)).lowercased()
    }

    private static func addNames(_ names: inout [String], _ source: String) {
        if [appDir, macAppDir].contains(where: { find($0, source)?.range.location == 0 }) { return }
        let last = lastPart(source)
        guard let m = ext.matches(in: last, range: all(last)).last, !ours.contains(last.lowercased()) else { return }
        let stem = (last as NSString).substring(to: m.range.location).trimmingCharacters(in: .whitespaces)
        for n in [stem, stem.removingPercentEncoding ?? stem] where n.utf16.count >= 3 {
            for form in [n.precomposedStringWithCanonicalMapping, n.decomposedStringWithCanonicalMapping] {
                // By code units: Swift's == takes the two forms for one.
                if names.count < namesMax, !names.contains(where: { $0.utf16.elementsEqual(form.utf16) }) {
                    names.append(form)
                }
            }
        }
    }

    private static func bare(_ l: String) -> String {
        let ns = l as NSString
        if let p = find(protocolLine, l) {
            return ns.substring(with: p.range) + bare(ns.substring(from: p.range.length))
        }
        var out = "", at = 0
        for m in bareName.matches(in: l, range: all(l)) {
            out += ns.substring(with: NSRange(location: at, length: m.range.location - at))
            at = m.range.location + m.range.length
            let whole = ns.substring(with: m.range)
            let last = String(whole[(whole.lastIndex { $0 == " " || $0 == "/" }.map { whole.index(after: $0) }
                ?? whole.startIndex)...])
            let lead = whole.hasPrefix(" ") ? " " : ""
            if !ours.contains(last) {
                out += lead + "<name>." + ns.substring(with: m.range(at: 2)).lowercased()
            } else if find(separator, whole) != nil {
                out += lead + "<path>/" + last
            } else {
                out += lead + whole.trimmingCharacters(in: .whitespaces)
            }
        }
        return out + ns.substring(from: at)
    }
}
