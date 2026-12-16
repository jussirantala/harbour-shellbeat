#pragma once

#include <QByteArray>
#include <QIODevice>
#include <QString>
#include <QStringList>

// Embedded cover picture of an audio file (ID3v2 APIC in mp3/aac, FLAC PICTURE block, MP4 covr); path selects
// the format by suffix. Returns the encoded image bytes or an empty array. Only the needed ranges are read.
QByteArray embeddedPicture(QIODevice &device, const QString &path);

// File names that count as folder artwork, in order of preference (matched case-insensitively).
QStringList folderCoverNames();
