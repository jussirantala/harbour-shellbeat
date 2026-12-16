#include "coverprovider.h"
#include "library.h"

#include <QGuiApplication>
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
    Library library;
    std::unique_ptr<QQuickView> view(SailfishApp::createView());
    view->engine()->addImageProvider(QStringLiteral("cover"), new CoverProvider);
    view->rootContext()->setContextProperty(QStringLiteral("library"), &library);
    view->setSource(QUrl(QStringLiteral("qrc:/qml/harbour-shellbeat.qml")));
    if (view->status() == QQuickView::Error) return 1;
    view->show();
    return app->exec();
}
