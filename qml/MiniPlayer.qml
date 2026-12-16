import QtQuick 2.0
import Sailfish.Silica 1.0

Column {
    id: miniPlayer
    readonly property var window: __silica_applicationwindow_instance

    function formatTime(milliseconds) {
        var seconds = Math.max(0, Math.floor(milliseconds / 1000))
        var minutes = Math.floor(seconds / 60)
        var rest = seconds % 60
        return minutes + ":" + (rest < 10 ? "0" : "") + rest
    }

    width: parent.width
    anchors.bottom: parent.bottom
    visible: window.playingTitle !== ""
    height: visible ? implicitHeight : 0
    spacing: Theme.paddingSmall
    Label {
        x: Theme.horizontalPageMargin
        width: parent.width - 2 * x
        truncationMode: TruncationMode.Fade
        textFormat: Text.PlainText
        text: window.playbackFailed ? qsTr("Could not play this track") : window.playingTitle
    }
    Label {
        x: Theme.horizontalPageMargin
        color: Theme.secondaryColor
        font.pixelSize: Theme.fontSizeSmall
        visible: !window.playbackFailed
        text: miniPlayer.formatTime(positionSlider.down ? positionSlider.value : window.position)
              + " / " + miniPlayer.formatTime(window.duration)
    }
    Slider {
        id: positionSlider
        width: parent.width
        visible: !window.playbackFailed
        enabled: window.seekable && window.duration > 0
        minimumValue: 0
        maximumValue: Math.max(1, window.duration)
        handleVisible: enabled
        Binding {
            target: positionSlider
            property: "value"
            value: Math.min(window.position, positionSlider.maximumValue)
            when: !positionSlider.down
        }
        onDownChanged: if (!down) window.seek(value)
    }
    Button {
        anchors.horizontalCenter: parent.horizontalCenter
        enabled: !window.playbackFailed
        text: window.playing ? qsTr("Pause") : qsTr("Play")
        onClicked: window.togglePlayback()
    }
}
