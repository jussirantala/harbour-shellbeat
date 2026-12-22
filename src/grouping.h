#pragma once

#include <QHash>
#include <QString>

// Keys that decide which artist, album and search texts are "the same". They only ever group and search; the tags on
// disk, in the cache and in the track rows are never changed.
namespace Grouping {

// Grouping key of a name or title: invisible characters removed, compatibility forms (NFKC) and typographic quotes,
// dashes and ellipses made plain, whitespace collapsed, case folded. Empty text gives an empty key.
QString key(const QString &text);

// The text for display: invisible characters removed and whitespace collapsed, otherwise as tagged.
QString tidy(const QString &text);

// Picks the label of a group out of its spellings (spelling -> number of tracks): most uppercase letters, then more
// tracks, then more non-ASCII letters, then the lexically smallest.
QString chooseLabel(const QHash<QString, int> &variants);

}
