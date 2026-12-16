#include "queuestate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

QByteArray serializeQueue(const QueueState &state)
{
    QJsonArray items;
    for (const TrackRef &ref : state.items) {
        items.append(QJsonObject{{QStringLiteral("s"), ref.sourceId}, {QStringLiteral("p"), ref.path},
                                 {QStringLiteral("t"), ref.title}, {QStringLiteral("a"), ref.artist}});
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
                            o.value(QStringLiteral("a")).toString()});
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
