#include <QAbstractItemModel>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QScopedPointer>
#include <QGuiApplication>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

class QueueLibraryStub : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanChanged)
public:
    bool scanning() const { return true; }
signals:
    void scanChanged();
};

class QueueQmlTest : public QObject
{
    Q_OBJECT
public:
    int removeAtUpdatesRowsAndCount();
private slots:
    void onCountChanged() { ++countChanges; }
private:
    int countChanges = 0;
};

int QueueQmlTest::removeAtUpdatesRowsAndCount()
{
    QueueLibraryStub library;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    QScopedPointer<QObject> window(component.create());
    if (!window) std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    CHECK(window);

    QVariantList refs;
    for (const QString &path : {QStringLiteral("first.mp3"), QStringLiteral("middle.mp3"), QStringLiteral("last.mp3")})
        refs.append(QVariantMap{{QStringLiteral("path"), path}});
    CHECK(QMetaObject::invokeMethod(window.data(), "fillQueue", Q_ARG(QVariant, refs)));
    auto *model = qobject_cast<QAbstractItemModel *>(window->property("queueModel").value<QObject *>());
    CHECK(model);
    CHECK(window->property("queueCount").toInt() == 3);
    int rowEvents = 0;
    connect(model, &QAbstractItemModel::rowsAboutToBeRemoved, this,
            [&](const QModelIndex &parent, int first, int last) {
        if (rowEvents == 0 && !parent.isValid() && first == 1 && last == 1 && model->rowCount() == 3)
            rowEvents = 1;
    });
    connect(model, &QAbstractItemModel::rowsRemoved, this,
            [&](const QModelIndex &parent, int first, int last) {
        if (rowEvents == 1 && !parent.isValid() && first == 1 && last == 1 && model->rowCount() == 2)
            rowEvents = 2;
    });
    CHECK(connect(window.data(), SIGNAL(queueCountChanged()), this, SLOT(onCountChanged())));
    const int pathRole = model->roleNames().key("path", -1);
    CHECK(pathRole >= 0);
    const QPersistentModelIndex last(model->index(2, 0));

    CHECK(QMetaObject::invokeMethod(window.data(), "removeAt", Q_ARG(QVariant, 1)));

    CHECK(rowEvents == 2);
    CHECK(countChanges == 1);
    CHECK(window->property("queueCount").toInt() == 2);
    CHECK(model->rowCount() == 2);
    CHECK(last.row() == 1);
    CHECK(last.data(pathRole).toString() == QStringLiteral("last.mp3"));
    std::puts("Queue row and count notifications passed");
    return 0;
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QueueQmlTest test;
    return test.removeAtUpdatesRowsAndCount();
}

#include "tst_queueqml.moc"
