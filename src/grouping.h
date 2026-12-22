#pragma once

#include <QHash>
#include <QString>

// Keys that decide which artist, album and search texts are "the same". They only ever group and search; the tags on
// disk, in the cache and in the track rows are never changed.
namespace Grouping {

// Grouping key of a name or title: invisible characters removed, typographic quotes, dashes and ellipses made plain,
// compatibility forms decomposed (NFKD) and the accents of Latin and Greek letters dropped (a to ä, o to ö; ø, æ, œ, ß,
// ł, đ and þ become o, ae, oe, ss, l, d and th), whitespace collapsed, case folded. Empty text gives an empty key.
QString key(const QString &text);

// The text for display: invisible characters removed and whitespace collapsed, otherwise as tagged.
QString tidy(const QString &text);

// Picks the label of a group out of its spellings (spelling -> number of tracks): most uppercase letters, then more
// tracks, then more non-ASCII letters, then the lexically smallest.
QString chooseLabel(const QHash<QString, int> &variants);

}
