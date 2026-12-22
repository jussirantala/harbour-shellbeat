import QtQuick 2.0
import Sailfish.Silica 1.0

MenuItem {
    id: action
    property string trackSource
    property string trackPath
    property int sourceRevision: 0

    text: qsTr("Download")
    visible: {
        sourceRevision
        return trackPath !== "" && library.canDownloadTrack(trackSource, trackPath)
    }
    enabled: !library.downloading
    onClicked: {
        if (library.canDownloadTrack(trackSource, trackPath) && !library.downloading)
            pageStack.push(Qt.resolvedUrl("DownloadTrackPage.qml"), { trackSource: trackSource, trackPath: trackPath })
    }

    Connections {
        target: library
        onSourcesChanged: ++action.sourceRevision
        onLibraryChanged: ++action.sourceRevision
    }
}
