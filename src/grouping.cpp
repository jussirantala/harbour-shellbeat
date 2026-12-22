#include "grouping.h"

#include "localmusic.h"

#include <QRegularExpression>

#include <QSet>

#include <algorithm>

namespace Grouping {
namespace {
bool isInvisible(QChar ch)
{
    // Zero-width characters, joiners, direction marks, soft hyphen, BOM: everything of the "Other, format" category.
    return ch.category() == QChar::Other_Format;
}

QString withoutInvisible(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (QChar ch : text) {
        if (!isInvisible(ch)) result.append(ch);
    }
    return result;
}

QChar plainPunctuation(QChar ch)
{
    switch (ch.unicode()) {
    case 0x2018: case 0x2019: case 0x201A: case 0x201B: case 0x2032: case 0x02BC: case 0x00B4: case 0x0060:
        return QLatin1Char('\'');
    case 0x201C: case 0x201D: case 0x201E: case 0x201F: case 0x2033:
        return QLatin1Char('"');
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212:
        return QLatin1Char('-');
    default:
        return ch;
    }
}

QString plainPunctuation(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (QChar ch : text) {
        if (ch.unicode() == 0x2026) result.append(QLatin1String("..."));
        else result.append(plainPunctuation(ch));
    }
    return result;
}
}

QString tidy(const QString &text)
{
    return withoutInvisible(text).simplified();
}

namespace {
// The combining diacritical blocks. Marks of other scripts (kana voicing marks, Indic vowel signs, Hebrew and Arabic points)
// change the letter and are kept.
bool isDiacriticMark(ushort ch)
{
    return (ch >= 0x0300 && ch <= 0x036F) || (ch >= 0x1AB0 && ch <= 0x1AFF) || (ch >= 0x1DC0 && ch <= 0x1DFF)
           || (ch >= 0x20D0 && ch <= 0x20FF) || (ch >= 0xFE20 && ch <= 0xFE2F);
}

bool isCyrillic(ushort ch) { return ch >= 0x0400 && ch <= 0x052F; }

// Drops the accents of Latin and Greek letters from NFKD text. Cyrillic keeps its marks: Й and И, Ё and Е are different letters.
QString withoutAccents(const QString &decomposed)
{
    QString result;
    result.reserve(decomposed.size());
    ushort base = 0;
    for (QChar ch : decomposed) {
        if (isDiacriticMark(ch.unicode()) && !isCyrillic(base)) continue;
        if (!isDiacriticMark(ch.unicode())) base = ch.unicode();
        result.append(ch);
    }
    return result;
}

// Letters without a decomposition that are spelled with plain letters elsewhere (lowercase: the text is case folded).
QString plainLetters(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (QChar ch : text) {
        switch (ch.unicode()) {
        case 0x00F8: result.append(QLatin1Char('o')); break;                 // ø
        case 0x00E6: result.append(QLatin1String("ae")); break;              // æ
        case 0x0153: result.append(QLatin1String("oe")); break;              // œ
        case 0x00DF: result.append(QLatin1String("ss")); break;              // ß
        case 0x0142: result.append(QLatin1Char('l')); break;                 // ł
        case 0x0111: result.append(QLatin1Char('d')); break;                 // đ
        case 0x00FE: result.append(QLatin1String("th")); break;              // þ
        default: result.append(ch);
        }
    }
    return result;
}

// A word "and" with spaces on both sides is the same as " & " ("Simon & Garfunkel", "Simon and Garfunkel"). "and" inside a
// word, at either end of the text, and "+", "n'" or "ja" are left alone.
QString ampersandForAnd(const QString &folded)
{
    if (!folded.contains(QLatin1String(" and "))) return folded;
    QStringList words = folded.split(QLatin1Char(' '));
    for (int i = 1; i + 1 < words.size(); ++i) {
        if (words.at(i) == QLatin1String("and")) words[i] = QStringLiteral("&");
    }
    return words.join(QLatin1Char(' '));
}

// The text of a name before the "and" mapping and the stripping: invisible characters removed, quotes and dashes made plain,
// NFKD with the accents of Latin and Greek letters dropped, whitespace collapsed, case folded.
QString foldedText(const QString &text)
{
    QString result = plainPunctuation(withoutInvisible(text)).normalized(QString::NormalizationForm_KD);
    result = withoutAccents(result).normalized(QString::NormalizationForm_C); // NFC puts Hangul and kana back together
    return plainLetters(withoutInvisible(result).simplified().toCaseFolded());
}

// Letters and numbers of any script stay, and so do their combining marks (Devanagari vowel signs, Hebrew and Arabic points
// change the letter). Spaces, punctuation and symbols are dropped.
bool belongsToKey(uint ucs4)
{
    switch (QChar::category(ucs4)) {
    case QChar::Letter_Uppercase: case QChar::Letter_Lowercase: case QChar::Letter_Titlecase: case QChar::Letter_Modifier:
    case QChar::Letter_Other: case QChar::Number_DecimalDigit: case QChar::Number_Letter: case QChar::Number_Other:
    case QChar::Mark_NonSpacing: case QChar::Mark_SpacingCombining: case QChar::Mark_Enclosing:
        return true;
    default:
        return false;
    }
}

// Only the letters and numbers of the text. A text with none ("!!!", "÷") keeps its characters, so that such names do not all
// become one empty key.
QString lettersAndNumbers(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            if (belongsToKey(QChar::surrogateToUcs4(ch, text.at(i + 1)))) result.append(ch).append(text.at(i + 1));
            ++i;
        } else if (belongsToKey(ch.unicode())) {
            result.append(ch);
        }
    }
    return result.isEmpty() ? text : result;
}
}

QString key(const QString &text)
{
    return lettersAndNumbers(ampersandForAnd(foldedText(text)));
}

QString searchText(const QString &text)
{
    const QString mapped = ampersandForAnd(foldedText(text));
    const QString plain = lettersAndNumbers(mapped);
    if (!mapped.contains(QLatin1String(" & "))) return plain;
    QString spelled = mapped;
    return plain + QLatin1Char('\n') + lettersAndNumbers(spelled.replace(QLatin1String(" & "), QLatin1String(" and ")));
}

QStringList musicBrainzIds(const QString &text)
{
    static const QRegularExpression uuid(QStringLiteral("(?<![0-9a-fA-F-])[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}(?![0-9a-fA-F-])"));
    QStringList ids;
    for (auto it = uuid.globalMatch(text); it.hasNext();) {
        const QString id = it.next().captured().toLower();
        if (!ids.contains(id)) ids.append(id);
    }
    return ids;
}

namespace {
// Band names that contain the bare word. Keys of the text up to and including the word.
bool isBandWithFeat(const QString &baseKey)
{
    static const QSet<QString> bands{key(QStringLiteral("Little Feat"))};
    return bands.contains(baseKey);
}
}

QString bareFeatName(const QString &credit)
{
    static const QRegularExpression trailingWord(QStringLiteral(R"(\s+(?:feat|ft)\s*$)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const QRegularExpressionMatch match = trailingWord.match(credit);
    if (!match.hasMatch() || credit.left(match.capturedStart()).trimmed().isEmpty()) return QString();
    return key(credit.left(match.capturedEnd()));
}

FeaturedCredit splitFeatured(const QString &credit, const QSet<QString> &wholeBareNames)
{
    static const QRegularExpression featured(
        QStringLiteral(R"((?:\s*[(\[]\s*(?:featuring|feat|ft)\b(?:\.\s*|\s+)(.+?)\s*[)\]]\s*$)|(?:\s+(?:featuring\b(?:\.\s*|\s+)|(?:feat|ft)\.\s*)(.+)$))"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    // "feat" or "ft" as a whole word without a dot, with a name after it.
    static const QRegularExpression bareWord(QStringLiteral(R"(\s+(?:feat|ft)(?=\s+\S))"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const QRegularExpressionMatch match = featured.match(credit);
    // The leftmost split wins, but a bare word is passed over when the text up to and including it is a whole name.
    for (auto it = bareWord.globalMatch(credit); it.hasNext();) {
        const QRegularExpressionMatch word = it.next();
        if (match.hasMatch() && word.capturedStart() >= match.capturedStart()) break;
        const QString main = credit.left(word.capturedStart()).trimmed();
        const QString guest = credit.mid(word.capturedEnd()).trimmed();
        if (main.isEmpty() || guest.isEmpty()) continue;
        const QString base = key(credit.left(word.capturedEnd()));
        if (isBandWithFeat(base) || wholeBareNames.contains(base)) continue;
        return {main, guest};
    }
    if (!match.hasMatch()) return {credit, QString()};
    const QString main = credit.left(match.capturedStart()).trimmed();
    const QString guest = (match.captured(1).isEmpty() ? match.captured(2) : match.captured(1)).trimmed();
    if (main.isEmpty() || guest.isEmpty()) return {credit, QString()};
    return {main, guest};
}

QString withoutTopicSuffix(const QString &name)
{
    const QString plain = tidy(name);
    if (!plain.endsWith(QLatin1String(" topic"), Qt::CaseInsensitive)) return name;
    QString rest = plain.left(plain.size() - 6);
    if (rest.isEmpty()) return name;
    const QChar dash = rest.at(rest.size() - 1);
    if (dash.category() != QChar::Punctuation_Dash && dash.unicode() != 0x2212) return name;
    rest.chop(1);
    if (!rest.endsWith(QLatin1Char(' '))) return name;
    rest = rest.trimmed();
    return rest.isEmpty() ? name : rest;
}

namespace {
int upperCount(const QString &text)
{
    return std::count_if(text.begin(), text.end(), [](QChar ch) { return ch.isUpper(); });
}

int nonAsciiLetters(const QString &text)
{
    return std::count_if(text.begin(), text.end(), [](QChar ch) { return ch.isLetter() && ch.unicode() > 127; });
}

int punctuationCount(const QString &text)
{
    return std::count_if(text.begin(), text.end(), [](QChar ch) { return !ch.isLetterOrNumber() && !ch.isSpace(); });
}
}

QString chooseLabel(const QHash<QString, int> &variants)
{
    QString best;
    bool first = true;
    for (auto it = variants.cbegin(); it != variants.cend(); ++it) {
        const QString &text = it.key();
        bool better = first;
        if (!first) {
            const int u = upperCount(text), bu = upperCount(best);
            const int n = it.value(), bn = variants.value(best);
            const int p = punctuationCount(text), bp = punctuationCount(best);
            const int a = nonAsciiLetters(text), ba = nonAsciiLetters(best);
            if (u != bu) better = u > bu;
            else if (n != bn) better = n > bn;
            else if (p != bp) better = p > bp;
            else if (a != ba) better = a > ba;
            else better = text < best;
        }
        if (better) { best = text; first = false; }
    }
    return best;
}

}

QString ArtistGroups::label(const QString &id) const
{
    return m_groups.value(id).label;
}

QString ArtistGroups::resolve(const QString &idOrName) const
{
    if (m_groups.contains(idOrName)) return idOrName;
    const QString byName = m_byName.value(Grouping::key(idOrName));
    if (!byName.isEmpty()) return byName;
    // A credit with a featured part ("X feat. Y") is the artist X, and "X - Topic" is X.
    return m_byName.value(Grouping::key(Grouping::withoutTopicSuffix(Grouping::splitFeatured(idOrName, m_bareFeatNames).main)));
}

namespace {
// The MusicBrainz id that stands for a whole credit, or empty. A credit with several ids ("A & B" as two artists) is not
// one artist, and neither is a credit whose ids may belong to its featured part, so those are grouped by name.
QString singleId(const QStringList &ids, bool hasFeatured)
{
    if (ids.size() == 1 || (hasFeatured && ids.size() == 2)) return ids.first();
    return QString();
}
}

void ArtistGroups::build(const LocalScan &scan)
{
    m_groups.clear();
    m_listed.clear();
    m_byName.clear();
    const int count = scan.tracks.size();
    m_performers = QVector<QStringList>(count);
    m_credit = QVector<QString>(count);

    // Credits that end in a bare "feat" ("Little Feat") come first: "Little Feat & Friends" must not be split when the library
    // has such an artist. One pass over the credits collects them, the next pass splits.
    m_bareFeatNames.clear();
    const auto collectBare = [this](const QString &credit) {
        const QString name = Grouping::bareFeatName(credit);
        if (!name.isEmpty()) m_bareFeatNames.insert(name);
    };
    for (int row = 0; row < count; ++row) {
        const LocalTrack &track = scan.tracks.at(row);
        collectBare(track.artist);
        collectBare(track.albumArtist);
        for (const QString &value : track.artistValues) collectBare(value);
        for (const QString &value : track.albumArtistValues) collectBare(value);
    }

    // Every credit is a name, with the MusicBrainz id the tags give it (if any).
    struct Credit { QString name; QString id; };
    const auto mainArtist = [this](const QString &credit) {
        return Grouping::withoutTopicSuffix(Grouping::splitFeatured(credit, m_bareFeatNames).main);
    };
    QVector<QVector<Credit>> performers(count);
    QVector<Credit> credits(count);
    QHash<QString, QSet<QString>> idsOfName; // name key -> ids that tracks with this name carry
    for (int row = 0; row < count; ++row) {
        const LocalTrack &track = scan.tracks.at(row);
        if (track.artistValues.size() > 1) {
            // Several names: each is a performer, with the id at the same place when the tag has one id for every name.
            const bool paired = track.artistMbids.size() == track.artistValues.size();
            for (int i = 0; i < track.artistValues.size(); ++i)
                performers[row].append({mainArtist(track.artistValues.at(i)), paired ? track.artistMbids.at(i) : QString()});
        } else {
            const Grouping::FeaturedCredit artist = Grouping::splitFeatured(track.artist, m_bareFeatNames);
            performers[row].append({Grouping::withoutTopicSuffix(artist.main), singleId(track.artistMbids, !artist.featured.isEmpty())});
        }
        if (track.albumArtist.isEmpty()) {
            credits[row] = performers.at(row).first(); // the first performer
        } else if (track.albumArtistValues.size() > 1) {
            const bool paired = track.albumArtistMbids.size() == track.albumArtistValues.size();
            credits[row] = {mainArtist(track.albumArtistValues.first()), paired ? track.albumArtistMbids.first() : QString()};
        } else {
            const Grouping::FeaturedCredit albumArtist = Grouping::splitFeatured(track.albumArtist, m_bareFeatNames);
            credits[row] = {Grouping::withoutTopicSuffix(albumArtist.main), singleId(track.albumArtistMbids, !albumArtist.featured.isEmpty())};
        }
        for (const Credit &credit : performers.at(row))
            if (!credit.id.isEmpty()) idsOfName[Grouping::key(credit.name)].insert(credit.id);
        if (!credits.at(row).id.isEmpty()) idsOfName[Grouping::key(credits.at(row).name)].insert(credits.at(row).id);
    }

    // A credit with an id is the artist with that id. One without an id joins the artist of its name when the library knows
    // exactly one id for that name; otherwise (no id, or two artists of the same name) it is grouped by name alone.
    const auto groupOf = [&](const Credit &credit) {
        const QString nameKey = Grouping::key(credit.name);
        if (!credit.id.isEmpty()) return QStringLiteral("mb:") + credit.id;
        const QSet<QString> ids = nameKey.isEmpty() ? QSet<QString>() : idsOfName.value(nameKey);
        return ids.size() == 1 ? QStringLiteral("mb:") + *ids.cbegin() : QStringLiteral("n:") + nameKey;
    };
    QSet<QString> listed;
    for (int row = 0; row < count; ++row) {
        QSet<QString> seen;
        QStringList ids;
        for (const Credit &performer : performers.at(row)) {
            const QString group = groupOf(performer);
            if (seen.contains(group)) continue; // the same artist twice in one tag
            seen.insert(group);
            ids.append(group);
            ++m_groups[group].variants[Grouping::tidy(performer.name)];
            listed.insert(group);
            const QString nameKey = Grouping::key(performer.name);
            if (!m_byName.contains(nameKey) || group < m_byName.value(nameKey)) m_byName.insert(nameKey, group);
        }
        m_performers[row] = ids;
        const QString credit = groupOf(credits.at(row));
        m_credit[row] = credit;
        // The credit's own spelling counts for its group, unless it is the performer's spelling already counted above.
        if (!(seen.contains(credit) && Grouping::tidy(credits.at(row).name) == Grouping::tidy(performers.at(row).first().name)))
            ++m_groups[credit].variants[Grouping::tidy(credits.at(row).name)];
    }
    for (auto it = m_groups.begin(); it != m_groups.end(); ++it) it->label = Grouping::chooseLabel(it->variants);
    for (const QString &id : listed) m_listed.append(id);
    std::sort(m_listed.begin(), m_listed.end(), [this](const QString &a, const QString &b) {
        const QString &x = m_groups.value(a).label, &y = m_groups.value(b).label;
        return x != y ? nameLess(x, y) : a < b;
    });
}
