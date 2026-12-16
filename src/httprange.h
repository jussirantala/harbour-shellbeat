#pragma once

#include <QByteArray>
#include <QString>

// Result of interpreting a Range header for a resource of a known size.
struct ByteRange {
    enum Kind { Whole, Partial, Unsatisfiable, Invalid };
    Kind kind = Whole;
    qint64 start = 0;
    qint64 end = 0; // inclusive
    qint64 length() const { return end - start + 1; }
};

// Supports a single "bytes=a-b", "bytes=a-" or "bytes=-n" range. A missing header means the whole resource;
// multiple ranges and other units are Invalid and answered with the whole resource by the caller.
ByteRange parseRangeHeader(const QByteArray &headerValue, qint64 resourceSize);

// Extracts the token and entry number from "/<token>/<number>.<ext>". Returns false for any other shape.
bool parseStreamPath(const QByteArray &path, QByteArray *token, int *entry);

// Constant-time comparison for tokens of equal length.
bool tokensEqual(const QByteArray &a, const QByteArray &b);
