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
import Qt5Compat.GraphicalEffects
import HMIEVENTS 1.0
import EWARNING 1.0
import NUNCHUCKTYPE 1.0
import DataPool 1.0
import Features.Wallets.ViewModels 1.0
import "../../../Components/origins"
import "../../../Components/customizes"
import "../../../Components/customizes/Chats"
import "../../../Components/customizes/Texts"
import "../../../Components/customizes/Buttons"
import "../../../Components/customizes/QRCodes"
import "../../../Components/customizes/Transactions"
import "../../../Components/customizes/Popups"
import "../../../../localization/STR_QML.js" as STR

QOnScreenContentTypeA {
    id: _content
    width: popupWidth
    height: popupHeight
    anchors.centerIn: parent
    label.text: ""
    onCloseClicked: QMLHandle.sendEvent(EVT.EVT_CONSOLIDATE_COINS_MERGE_MAKE_TRANSACTION_REQUEST, {
                                            preserveFixedInputCoins: true,
                                            discardManualCoins: true
                                        })
    property var transactionInfo: AppModel.transactionInfo
    property bool reuseMode: ReusedAddressViewModel.moveActive
    property var manual: transactionInfo.manualCoins
    property var reusedGroups: ReusedAddressViewModel.groups
    property int selectionRevision: manual ? manual.selectedCount : 0
    property bool reuseInitDone: false
    property string reuseSearchText: ""
    property bool submitting: false

    function matchesSearch(coin) {
        var text = reuseSearchText.trim().toLowerCase()
        if (text.length === 0) {
            return true
        }
        return (coin.txid + "").toLowerCase().indexOf(text) >= 0
                || (coin.address + "").toLowerCase().indexOf(text) >= 0
                || (coin.memo + "").toLowerCase().indexOf(text) >= 0
                || (coin.amount + "").toLowerCase().indexOf(text) >= 0
    }
    function existingOutpoints(outpoints) {
        var ret = []
        if (!manual) {
            return ret
        }
        for (var i = 0; i < outpoints.length; i++) {
            var coin = manual.coinByOutpoint(outpoints[i])
            if (coin !== null && matchesSearch(coin)) {
                ret.push(outpoints[i])
            }
        }
        return ret
    }
    function allReusedOutpoints() {
        var ret = []
        for (var i = 0; i < reusedGroups.length; i++) {
            ret = ret.concat(existingOutpoints(reusedGroups[i].outpoints))
        }
        return ret
    }
    function selectedIn(outpoints) {
        var rev = selectionRevision
        return manual ? manual.selectedAmong(outpoints) : 0
    }
    function stateOf(outpoints) {
        var total = outpoints.length
        var sel = selectedIn(outpoints)
        if (total === 0 || sel === 0) {
            return 0
        }
        return sel === total ? 2 : 1
    }
    function toggleOutpoints(outpoints) {
        if (!manual) {
            return
        }
        isEnabled = true
        manual.setSelectedAmong(outpoints, stateOf(outpoints) !== 2)
    }
    function initReuseSelection() {
        if (!reuseMode || reuseInitDone || !manual) {
            return
        }
        reuseInitDone = true
        var all = allReusedOutpoints()
        manual.setSelectedAmong(all, false)
        var inputs = transactionInfo.inputCoins
        var current = []
        for (var i = 0; i < all.length; i++) {
            if (inputs && inputs.coinByOutpoint(all[i]) !== null) {
                current.push(all[i])
            }
        }
        manual.setSelectedAmong(current, true)
    }
    onManualChanged: initReuseSelection()
    Component.onCompleted: initReuseSelection()
    extraTop: Item {
        id: header
        width: popupWidth
        height: 112
        Row {
            height: 48
            spacing: 10
            anchors {
                left: parent.left
                leftMargin: 36
                verticalCenter: parent.verticalCenter
            }
            QSearchingBoxTwo {
                id: _search
                width: 622
                onFilterTextChanged: function(text) {
                    if (reuseMode) {
                        reuseSearchText = text
                        return
                    }
                    var input = {
                        type: "filtering-text",
                        searchText: text
                    }
                    QMLHandle.sendEvent(EVT.EVT_COIN_DETAILS_CONTROL_ENTER, input)
                }
            }
            QIconButton {
                id: _filter
                visible: !reuseMode
                anchors.verticalCenter: parent.verticalCenter
                width: 24
                height: 24
                iconSize: 24
                bgColor: "transparent"
                icon: "qrc:/Images/Images/filter-dark.svg"
                onClicked: {
                    var input = {
                        type: "filtering-search-coins-for-create-transaction"
                    }
                    QMLHandle.sendEvent(EVT.EVT_COIN_DETAILS_CONTROL_ENTER, input)
                }
                Rectangle {
                    width: 16
                    height: 16
                    color: "#CF4018"
                    radius: 16
                    visible: transactionInfo.manualCoins ? transactionInfo.manualCoins.isFiltered : false
                    anchors {
                        top: parent.top
                        topMargin: -8
                        right: parent.right
                        rightMargin: -8
                    }
                }
            }
        }
    }
    property bool isFilter: false
    property bool isEnabled: false
    extraHeader: Item{}
    content: Item {
        id: _item
        Column {
            width: _item.width
            anchors {
                top: parent.top
                topMargin: 80 - 36
            }
            spacing: 0
            Item {
                width: _item.width
                height: 48
                Row {
                    spacing: 12
                    anchors.verticalCenter: parent.verticalCenter
                    QCheckBox {
                        id: selectAllBox
                        checked: reuseMode ? stateOf(allReusedOutpoints()) === 2 : (transactionInfo.manualCoins ? transactionInfo.manualCoins.isChecked : false)
                        partiallyChecked: reuseMode ? stateOf(allReusedOutpoints()) === 1 : (transactionInfo.manualCoins ? transactionInfo.manualCoins.isPartiallyChecked : false)
                        anchors.verticalCenter: parent.verticalCenter
                        onCheckboxClicked: {
                            if (!transactionInfo.manualCoins) {
                                return
                            }
                            if (reuseMode) {
                                toggleOutpoints(allReusedOutpoints())
                                return
                            }
                            isEnabled = true
                            transactionInfo.manualCoins.selectAll(!selectAllBox.checked)
                        }
                    }
                    QLato {
                        text: selectAllBox.checked ? STR.STR_QML_1433 : STR.STR_QML_1409
                        font.pixelSize: 16
                        font.weight: Font.Bold
                        verticalAlignment: Text.AlignVCenter
                        anchors.verticalCenter: parent.verticalCenter
                        wrapMode: Text.WrapAnywhere
                    }
                }
                Row {
                    anchors{
                        right: parent.right
                        rightMargin: -24
                        verticalCenter: parent.verticalCenter
                    }
                    layoutDirection: Qt.RightToLeft
                    spacing: 4
                    QLato {
                        id: _txt
                        width: 600
                        height: 16
                        text: reuseMode ? STR.STR_QML_2654.arg(transactionInfo.manualCoins ? transactionInfo.manualCoins.amountDisplay : "")
                                                              .arg(RoomWalletData.unitValue)
                                        : STR.STR_QML_1508.arg(transactionInfo.manualCoins ? transactionInfo.manualCoins.amountDisplay : "")
                                                .arg(RoomWalletData.unitValue)
                                                .arg(transactionInfo.total)
                                                .arg(RoomWalletData.unitValue)
                        font.pixelSize: 16
                        font.weight: Font.Normal
                        verticalAlignment: Text.AlignVCenter
                        horizontalAlignment: Text.AlignRight
                        anchors.verticalCenter: parent.verticalCenter
                        wrapMode: Text.WrapAnywhere
                        textFormat: Text.RichText
                        onLinkActivated: {
                            isFilter = !isFilter
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: _txt.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
                            acceptedButtons: Qt.NoButton
                        }
                    }
                    Rectangle {
                        width: 16
                        height: 16
                        color: "#CF4018"
                        radius: 16
                        visible: isFilter
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
            }
            QLine {
                width: popupWidth
                anchors {
                    left: parent.left
                    leftMargin: -36
                }
            }
            QListView {
                id: _reusedListView
                visible: reuseMode
                anchors {
                    left: parent.left
                    leftMargin: -24
                }
                width: popupWidth - 24
                height: 456 - 24 + 32
                clip: true
                model: reuseMode ? reusedGroups : []
                interactive: true
                ScrollBar.vertical: QScrollBar { }
                delegate: Column {
                    id: _reusedGroup
                    width: _reusedListView.width - 8
                    property var group: modelData
                    property var outpoints: existingOutpoints(group.outpoints)
                    visible: outpoints.length > 0
                    height: visible ? implicitHeight : 0
                    Rectangle {
                        width: parent.width
                        height: 40
                        color: "#EAEAEA"
                        Row {
                            anchors {
                                left: parent.left
                                leftMargin: 24
                                verticalCenter: parent.verticalCenter
                            }
                            spacing: 12
                            QCheckBox {
                                anchors.verticalCenter: parent.verticalCenter
                                checked: stateOf(_reusedGroup.outpoints) === 2
                                partiallyChecked: stateOf(_reusedGroup.outpoints) === 1
                                onCheckboxClicked: toggleOutpoints(_reusedGroup.outpoints)
                            }
                            QLato {
                                anchors.verticalCenter: parent.verticalCenter
                                text: group.address.length > 14 ? group.address.substring(0, 6) + "..." + group.address.slice(-4) : group.address
                                font.pixelSize: 16
                                font.weight: Font.Medium
                            }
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
                        model: _reusedGroup.outpoints
                        delegate: Loader {
                            id: _selLoader
                            property string outpoint: modelData
                            property var coin: manual ? manual.coinByOutpoint(modelData) : null
                            width: _reusedGroup.width
                            height: item ? item.height : 0
                            active: coin !== null
                            sourceComponent: Component {
                                QSingleCoinDetailDelegate {
                                    width: _reusedGroup.width
                                    amount: coin.amount
                                    currency: RoomWalletData.unitValue
                                    amount_currency: coin.amountCurrency
                                    blocktime: coin.blocktimeDisplay
                                    coin_tags: coin.coinTags
                                    coin_note: coin.memo
                                    checked: coin.selected
                                    isLocked: coin.isLocked
                                    isChange: coin.isChange
                                    isReused: coin.isReusedAddress
                                    allowRightClick: false
                                    coin_timelocklist: coin.timelocklist
                                    coin_timelockbase: coin.timelockbase
                                    coin_timelockCount: coin.timelockCount
                                    coin_timelocked: coin.timeLocked
                                    onCoinViewCheck: toggleOutpoints([_selLoader.outpoint])
                                }
                            }
                        }
                    }
                }
            }
            QListView {
                id: _listView
                visible: !reuseMode
                anchors {
                    left: parent.left
                    leftMargin: -24
                }
                width: popupWidth - 24
                height: 456 - 24 + 32
                clip: true
                model: transactionInfo.manualCoins
                interactive: true
                ScrollBar.vertical: QScrollBar { }
                delegate: QSingleCoinDetailDelegate {
                    width: _listView.width - 8  // leave room for QScrollBar (8px)
                    amount: utxo_amount
                    currency: qsTr("%1").arg(RoomWalletData.unitValue)
                    amount_currency: utxo_amount_currency
                    blocktime: utxo_blocktime
                    coin_tags: utxo_coin_tags
                    coin_note: utxo_memo
                    checked: utxo_selected
                    isLocked: utxo_coin_is_locked
                    isScheduled: utxo_coin_is_scheduled
                    isChange: utxo_coin_is_change
                    isReused: utxo_coin_is_reused
                    visible: isFilter ? utxo_selected : utxo_coin_visible
                    outgoing_label: utxo_outgoing_label
                    outgoing_color: utxo_outgoing_color
                    allowRightClick: false
                    coin_timelocklist: utxo_coin_timelocklist
                    coin_timelockbase: utxo_coin_timelockbase
                    coin_timelockCount: utxo_coin_timelockCount
                    coin_timelocked: utxo_coin_timeLocked
                    onCoinViewCheck : {
                        isEnabled = true
                        utxo_selected = !utxo_selected
                    }
                }
            }
        }
    }
    Timer {
        id: _submitGuard
        interval: 2500
        onTriggered: submitting = false
    }
    isShowLine: true
    onPrevClicked: _content.closeClicked()
    bottomRight: Row {
        spacing: 8
        QTextButton {
            id: _createTxBtn
            width: 166
            height: 48
            label.text: STR.STR_QML_1499
            label.font.pixelSize: 16
            type: eTypeB
            enabled: !submitting && (isEnabled || reuseMode) && !!transactionInfo.manualCoins && transactionInfo.manualCoins.selectedCount > 0
            onButtonClicked: {
                submitting = true
                _submitGuard.restart()
                if (transactionInfo.manualCoins.selectedLockedCount > 0) {
                    _confirm.action = function(){
                        walletInfo.requestSyncSelectCoinForMakeTransaction({type:"request-unlock-coins-selected-for-transaction"})
                        var input = {
                            type: "use-selected-coins-create-transaction",
                            consolidate: reuseMode
                        }
                        QMLHandle.sendEvent(EVT.EVT_COIN_DETAILS_CONTROL_ENTER, input)
                    }
                    _confirm.open()
                } else {
                    var input = {
                        type: "use-selected-coins-create-transaction",
                            consolidate: reuseMode
                    }
                    QMLHandle.sendEvent(EVT.EVT_COIN_DETAILS_CONTROL_ENTER, input)
                }
            }
        }
    }

    QConfirmYesNoPopup {
        id: _confirm
        title: STR.STR_QML_334
        property var action
        contentText: STR.STR_QML_1486
        onConfirmNo: close()
        onConfirmYes: {
            close()
            if(action) {
                action()
            }
        }
    }
}
