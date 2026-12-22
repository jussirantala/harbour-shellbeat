#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

// Keys that decide which artist, album and search texts are "the same". They only ever group and search; the tags on
// disk, in the cache and in the track rows are never changed.
namespace Grouping {

// Grouping key of a name or title: invisible characters removed, typographic quotes, dashes and ellipses made plain,
// compatibility forms decomposed (NFKD) and the accents of Latin and Greek letters dropped (a to ä, o to ö; ø, æ, œ, ß,
// ł, đ and þ become o, ae, oe, ss, l, d and th), whitespace collapsed, case folded, and a standalone "and" written as "&".
// Then everything that is not a letter or a number of any script (or a combining mark that belongs to one) is dropped,
// spaces included: "AC/DC", "AC-DC", "AC DC" and "ACDC" share one key, "Guns N' Roses" and "Guns N Roses" too, and so do
// "Simon & Garfunkel" and "Simon and Garfunkel". A text without any letter or number ("!!!", "÷") keeps its characters
// instead, so such names stay apart. Empty text gives an empty key. Albums use the same key as artists.
QString key(const QString &text);

// What a search matches against: the key, and (when the text has a " & ") the key with "and" for the ampersand, so that
// "simon and" and "simon &" both find Simon & Garfunkel while a search for "and" still finds "Band".
QString searchText(const QString &text);

// The valid MusicBrainz ids (UUIDs) in the text, lowercase and without repeats, in order. The text may hold several, separated by
// anything that cannot be part of an id ("/", ";", ",", spaces, NUL). Everything else is ignored.
QStringList musicBrainzIds(const QString &text);

// An artist credit split into the main artist and the featured artists:
// "X feat. Y", "X ft. Y", "X featuring Y", "X (feat Y)" and "X [ft Y]" (any case) give main "X" and featured "Y". The words
// "feat" and "ft" without a dot split too ("X Feat Y") when a name follows them, except in band names that contain the
// word ("Little Feat", "Little Feat & Friends") and when wholeBareNames holds the key of the text up to and including the
// word ("X Feat"): a library that has an artist credited just "X Feat" does not split "X Feat Y". A trailing "feat" with
// nothing after it never splits. Credits without such a part, and credits that would leave no main artist,
// are returned whole. Nothing else is split: commas, "&", "/" and "and" belong to the name.
struct FeaturedCredit {
    QString main;
    QString featured;
};
FeaturedCredit splitFeatured(const QString &credit, const QSet<QString> &wholeBareNames = QSet<QString>());

// For a credit that ends in a bare "feat" or "ft" with a name before it ("Little Feat"): the key of the whole credit, to be
// passed in the wholeBareNames of splitFeatured. Empty for every other credit.
QString bareFeatName(const QString &credit);

// The artist name without a trailing " - Topic" (any case, any dash with spaces around it), as YouTube Music tags artists:
// "Aaliyah - Topic" is "Aaliyah". A name that is only "Topic" is returned as it is.
QString withoutTopicSuffix(const QString &name);

// The text for display: invisible characters removed and whitespace collapsed, otherwise as tagged.
QString tidy(const QString &text);

// Picks the label of a group out of its spellings (spelling -> number of tracks): most uppercase letters, then more
// tracks, then more punctuation, then more non-ASCII letters, then the lexically smallest.
QString chooseLabel(const QHash<QString, int> &variants);

}
