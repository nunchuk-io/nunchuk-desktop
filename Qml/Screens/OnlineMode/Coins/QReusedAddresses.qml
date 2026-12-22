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
import HMIEVENTS 1.0
import EWARNING 1.0
import NUNCHUCKTYPE 1.0
import DataPool 1.0
import Features.Wallets.ViewModels 1.0
import "../../../Components/origins"
import "../../../Components/customizes"
import "../../../Components/customizes/Texts"
import "../../../Components/customizes/Buttons"
import "../../../Components/customizes/Chats"
import "../../../Components/customizes/Popups"
import "../../../../localization/STR_QML.js" as STR

Rectangle {
    id: _reusedRoot
    color: "#FFFFFF"
    property var walletInfo: AppModel.walletInfo
    property var utxoList: walletInfo.utxoList
    property int addressCount: ReusedAddressViewModel.addressCount
    property bool isSingleCoin: addressCount === 1 && ReusedAddressViewModel.groups.length > 0
                                && ReusedAddressViewModel.groups[0].coins.length === 1
                                && ReusedAddressViewModel.groups[0].hasSpent
    property int coinCount: {
        var total = 0
        var groups = ReusedAddressViewModel.groups
        for (var i = 0; i < groups.length; i++) {
            total += groups[i].coins.length
        }
        return total
    }
    signal moveRequested()
    signal separateRequested()

    Component.onCompleted: ReusedAddressViewModel.refresh(walletInfo.walletId)

    Connections {
        target: walletInfo
        function onUtxoListChanged() {
            ReusedAddressViewModel.refresh(walletInfo.walletId)
            _reusedRoot.finishUnlock()
        }
    }

    property bool awaitingUnlock: false

    function finishUnlock() {
        if (!awaitingUnlock) {
            return
        }
        awaitingUnlock = false
        _unlockGuard.stop()
        continueMove()
    }

    Timer {
        id: _unlockGuard
        interval: 4000
        onTriggered: _reusedRoot.finishUnlock()
    }

    function closeScreen() {
        walletInfo.isViewReusedShow = false
    }

    Component.onDestruction: ReusedAddressViewModel.moveActive = false

    function continueMove() {
        if (addressCount >= 2) {
            _moveMenu.open()
        } else {
            startConsolidate()
        }
    }

    onMoveRequested: {
        if (ReusedAddressViewModel.hasLockedCoins) {
            _unlockConfirm.action = function() {
                awaitingUnlock = true
                _unlockGuard.restart()
                ReusedAddressViewModel.unlockLockedCoins()
            }
            _unlockConfirm.open()
        } else {
            continueMove()
        }
    }

    function proceedConsolidate() {
        ReusedAddressViewModel.moveActive = true
        if (walletInfo.walletType === NUNCHUCKTYPE.MINISCRIPT) {
            QMLHandle.sendEvent(EVT.EVT_COIN_DETAILS_CONTROL_REQUEST, { type: "view-consolidate-coins" })
        } else {
            walletInfo.requestConsolidateMakeTransaction({
                                                             destinationList: [{
                                                                     toAddress: walletInfo.unUseAddress,
                                                                     toAmount: walletInfo.utxoList.amountDisplay
                                                                 }],
                                                             destinationMemo: "",
                                                             fixInputCoins: true
                                                         })
        }
    }

    function startConsolidate() {
        ReusedAddressViewModel.selectAllReusedCoins()
        proceedConsolidate()
    }

    onSeparateRequested: _separateFlow.start()

    QMoveToSeparateAddresses {
        id: _separateFlow
        onCreated: function(count, warned) {
            closeScreen()
            if (!warned) {
                AppModel.showToast(0, count === 1 ? STR.STR_QML_2655 : STR.STR_QML_2651.arg(count), EWARNING.SUCCESS_MSG)
            }
        }
    }

    QConfirmYesNoPopup {
        id: _unlockConfirm
        title: STR.STR_QML_334
        property var action
        contentText: STR.STR_QML_1486
        onConfirmNo: close()
        onConfirmYes: {
            close()
            if (action) {
                action()
            }
        }
    }

    Popup {
        id: _moveMenu
        width: 320
        height: _menuColumn.height + 16
        x: parent.width - width - 24
        y: parent.height - 80 - height - 8
        padding: 0
        background: Rectangle {
            radius: 8
            color: "#FFFFFF"
            border.width: 1
            border.color: "#EAEAEA"
        }
        Column {
            id: _menuColumn
            width: parent.width
            topPadding: 8
            Repeater {
                model: [
                    { title: STR.STR_QML_2630, subtitle: STR.STR_QML_2631, kind: "consolidate" },
                    { title: STR.STR_QML_2632, subtitle: STR.STR_QML_2633, kind: "separate" }
                ]
                delegate: Rectangle {
                    width: _menuColumn.width
                    height: Math.max(64, _itemColumn.height + 24)
                    color: _itemMouse.containsMouse ? "#F5F5F5" : "#FFFFFF"
                    Column {
                        id: _itemColumn
                        anchors {
                            left: parent.left
                            leftMargin: 16
                            verticalCenter: parent.verticalCenter
                        }
                        spacing: 4
                        QLato {
                            text: modelData.title
                            font.pixelSize: 16
                            font.weight: Font.Bold
                        }
                        QLato {
                            width: _menuColumn.width - 32
                            text: modelData.subtitle
                            font.pixelSize: 12
                            color: "#595959"
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignLeft
                        }
                    }
                    MouseArea {
                        id: _itemMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            _moveMenu.close()
                            if (modelData.kind === "consolidate") {
                                _reusedRoot.startConsolidate()
                            } else {
                                _reusedRoot.separateRequested()
                            }
                        }
                    }
                }
            }
        }
    }

    Column {
        anchors.fill: parent
        Item {
            id: _header
            width: parent.width
            height: 24 + 48 + 12 + _desc.height + 16
            Item {
                id: _titleRow
                width: parent.width
                height: 48
                anchors {
                    top: parent.top
                    topMargin: 24
                }
                Row {
                    anchors {
                        left: parent.left
                        leftMargin: 24
                        verticalCenter: parent.verticalCenter
                    }
                    spacing: 16
                    QIcon {
                        iconSize: 24
                        source: "qrc:/Images/Images/left-arrow-dark.svg"
                        anchors.verticalCenter: parent.verticalCenter
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: closeScreen()
                        }
                    }
                    QLato {
                        text: STR.STR_QML_2623
                        font.pixelSize: 32
                        font.weight: Font.Bold
                        verticalAlignment: Text.AlignVCenter
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    QLato {
                        visible: addressCount > 0
                        text: qsTr("(%1)").arg(coinCount)
                        color: "#595959"
                        font.pixelSize: 12
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
            }
            QLato {
                id: _desc
                visible: addressCount > 0
                width: parent.width - 48
                anchors {
                    left: parent.left
                    leftMargin: 24
                    top: _titleRow.bottom
                    topMargin: 12
                }
                readonly property string totalText: "<b>" + ReusedAddressViewModel.totalDisplay + " " + RoomWalletData.unitValue + "</b>"
                text: isSingleCoin ? STR.STR_QML_2625
                                   : (addressCount === 1 ? STR.STR_QML_2658.arg(totalText) : STR.STR_QML_2624.arg(totalText))
                textFormat: Text.StyledText
                font.pixelSize: 16
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignLeft
            }
            QLine {
                width: parent.width
                anchors.bottom: parent.bottom
            }
        }

        Item {
            width: parent.width
            height: parent.height - _header.height - (_footer.visible ? _footer.height : 0)
            ListView {
                id: _list
                anchors.fill: parent
                visible: addressCount > 0
                clip: true
                model: ReusedAddressViewModel.groups
                ScrollBar.vertical: QScrollBar { }
                delegate: Column {
                    id: _group
                    width: _list.width - 8
                    property var group: modelData
                    Rectangle {
                        width: parent.width
                        height: 40
                        color: "#EAEAEA"
                        QLato {
                            anchors {
                                left: parent.left
                                leftMargin: 24
                                verticalCenter: parent.verticalCenter
                            }
                            text: group.address.length > 14 ? group.address.substring(0, 6) + "..." + group.address.slice(-4) : group.address
                            font.weight: Font.Bold
                            font.pixelSize: 16
                        }
                        QLato {
                            anchors {
                                right: parent.right
                                rightMargin: 24
                                verticalCenter: parent.verticalCenter
                            }
                            text: group.hasSpent ? STR.STR_QML_2626 : STR.STR_QML_2627
                            font.pixelSize: 14
                        }
                    }
                    Repeater {
                        model: group.outpoints
                        delegate: Loader {
                            id: _coinLoader
                            property var coin: utxoList ? utxoList.coinByOutpoint(modelData) : null
                            property string outpoint: modelData
                            width: _group.width
                            height: item ? item.height : 0
                            active: coin !== null
                            sourceComponent: Component {
                                QSingleCoinDetailDelegate {
                                width: _group.width
                                showCheckBox: false
                                showArrow: true
                                allowRightClick: false
                                amount: coin.amount
                                currency: RoomWalletData.unitValue
                                amount_currency: coin.amountCurrency
                                blocktime: coin.blocktimeDisplay
                                coin_tags: coin.coinTags
                                coin_note: coin.memo
                                isLocked: coin.isLocked
                                isChange: coin.isChange
                                isReused: false
                                coin_timelocklist: coin.timelocklist
                                coin_timelockbase: coin.timelockbase
                                coin_timelockCount: coin.timelockCount
                                coin_timelocked: coin.timeLocked
                                onCoinViewClicked: {
                                    QMLHandle.sendEvent(EVT.EVT_COIN_DETAILS_CONTROL_REQUEST, {
                                                            type: "coin-details",
                                                            coin_index: utxoList.indexOfOutpoint(_coinLoader.outpoint)
                                                        })
                                }
                            }
                            }
                        }
                    }
                }
            }
            Column {
                visible: addressCount === 0 && !ReusedAddressViewModel.loading
                anchors.centerIn: parent
                spacing: 12
                QIcon {
                    iconSize: 48
                    source: "qrc:/Images/Images/check-circle-dark.svg"
                    anchors.horizontalCenter: parent.horizontalCenter
                }
                QLato {
                    text: STR.STR_QML_2635
                    font.pixelSize: 16
                    font.weight: Font.Bold
                    anchors.horizontalCenter: parent.horizontalCenter
                }
                QLato {
                    width: 420
                    text: STR.STR_QML_2636
                    font.pixelSize: 14
                    color: "#031F2B"
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        Rectangle {
            id: _footer
            visible: addressCount > 0
            width: parent.width
            height: 80
            color: "#FFFFFF"
            QLine {
                width: parent.width
            }
            Row {
                anchors {
                    right: parent.right
                    rightMargin: 24
                    verticalCenter: parent.verticalCenter
                }
                spacing: 24
                QLato {
                    visible: !ReusedAddressViewModel.isDismissed(walletInfo.walletId)
                    text: STR.STR_QML_2628
                    font.pixelSize: 16
                    font.weight: Font.Bold
                    anchors.verticalCenter: parent.verticalCenter
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            ReusedAddressViewModel.dismiss(walletInfo.walletId)
                            closeScreen()
                            AppModel.showToast(0, STR.STR_QML_2637, EWARNING.SUCCESS_MSG)
                        }
                    }
                }
                QTextButton {
                    width: 228
                    height: 48
                    label.text: addressCount === 1 ? STR.STR_QML_2659 : STR.STR_QML_2629
                    label.font.pixelSize: 16
                    type: eTypeB
                    enabled: walletInfo.myRole !== "OBSERVER" && !walletInfo.isLocked
                    onButtonClicked: _reusedRoot.moveRequested()
                }
            }
        }
    }
}
