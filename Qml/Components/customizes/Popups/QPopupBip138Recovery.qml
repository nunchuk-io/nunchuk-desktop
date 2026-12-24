import QtQuick
import QtQuick.Controls
import "../../customizes/Texts"
import "../../customizes/Buttons"
import "../../../../localization/STR_QML.js" as STR

QPopup {
    id: _popup
    closePolicy: Popup.NoAutoClose
    content: Column {
        width: 252
        spacing: 24
        QLato {
            width: parent.width
            font.weight: Font.Bold
            text: STR.STR_QML_2667
            horizontalAlignment: Text.AlignHCenter
        }
        ProgressBar {
            width: parent.width
            height: 8
            from: 0
            to: Math.max(1, Bip138Recovery.total)
            value: Bip138Recovery.checked
        }
        QLato {
            width: parent.width
            text: STR.STR_QML_2668.arg(Math.min(Bip138Recovery.checked + 1, Bip138Recovery.total)).arg(Bip138Recovery.total)
            horizontalAlignment: Text.AlignHCenter
        }
        QTextButton {
            width: 120
            height: 48
            anchors.horizontalCenter: parent.horizontalCenter
            label.text: STR.STR_QML_035
            label.font.pixelSize: 16
            type: eTypeB
            enabled: Bip138Recovery.state === "running"
            onButtonClicked: Bip138Recovery.cancel()
        }
    }
}
