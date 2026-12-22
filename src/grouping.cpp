#include "grouping.h"

#include "localmusic.h"

#include <QRegularExpression>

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
}

QString key(const QString &text)
{
    QString result = plainPunctuation(withoutInvisible(text)).normalized(QString::NormalizationForm_KD);
    result = withoutAccents(result).normalized(QString::NormalizationForm_C); // NFC puts Hangul and kana back together
    return ampersandForAnd(plainLetters(withoutInvisible(result).simplified().toCaseFolded()));
}

QString searchText(const QString &text)
{
    const QString plain = key(text);
    if (!plain.contains(QLatin1String(" & "))) return plain;
    QString spelled = plain;
    return plain + QLatin1Char('\n') + spelled.replace(QLatin1String(" & "), QLatin1String(" and "));
}

FeaturedCredit splitFeatured(const QString &credit)
{
    static const QRegularExpression featured(
        QStringLiteral(R"((?:\s*[(\[]\s*(?:featuring|feat|ft)\b(?:\.\s*|\s+)(.+?)\s*[)\]]\s*$)|(?:\s+(?:featuring|feat|ft)\b(?:\.\s*|\s+)(.+)$))"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    const QRegularExpressionMatch match = featured.match(credit);
    if (!match.hasMatch()) return {credit, QString()};
    const QString main = credit.left(match.capturedStart()).trimmed();
    const QString guest = (match.captured(1).isEmpty() ? match.captured(2) : match.captured(1)).trimmed();
    if (main.isEmpty() || guest.isEmpty()) return {credit, QString()};
    return {main, guest};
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
            const int a = nonAsciiLetters(text), ba = nonAsciiLetters(best);
            if (u != bu) better = u > bu;
            else if (n != bn) better = n > bn;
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
    const QString byName = QStringLiteral("n:") + Grouping::key(idOrName);
    if (m_groups.contains(byName)) return byName;
    // A credit with a featured part ("X feat. Y") is the artist X.
    const QString byMain = QStringLiteral("n:") + Grouping::key(Grouping::splitFeatured(idOrName).main);
    return m_groups.contains(byMain) ? byMain : QString();
}

void ArtistGroups::build(const LocalScan &scan)
{
    m_groups.clear();
    m_listed.clear();
    const int count = scan.tracks.size();
    m_performers = QVector<QStringList>(count);
    m_credit = QVector<QString>(count);
    QSet<QString> listed;
    for (int row = 0; row < count; ++row) {
        const LocalTrack &track = scan.tracks.at(row);
        // The featured part of a credit ("X feat. Y") is not part of the artist.
        const QString artist = Grouping::splitFeatured(track.artist).main;
        const QString performer = QStringLiteral("n:") + Grouping::key(artist);
        m_performers[row] = QStringList{performer};
        ++m_groups[performer].variants[Grouping::tidy(artist)];
        listed.insert(performer);
        const QString credit = Grouping::splitFeatured(albumCredit(track)).main;
        const QString creditId = QStringLiteral("n:") + Grouping::key(credit);
        m_credit[row] = creditId;
        if (Grouping::tidy(credit) != Grouping::tidy(artist)) ++m_groups[creditId].variants[Grouping::tidy(credit)];
    }
    for (auto it = m_groups.begin(); it != m_groups.end(); ++it) it->label = Grouping::chooseLabel(it->variants);
    for (const QString &id : listed) m_listed.append(id);
    std::sort(m_listed.begin(), m_listed.end(), [this](const QString &a, const QString &b) {
        const QString &x = m_groups.value(a).label, &y = m_groups.value(b).label;
        return x != y ? nameLess(x, y) : a < b;
    });
}
