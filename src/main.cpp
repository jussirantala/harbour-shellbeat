#include "coverprovider.h"
#include "library.h"

#include <QGuiApplication>
#include <QLocale>
#include <QTranslator>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickView>
#include <sailfishapp.h>
#include <memory>

int main(int argc, char **argv)
{
    std::unique_ptr<QGuiApplication> app(SailfishApp::application(argc, argv));
    app->setOrganizationName(QStringLiteral("io.github.jussirantala"));
    app->setApplicationName(QStringLiteral("harbour-shellbeat"));
    const QString translations = SailfishApp::pathTo(QStringLiteral("translations")).toLocalFile();
    const QString catalog = QStringLiteral("harbour-shellbeat");
    QTranslator english;
    if (english.load(catalog + QStringLiteral("-en"), translations)) app->installTranslator(&english);
    QTranslator localized;
    if (localized.load(QLocale::system(), catalog, QStringLiteral("-"), translations))
        app->installTranslator(&localized);

    Library library;
    std::unique_ptr<QQuickView> view(SailfishApp::createView());
    view->engine()->addImageProvider(QStringLiteral("cover"), new CoverProvider);
    view->rootContext()->setContextProperty(QStringLiteral("library"), &library);
    view->setSource(QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    if (view->status() == QQuickView::Error) return 1;
    view->show();
    return app->exec();
}
