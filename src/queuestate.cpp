#include "queuestate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <climits>
#include <random>

QByteArray serializeQueue(const QueueState &state)
{
    QJsonArray items;
    for (const TrackRef &ref : state.items) {
        items.append(QJsonObject{{QStringLiteral("s"), ref.sourceId}, {QStringLiteral("p"), ref.path},
                                 {QStringLiteral("t"), ref.title}, {QStringLiteral("a"), ref.artist},
                                 {QStringLiteral("o"), ref.origin}});
    }
    QJsonObject root{{QStringLiteral("version"), 1}, {QStringLiteral("items"), items}, {QStringLiteral("index"), state.index},
                     {QStringLiteral("position"), double(state.positionMs)}, {QStringLiteral("shuffle"), state.shuffle},
                     {QStringLiteral("repeat"), state.repeat}};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QueueState parseQueue(const QByteArray &data)
{
    QueueState state;
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) return state;
    const QJsonObject root = doc.object();
    const QJsonArray items = root.value(QStringLiteral("items")).toArray();
    for (const QJsonValue &value : items) {
        const QJsonObject o = value.toObject();
        const QString path = o.value(QStringLiteral("p")).toString();
        if (path.isEmpty()) continue;
        state.items.append({o.value(QStringLiteral("s")).toString(), path, o.value(QStringLiteral("t")).toString(),
                            o.value(QStringLiteral("a")).toString(), qMax(0, o.value(QStringLiteral("o")).toInt())});
    }
    if (state.items.isEmpty()) return state;
    const int repeat = root.value(QStringLiteral("repeat")).toInt(0);
    state.repeat = (repeat >= 0 && repeat <= 2) ? repeat : 0;
    state.shuffle = root.value(QStringLiteral("shuffle")).toBool();
    state.index = qBound(0, root.value(QStringLiteral("index")).toInt(0), state.items.size() - 1);
    state.positionMs = qMax<qint64>(0, qint64(root.value(QStringLiteral("position")).toDouble(0)));
    return state;
}

int nextPlayableIndex(const QVector<bool> &available, int from, int step, bool wrap)
{
    const int count = available.size();
    if (count == 0 || (step != 1 && step != -1)) return -1;
    int i = from;
    for (int n = 0; n < count; ++n) {
        i += step;
        if (i < 0 || i >= count) {
            if (!wrap) return -1;
            i = (i + count) % count;
        }
        if (i == from) return -1;
        if (available.at(i)) return i;
    }
    return -1;
}

int advanceIndex(const QVector<bool> &available, int current, int step, int repeat, bool userInitiated)
{
    const int count = available.size();
    if (count == 0 || current < 0 || current >= count) return -1;
    if (repeat == 2 && !userInitiated && available.at(current)) return current;
    const int index = nextPlayableIndex(available, current, step, repeat != 0);
    if (index >= 0) return index;
    if (repeat != 0 && available.at(current)) return current; // the only playable track repeats
    return -1;
}

QVector<int> shuffleOrder(int count, int keep, quint32 seed)
{
    QVector<int> order;
    if (count <= 0) return order;
    QVector<int> rest;
    for (int i = 0; i < count; ++i) {
        if (i != keep) rest.append(i);
    }
    std::mt19937 rng(seed);
    for (int i = rest.size() - 1; i > 0; --i) {
        std::uniform_int_distribution<int> pick(0, i);
        std::swap(rest[i], rest[pick(rng)]);
    }
    if (keep >= 0 && keep < count) order.append(keep);
    order += rest;
    return order;
}

QVector<int> unshuffleOrder(const QVector<int> &originalPosition)
{
    QVector<int> order;
    for (int i = 0; i < originalPosition.size(); ++i) order.append(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const int pa = originalPosition.at(a) > 0 ? originalPosition.at(a) : INT_MAX;
        const int pb = originalPosition.at(b) > 0 ? originalPosition.at(b) : INT_MAX;
        return pa < pb;
    });
    return order;
}
