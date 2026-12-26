import Foundation

/// The Intel Macs, as they are asked for in a report: which Mac, which size, which screen, which year. Without those that have a T2 chip (2018 to 2020,
/// and the iMac Pro): TenLives doesn't start on them, so they aren't offered.
/// The names are Apple's (Early, Mid, Late); from 2009 on checked against Apple's own "Identify your … model" pages (Dec 26 2026).
enum MacList {
    struct Model: Hashable { let kind, size, screen, year, id: String }

    /// for a report about the TenLives app itself, and for a Mac that isn't in the list
    static let app = "None, it’s about the TenLives app", other = "Another Mac"

    static let all: [Model] = {
        var out: [Model] = [], kind = "", size = "", screen = ""
        for l in table.split(separator: "\n") {
            let p = l.split(separator: "|", omittingEmptySubsequences: false).map { $0.trimmingCharacters(in: .whitespaces) }
            if p.count == 3 { (kind, size, screen) = (p[0], p[1], p[2]) }
            else if p.count == 2 { out.append(Model(kind: kind, size: size, screen: screen, year: p[0], id: p[1])) }
        }
        return out
    }()

    static let kinds = unique(all.map(\.kind))
    static func sizes(_ kind: String) -> [String] { unique(all.filter { $0.kind == kind }.map(\.size)).filter { !$0.isEmpty } }
    static func screens(_ kind: String, _ size: String) -> [String] { unique(all.filter { $0.kind == kind && $0.size == size }.map(\.screen)).filter { !$0.isEmpty } }
    static func models(_ kind: String, _ size: String, _ screen: String) -> [Model] { all.filter { $0.kind == kind && $0.size == size && $0.screen == screen } }

    private static func unique(_ a: [String]) -> [String] { var seen = Set<String>(); return a.filter { seen.insert($0).inserted } }

    // kind | size | screen (only where there were two), then its years: name | model identifier
    private static let table = """
    iMac | 17-inch |
    Late 2006 | iMac5,1 or iMac5,2
    Mid 2006 | iMac4,2
    Early 2006 | iMac4,1
    iMac | 20-inch |
    Mid 2009 | iMac9,1
    Early 2009 | iMac9,1
    Early 2008 | iMac8,1
    Mid 2007 | iMac7,1
    Late 2006 | iMac5,1
    Early 2006 | iMac4,1
    iMac | 21.5-inch | Standard
    2017 | iMac18,1
    Late 2015 | iMac16,1
    Mid 2014 | iMac14,4
    Late 2013 | iMac14,1 or iMac14,3
    Early 2013 | iMac13,3
    Late 2012 | iMac13,1
    Late 2011 | iMac12,1
    Mid 2011 | iMac12,1
    Mid 2010 | iMac11,2
    Late 2009 | iMac10,1
    iMac | 21.5-inch | Retina 4K
    2019 | iMac19,2
    2017 | iMac18,2
    Late 2015 | iMac16,2
    iMac | 24-inch |
    Early 2009 | iMac9,1
    Early 2008 | iMac8,1
    Mid 2007 | iMac7,1
    Late 2006 | iMac6,1
    iMac | 27-inch | Standard
    Late 2013 | iMac14,2
    Late 2012 | iMac13,2
    Mid 2011 | iMac12,2
    Mid 2010 | iMac11,3
    Late 2009 | iMac10,1 or iMac11,1
    iMac | 27-inch | Retina 5K
    2019 | iMac19,1
    2017 | iMac18,3
    Late 2015 | iMac17,1
    Mid 2015 | iMac15,1
    Late 2014 | iMac15,1
    MacBook | 12-inch |
    2017 | MacBook10,1
    Early 2016 | MacBook9,1
    Early 2015 | MacBook8,1
    MacBook | 13-inch |
    Mid 2010 | MacBook7,1
    Late 2009 | MacBook6,1
    Mid 2009 | MacBook5,2
    Early 2009 | MacBook5,2
    Late 2008, aluminum | MacBook5,1
    Late 2008, white | MacBook4,1
    Early 2008 | MacBook4,1
    Late 2007 | MacBook3,1
    Mid 2007 | MacBook2,1
    Late 2006 | MacBook2,1
    Mid 2006 | MacBook1,1
    MacBook Air | 11-inch |
    Early 2015 | MacBookAir7,1
    Early 2014 | MacBookAir6,1
    Mid 2013 | MacBookAir6,1
    Mid 2012 | MacBookAir5,1
    Mid 2011 | MacBookAir4,1
    Late 2010 | MacBookAir3,1
    MacBook Air | 13-inch |
    2017 | MacBookAir7,2
    Early 2015 | MacBookAir7,2
    Early 2014 | MacBookAir6,2
    Mid 2013 | MacBookAir6,2
    Mid 2012 | MacBookAir5,2
    Mid 2011 | MacBookAir4,2
    Late 2010 | MacBookAir3,2
    Mid 2009 | MacBookAir2,1
    Late 2008 | MacBookAir2,1
    Early 2008 | MacBookAir1,1
    MacBook Pro | 13-inch | Standard
    Mid 2012 | MacBookPro9,2
    Late 2011 | MacBookPro8,1
    Early 2011 | MacBookPro8,1
    Mid 2010 | MacBookPro7,1
    Mid 2009 | MacBookPro5,5
    MacBook Pro | 13-inch | Retina
    2017, two Thunderbolt ports | MacBookPro14,1
    2017, four Thunderbolt ports | MacBookPro14,2
    2016, two Thunderbolt ports | MacBookPro13,1
    2016, four Thunderbolt ports | MacBookPro13,2
    Early 2015 | MacBookPro12,1
    Mid 2014 | MacBookPro11,1
    Late 2013 | MacBookPro11,1
    Early 2013 | MacBookPro10,2
    Late 2012 | MacBookPro10,2
    MacBook Pro | 15-inch | Standard
    Mid 2012 | MacBookPro9,1
    Late 2011 | MacBookPro8,2
    Early 2011 | MacBookPro8,2
    Mid 2010 | MacBookPro6,2
    Mid 2009 | MacBookPro5,3 or MacBookPro5,4
    Late 2008 | MacBookPro5,1
    Early 2008 | MacBookPro4,1
    Late 2007 | MacBookPro3,1
    Mid 2007 | MacBookPro3,1
    Late 2006 | MacBookPro2,2
    Early 2006 | MacBookPro1,1
    MacBook Pro | 15-inch | Retina
    2017 | MacBookPro14,3
    2016 | MacBookPro13,3
    Mid 2015 | MacBookPro11,4 or MacBookPro11,5
    Mid 2014 | MacBookPro11,2 or MacBookPro11,3
    Late 2013 | MacBookPro11,2 or MacBookPro11,3
    Early 2013 | MacBookPro10,1
    Mid 2012 | MacBookPro10,1
    MacBook Pro | 17-inch |
    Late 2011 | MacBookPro8,3
    Early 2011 | MacBookPro8,3
    Mid 2010 | MacBookPro6,1
    Mid 2009 | MacBookPro5,2
    Early 2009 | MacBookPro5,2
    Late 2008 | MacBookPro4,1
    Early 2008 | MacBookPro4,1
    Late 2007 | MacBookPro3,1
    Mid 2007 | MacBookPro3,1
    Late 2006 | MacBookPro2,1
    Mid 2006 | MacBookPro1,2
    Mac mini | |
    Late 2014 | Macmini7,1
    Late 2012 | Macmini6,1 or Macmini6,2
    Mid 2011 | Macmini5,1, Macmini5,2 or Macmini5,3
    Mid 2010 | Macmini4,1
    Late 2009 | Macmini3,1
    Early 2009 | Macmini3,1
    Mid 2007 | Macmini2,1
    Late 2006 | Macmini1,1
    Early 2006 | Macmini1,1
    Mac Pro | |
    Late 2013 | MacPro6,1
    Mid 2012 | MacPro5,1
    Mid 2010 | MacPro5,1
    Early 2009 | MacPro4,1
    Early 2008 | MacPro3,1
    2007, eight cores | MacPro2,1
    Mid 2006 | MacPro1,1
    Xserve | |
    Early 2009 | Xserve3,1
    Early 2008 | Xserve2,1
    Late 2006 | Xserve1,1
    """
}

/// What was picked so far. Every answer opens the next question; a question with one possible answer answers itself.
struct MacChoice: Equatable {
    var kind: String? { didSet { if kind != oldValue { size = nil; screen = nil; year = nil; settle() } } }
    var size: String? { didSet { if size != oldValue { screen = nil; year = nil; settle() } } }
    var screen: String? { didSet { if screen != oldValue { year = nil; settle() } } }
    var year: String?
    var typed = ""                  // another Mac

    var isApp: Bool { kind == MacList.app }
    var isOther: Bool { kind == MacList.other }
    var sizes: [String] { kind.map(MacList.sizes) ?? [] }
    var screens: [String] { sizes.isEmpty || size != nil ? MacList.screens(kind ?? "", size ?? "") : [] }
    var models: [MacList.Model] { (sizes.isEmpty || size != nil) && (screens.isEmpty || screen != nil) ? MacList.models(kind ?? "", size ?? "", screen ?? "") : [] }
    var model: MacList.Model? { models.first { $0.year == year } }

    private mutating func settle() {
        if size == nil, sizes.count == 1 { size = sizes[0] }
        else if screen == nil, screens.count == 1 { screen = screens[0] }
        else if year == nil, models.count == 1 { year = models[0].year }
    }

    /// as Apple writes it: MacBook Pro (Retina, 13-inch, Early 2015). nil until everything is answered.
    var name: String? {
        if isApp { return "TenLives app" }
        if isOther { let t = typed.trimmingCharacters(in: .whitespaces); return t.isEmpty ? nil : t }
        guard let m = model else { return nil }
        return "\(m.kind) (" + [m.screen == "Standard" ? "" : m.screen, m.size, m.year].filter { !$0.isEmpty }.joined(separator: ", ") + ")"
    }
}
