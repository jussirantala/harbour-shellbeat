#include "httprange.h"


ByteRange parseRangeHeader(const QByteArray &headerValue, qint64 resourceSize)
{
    ByteRange range;
    const QByteArray value = headerValue.trimmed();
    if (value.isEmpty()) return range;
    ByteRange invalid;
    invalid.kind = ByteRange::Invalid;
    if (!value.toLower().startsWith("bytes=")) return invalid;
    const QByteArray spec = value.mid(6).trimmed();
    if (spec.contains(',')) return invalid;
    const int dash = spec.indexOf('-');
    if (dash < 0) return invalid;
    const QByteArray first = spec.left(dash).trimmed();
    const QByteArray last = spec.mid(dash + 1).trimmed();
    auto number = [](const QByteArray &text, qint64 *out) {
        if (text.isEmpty() || text.size() > 18) return false;
        for (char c : text) if (c < '0' || c > '9') return false;
        *out = text.toLongLong();
        return true;
    };
    qint64 a = 0, b = 0;
    ByteRange unsatisfiable;
    unsatisfiable.kind = ByteRange::Unsatisfiable;
    if (first.isEmpty()) { // suffix range
        if (!number(last, &b)) return invalid;
        if (b == 0 || resourceSize == 0) return unsatisfiable;
        range.start = b >= resourceSize ? 0 : resourceSize - b;
        range.end = resourceSize - 1;
    } else {
        if (!number(first, &a)) return invalid;
        if (last.isEmpty()) b = qMax<qint64>(resourceSize - 1, a);
        else if (!number(last, &b)) return invalid;
        if (b < a) return invalid;
        if (a >= resourceSize) return unsatisfiable;
        range.start = a;
        range.end = qMin(b, resourceSize - 1);
    }
    range.kind = ByteRange::Partial;
    return range;
}

bool parseStreamPath(const QByteArray &path, QByteArray *token, int *entry)
{
    // "/<32 lowercase hex>/<1-9 digits>[.<1-5 alphanumerics>]". Plain checks: this runs in every connection
    // thread, and a shared QRegExp is not thread-safe.
    const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    const auto isHex = [&](char c) { return isDigit(c) || (c >= 'a' && c <= 'f'); };
    const auto isAlnum = [&](char c) { return isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (path.size() > 80 || path.size() < 1 + 32 + 1 + 1 || path.at(0) != '/' || path.at(33) != '/') return false;
    for (int i = 1; i <= 32; ++i) {
        if (!isHex(path.at(i))) return false;
    }
    int pos = 34;
    int number = 0;
    while (pos < path.size() && isDigit(path.at(pos))) {
        if (pos - 34 >= 9) return false;
        number = number * 10 + (path.at(pos) - '0');
        ++pos;
    }
    if (pos == 34) return false;
    if (pos < path.size()) {
        const int extensionLength = path.size() - pos - 1;
        if (path.at(pos) != '.' || extensionLength < 1 || extensionLength > 5) return false;
        for (int i = pos + 1; i < path.size(); ++i) {
            if (!isAlnum(path.at(i))) return false;
        }
    }
    *token = path.mid(1, 32);
    *entry = number;
    return true;
}

bool tokensEqual(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}
