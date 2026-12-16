/**************************************************************************
 * This file is part of the Nunchuk software (https://nunchuk.io/)        *
 * Copyright (C) 2020-2022 Enigmo								          *
 * Copyright (C) 2022 Nunchuk								              *
 *                                                                        *
 * This program is free software; you can redistribute it and/or          *
 * modify it under the terms of the GNU General Public License            *
 * as published by the Free Software Foundation; either version 3         *
 * of the License, or (at your option) any later version.                 *
 *                                                                        *
 * This program is distributed in the hope that it will be useful,        *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of         *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the          *
 * GNU General Public License for more details.                           *
 *                                                                        *
 * You should have received a copy of the GNU General Public License      *
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.  *
 *                                                                        *
 **************************************************************************/
import QtQuick
import QtQuick.Controls
import EWARNING 1.0
import DataPool 1.0
import Features.Wallets.ViewModels 1.0
import "../../../Components/origins"
import "../../../Components/customizes"
import "../../../Components/customizes/Texts"
import "../../../Components/customizes/Buttons"
import "../../../../localization/STR_QML.js" as STR

Item {
    id: _separate
    property var walletInfo: AppModel.walletInfo
    signal created(int count, bool warned)
    property bool warned: false
    property int randomDays: 1
    readonly property bool canRandomize: walletInfo && walletInfo.isAssistedWallet

    function start() {
        ReusedAddressViewModel.prepareSeparate(walletInfo.walletId)
    }

    Connections {
        target: ReusedAddressViewModel
        function onSeparateReady() {
            _summary.open()
        }
        function onSeparateFailed(message) {
            AppModel.showToast(0, message.length > 0 ? message : STR.STR_QML_2652, EWARNING.ERROR_MSG)
        }
        function onSeparateRandomizeFailed(message) {
            _separate.warned = true
            AppModel.showToast(0, message.length > 0 ? message : STR.STR_QML_2653, EWARNING.ERROR_MSG)
        }
        function onSeparateSyncFailed(count) {
            _separate.warned = true
            AppModel.showToast(0, STR.STR_QML_2656.arg(count), EWARNING.ERROR_MSG)
        }
        function onSeparatePendingConflict() {
            AppModel.showToast(0, STR.STR_QML_2650, EWARNING.ERROR_MSG)
        }
        function onSeparateCreated(txids) {
            _confirm.close()
            _summary.close()
            const wasWarned = _separate.warned
            _separate.warned = false
            _separate.created(txids.length, wasWarned)
        }
    }

    component Card: Popup {
        id: _card
        property alias title: _title.text
        property alias contentItem2: _slot.data
        property int cardWidth: 640
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        closePolicy: ReusedAddressViewModel.separateBusy ? Popup.NoAutoClose : Popup.CloseOnEscape
        width: cardWidth
        padding: 0
        background: Rectangle {
            radius: 24
            color: "#FFFFFF"
        }
        Column {
            width: parent.width
            padding: 24
            spacing: 16
            Row {
                width: parent.width - 48
                QLato {
                    id: _title
                    width: parent.width - 32
                    font.pixelSize: 24
                    font.weight: Font.Medium
                }
                QCloseButton {
                    enabled: !ReusedAddressViewModel.separateBusy
                    onClicked: _card.close()
                }
            }
            Item {
                id: _slot
                width: parent.width - 48
                height: childrenRect.height
            }
        }
    }

    Card {
        id: _summary
        title: STR.STR_QML_2632
        contentItem2: Column {
            width: 592
            spacing: 16
            QLato {
                width: parent.width
                text: STR.STR_QML_2633
                font.pixelSize: 16
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignLeft
            }
            Rectangle {
                width: parent.width
                height: 88
                radius: 12
                color: "#F5F5F5"
                Column {
                    anchors {
                        left: parent.left
                        right: parent.right
                        verticalCenter: parent.verticalCenter
                        margins: 16
                    }
                    spacing: 12
                    Item {
                        width: parent.width
                        height: 20
                        QLato {
                            text: STR.STR_QML_2641
                            font.pixelSize: 16
                        }
                        QLato {
                            anchors.right: parent.right
                            text: ReusedAddressViewModel.separateTxCount
                            font.pixelSize: 16
                        }
                    }
                    Item {
                        width: parent.width
                        height: 20
                        QLato {
                            text: STR.STR_QML_2642
                            font.pixelSize: 16
                        }
                        QLato {
                            anchors.right: parent.right
                            text: ReusedAddressViewModel.separateTotalFeeDisplay + " " + RoomWalletData.unitValue
                            font.pixelSize: 16
                        }
                    }
                }
            }
            Rectangle {
                width: parent.width
                height: _dustText.height + 24
                radius: 8
                color: "#FDEBD2"
                QLato {
                    id: _dustText
                    anchors {
                        left: parent.left
                        right: parent.right
                        verticalCenter: parent.verticalCenter
                        margins: 12
                    }
                    text: STR.STR_QML_2643
                    font.pixelSize: 14
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignLeft
                }
            }
            Item {
                width: parent.width
                height: 48
                QTextButton {
                    anchors.right: parent.right
                    width: 120
                    height: 48
                    label.text: STR.STR_QML_097
                    label.font.pixelSize: 16
                    type: eTypeB
                    onButtonClicked: {
                        _summary.close()
                        _confirm.open()
                    }
                }
                QLato {
                    anchors.verticalCenter: parent.verticalCenter
                    text: STR.STR_QML_059
                    font.pixelSize: 16
                    font.weight: Font.Bold
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: _summary.close()
                    }
                }
            }
        }
    }

    Card {
        id: _confirm
        cardWidth: 720
        title: STR.STR_QML_2648
        contentItem2: Column {
            width: 672
            spacing: 16
            Rectangle {
                width: parent.width
                height: 320
                radius: 12
                color: "#F5F5F5"
                ListView {
                    anchors {
                        fill: parent
                        margins: 12
                    }
                    clip: true
                    spacing: 12
                    model: ReusedAddressViewModel.separateDrafts
                    ScrollBar.vertical: QScrollBar { }
                    delegate: Column {
                        width: ListView.view.width - 8
                        spacing: 4
                        QLato {
                            text: STR.STR_QML_213
                            font.pixelSize: 12
                            font.weight: Font.Bold
                        }
                        QLato {
                            width: parent.width
                            text: modelData.address
                            font.pixelSize: 14
                            wrapMode: Text.WrapAnywhere
                            horizontalAlignment: Text.AlignLeft
                        }
                        Item {
                            width: parent.width
                            height: 20
                            QLato {
                                text: STR.STR_QML_214
                                font.pixelSize: 14
                            }
                            QLato {
                                anchors.right: parent.right
                                text: modelData.amountDisplay + " " + RoomWalletData.unitValue
                                font.pixelSize: 14
                            }
                        }
                        Item {
                            width: parent.width
                            height: 20
                            QLato {
                                text: STR.STR_QML_215
                                font.pixelSize: 14
                            }
                            QLato {
                                anchors.right: parent.right
                                text: modelData.feeDisplay + " " + RoomWalletData.unitValue
                                font.pixelSize: 14
                            }
                        }
                        Item {
                            width: parent.width
                            height: 20
                            QLato {
                                text: STR.STR_QML_216
                                font.pixelSize: 14
                                font.weight: Font.Bold
                            }
                            QLato {
                                anchors.right: parent.right
                                text: modelData.totalDisplay + " " + RoomWalletData.unitValue
                                font.pixelSize: 14
                                font.weight: Font.Bold
                            }
                        }
                    }
                }
            }
            QSwitchTypeLabel {
                id: _randomSwitch
                visible: _separate.canRandomize
                width: parent.width
                height: visible ? 48 : 0
                label: STR.STR_QML_2644
                value: true
            }
            Column {
                visible: _separate.canRandomize && _randomSwitch.getValue()
                width: parent.width
                spacing: 8
                QLato {
                    width: parent.width
                    text: STR.STR_QML_2645
                    font.pixelSize: 14
                    horizontalAlignment: Text.AlignLeft
                }
                Row {
                    spacing: 8
                    Repeater {
                        model: 7
                        delegate: Rectangle {
                            width: 56
                            height: 36
                            radius: 8
                            color: _separate.randomDays === index + 1 ? "#031F2B" : "#F5F5F5"
                            QLato {
                                anchors.centerIn: parent
                                text: (index + 1) + "d"
                                font.pixelSize: 14
                                color: _separate.randomDays === index + 1 ? "#FFFFFF" : "#031F2B"
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: _separate.randomDays = index + 1
                            }
                        }
                    }
                }
                QLato {
                    width: parent.width
                    text: STR.STR_QML_2646
                    font.pixelSize: 12
                    color: "#595959"
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignLeft
                }
            }
            QLato {
                visible: !_separate.canRandomize
                width: parent.width
                height: visible ? implicitHeight : 0
                text: STR.STR_QML_2647
                font.pixelSize: 14
                color: "#595959"
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignLeft
            }
            Row {
                spacing: 8
                QIcon {
                    iconSize: 20
                    source: "qrc:/Images/Images/check-dark.svg"
                    anchors.verticalCenter: parent.verticalCenter
                }
                QLato {
                    text: STR.STR_QML_226
                    font.pixelSize: 16
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
            Item {
                width: parent.width
                height: 48
                QTextButton {
                    anchors.right: parent.right
                    width: 280
                    height: 48
                    label.text: STR.STR_QML_2649
                    label.font.pixelSize: 16
                    type: eTypeB
                    enabled: !ReusedAddressViewModel.separateBusy
                    onButtonClicked: ReusedAddressViewModel.createSeparate(walletInfo.walletId, _separate.canRandomize && _randomSwitch.getValue(), _separate.randomDays)
                }
                QLato {
                    anchors.verticalCenter: parent.verticalCenter
                    text: STR.STR_QML_059
                    font.pixelSize: 16
                    font.weight: Font.Bold
                    MouseArea {
                        anchors.fill: parent
                        enabled: !ReusedAddressViewModel.separateBusy
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            _confirm.close()
                            _summary.open()
                        }
                    }
                }
            }
        }
    }
}
