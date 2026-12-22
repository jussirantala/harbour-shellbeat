#include "grouping.h"

#include "localmusic.h"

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

QString key(const QString &text)
{
    QString result = withoutInvisible(text).normalized(QString::NormalizationForm_KC);
    result = plainPunctuation(withoutInvisible(result));
    return result.simplified().toCaseFolded();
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
    return m_groups.contains(byName) ? byName : QString();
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
        const QString performer = QStringLiteral("n:") + Grouping::key(track.artist);
        m_performers[row] = QStringList{performer};
        ++m_groups[performer].variants[Grouping::tidy(track.artist)];
        listed.insert(performer);
        const QString credit = albumCredit(track);
        const QString creditId = QStringLiteral("n:") + Grouping::key(credit);
        m_credit[row] = creditId;
        if (Grouping::tidy(credit) != Grouping::tidy(track.artist)) ++m_groups[creditId].variants[Grouping::tidy(credit)];
    }
    for (auto it = m_groups.begin(); it != m_groups.end(); ++it) it->label = Grouping::chooseLabel(it->variants);
    for (const QString &id : listed) m_listed.append(id);
    std::sort(m_listed.begin(), m_listed.end(), [this](const QString &a, const QString &b) {
        const QString &x = m_groups.value(a).label, &y = m_groups.value(b).label;
        return x != y ? nameLess(x, y) : a < b;
    });
}
