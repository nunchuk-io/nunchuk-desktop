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
import QRCodeItem 1.0
import NUNCHUCKTYPE 1.0
import DataPool 1.0
import "../origins"
import "../customizes"
import "../customizes/Texts"
import "../customizes/Buttons"
import "../customizes/QRCodes"
import "../../../localization/STR_QML.js" as STR

Rectangle {
    id: sendDelegateRoot
    width: parent.width
    height: 192
    color: "#F5F5F5"
    radius: 12

    property var inputObject: ({
                                   "toType": "Input", // "Input, Address, Wallet"
                                   "toAddress": "",
                                   "toAddressDisplay": "",
                                   "toAmount": "",
                                   "onCurrency": false
                               })

    property int    itemCount: 0
    property alias  recipientLabel: addressInput.label
    property alias  toAmount: amountInput.textInputted
    property string toAddress: ""
    property string toAddressDisplay: ""
    property alias  enableInput: addressInput.enabled
    property bool   enableInputAmount: true
    property bool   onCurrency: false

    signal qrCodeRequest()
    signal removeItemRequest()
    signal favoriteRequest()
    signal sendAllRemainingRequest()

    function setFavorite(fav) {
        if ((fav.toType === "Address") || (fav.toType === "Wallet")){
            setFavoriteSelected(fav)
        }
        else{
            setFavoriteInput(fav)
        }
    }

    function setFavoriteSelected(cached) {
        inputObject         = cached
        toAddress           = inputObject.toAddress
        toAddressDisplay    = inputObject.toAddressDisplay
        toAmount            = inputObject.toAmount
        onCurrency          = inputObject.onCurrency
        addressInput.input.leftPadding = 44
        closeLoader.sourceComponent = clearfav
        if ((inputObject.toType === "Address")){
            iconLoader.sourceComponent  = iconFavAddr
        }
        else {
            iconLoader.sourceComponent  = iconFavWallet
        }
        enableInput = false
        // Address is pre-resolved from the list → always valid; clear any prior error state.
        addressInput.isValid   = true
        addressInput.showError = false
    }

    function setFavoriteInput(cached) {
        inputObject         = cached
        inputObject.toType  = "Input"
        toAddress           = inputObject.toAddress
        toAddressDisplay    = inputObject.toAddressDisplay
        toAmount            = inputObject.toAmount
        onCurrency          = inputObject.onCurrency
        addressInput.input.leftPadding = 12
        closeLoader.sourceComponent = dropdownfav
        iconLoader.sourceComponent  = null
        enableInput = true
        // Pre-resolved address from favorites (or empty when clearing) → clear any prior error state.
        addressInput.isValid   = true
        addressInput.showError = false
    }

    Column {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 12

        Item {
            width: parent.width
            height: childrenRect.height
            QTextInputBoxTypeB {
                id: addressInput
                label: STR.STR_QML_787
                boxWidth: 693
                boxHeight: 48
                isValid: true
                maxLength: 280
                enabled: (inputObject.toType === "Input")
                disabledColor: "#FFFFFF"
                input.rightPadding: 100
                textInputted: sendDelegateRoot.toAddressDisplay //inputObject.toAddress
                onTextInputtedChanged: {
                    if (!addressInput.enabled){
                        return
                    }
                    if (addressInput.textInputted.length === 0) {
                        addressInput.isValid = true
                        addressInput.showError = false
                        sendDelegateRoot.toAddress = ""
                        return
                    }
                    // Do NOT validate here — toAddress is not yet resolved (set async by
                    // pasteBitcoinURI() after the 50 ms waitPaste timer). Validating
                    // sendDelegateRoot.toAddress at this point always reads "" and would
                    // incorrectly flag every input as invalid. Validation runs in
                    // pasteBitcoinURI() after parsingURI() resolves the final address.
                }
                onTypingFinished: (currentText) => { waitPaste.restart() }
                onPasteKeyRequest: { waitPaste.restart() }

                Timer {
                    id: waitPaste
                    interval: 50
                    running: false
                    repeat: false
                    onTriggered: {
                        addressInput.pasteBitcoinURI()
                    }
                }
                function pasteBitcoinURI() {
                    // Guard: input is disabled when a wallet or saved address is selected from
                    // the dropdown. In that case toAddress is already resolved by setFavoriteSelected();
                    // running pasteBitcoinURI() would pass the display name (e.g. "PersonalWallet")
                    // through parsingURI(), which prepends "bitcoin:" and may extract the name as
                    // the address field, causing isValidAddress() to reject it and clear toAddress.
                    if (!addressInput.enabled) { return }
                    if(addressInput.textInputted !== ""){
                        var uriData = AppModel.walletInfo.parsingURI(addressInput.textInputted)
                        if(uriData.address !== ""){
                            sendDelegateRoot.toAddress      = uriData.address
                            sendDelegateRoot.toAddressDisplay = uriData.address
                            // If the user pasted a full Bitcoin URI, collapse the text box to show
                            // only the extracted address (not the raw URI string).
                            // Guard prevents re-triggering when already clean (plain address typed).
                            if (addressInput.textInputted !== uriData.address) {
                                addressInput.textInputted = uriData.address
                            }
                        }
                        if(uriData.amount !== "" && sendDelegateRoot.enableInputAmount){
                            sendDelegateRoot.onCurrency = false
                            sendDelegateRoot.toAmount = (AppSetting.unit === NUNCHUCKTYPE.SATOSHI) ? String(AppModel.qAmountFromBTC(uriData.amount)) : uriData.amount
                        }

                        // Validate the RESOLVED toAddress, not textInputted.
                        // textInputted may be a raw address, a wallet name, or a favourite
                        // name — parsingURI() normalises all three into toAddress.
                        var valid = AppModel.walletInfo.isValidAddress(sendDelegateRoot.toAddress)
                        addressInput.isValid   = valid
                        addressInput.showError = false   // toast is sufficient; inline error text not used here
                        if (!valid) {
                            AppModel.showToast(-1, STR.STR_QML_1184, EWARNING.ERROR_MSG)
                            sendDelegateRoot.toAddress = ""
                        }
                    }
                }
            }
            QButtonTextLink {
                height: 24
                label: STR.STR_QML_1134
                displayIcon: false
                btnText.font.underline: true
                anchors.top: addressInput.top
                anchors.right: addressInput.right
                visible: itemCount > 1
                onButtonClicked: {
                    removeItemRequest()
                }
            }
            Item {
                width: parent.width
                height: 48
                anchors {
                    top: parent.top
                    topMargin: 25
                }
                Loader {
                    id: closeLoader
                    anchors {
                        verticalCenter: parent.verticalCenter
                        right: parent.right
                        rightMargin: 12
                    }
                    sourceComponent: dropdownfav
                }
                Loader {
                    id: iconLoader
                    anchors {
                        verticalCenter: parent.verticalCenter
                        left: parent.left
                        leftMargin: 12
                    }
                    sourceComponent: null
                }
                QIcon {
                    iconSize: 36
                    id: qricoimport
                    source: "qrc:/Images/Images/QrSendButton.svg"
                    anchors {
                        verticalCenter: parent.verticalCenter
                        right: parent.right
                        rightMargin: 46
                    }
                    transformOrigin: Item.Center
                    scale: qrMouse.pressed ? 0.95 : 1
                    MouseArea {
                        id: qrMouse
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        anchors.fill: parent
                        onClicked: {
                            qrCodeRequest()
                        }
                    }
                }
            }
        }
        Item {
            width: parent.width
            height: childrenRect.height
            enabled: enableInputAmount
            QTextInputBoxTypeB {
                id: amountInput
                label: STR.STR_QML_214
                boxWidth: 693
                boxHeight: 48
                isValid: true
                validator: {
                    if(sendDelegateRoot.onCurrency) {
                        return doubleValidator
                    }
                    else{
                        return (AppSetting.unit === NUNCHUCKTYPE.SATOSHI) ? intvalidator : doubleValidator
                    }
                }
            }
            Row {
                anchors.bottom: amountInput.bottom
                anchors.bottomMargin: 12
                anchors.right: amountInput.right
                anchors.rightMargin: 12
                spacing: 4
                QLato {
                    height: 24
                    anchors.verticalCenter: parent.verticalCenter
                    text: {
                        if(sendDelegateRoot.onCurrency) {
                            return qsTr("%1").arg(AppSetting.currency)
                        }
                        else{
                            return qsTr("%1").arg((AppSetting.unit === NUNCHUCKTYPE.SATOSHI) ? "sat" : "BTC")
                        }
                    }
                    font.weight: Font.Bold
                    font.pixelSize: 16
                    verticalAlignment: Text.AlignVCenter
                }
                QIcon {
                    iconSize: 24
                    anchors.verticalCenter: parent.verticalCenter
                    source: "qrc:/Images/Images/fav_swapt-24px.svg"
                    transformOrigin: Item.Center
                    scale: moneyMouse.pressed ? 0.95 : 1
                    MouseArea {
                        id: moneyMouse
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        anchors.fill: parent
                        onClicked: {
                            sendDelegateRoot.onCurrency = !sendDelegateRoot.onCurrency
                        }
                    }
                }
            }
            QButtonTextLink {
                height: 24
                label: "Send all remaining"
                displayIcon: false
                btnText.font.underline: true
                anchors.top: amountInput.top
                anchors.right: amountInput.right
                onButtonClicked: {
                    sendAllRemainingRequest()
                }
            }
        }
    }
    RegularExpressionValidator { id: intvalidator;      regularExpression: /^[1-9][0-9]*$/ }
    RegularExpressionValidator { id: doubleValidator;   regularExpression: /^(?:0|[1-9][0-9]*)(\.\d{1,8})?$/ }
    Component {
        id: dropdownfav
        QIcon {
            iconSize: 24
            source: "qrc:/Images/Images/arrow_drop_down_24px.svg"
            transformOrigin: Item.Center
            scale: favMouse.pressed ? 0.95 : 1
            MouseArea {
                id: favMouse
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                anchors.fill: parent
                onClicked: {
                    favoriteRequest()
                }
            }
        }
    }
    Component {
        id: clearfav
        QIcon {
            iconSize: 24
            source: "qrc:/Images/Images/fav_close-circle-dark.svg"
            transformOrigin: Item.Center
            scale: favMouse.pressed ? 0.95 : 1
            MouseArea {
                id: favMouse
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                anchors.fill: parent
                onClicked: {
                    var inputObject = ({
                                           "toType": "Input",
                                           "toAddress": "",
                                           "toAddressDisplay": "",
                                           "toAmount": toAmount,
                                           "onCurrency": onCurrency
                                       })
                    setFavoriteInput(inputObject)
                }
            }
        }
    }
    Component {
        id: iconFavAddr
        QIcon {
            iconSize: 24
            source: "qrc:/Images/Images/fav_bookmark_24px.svg"
        }
    }
    Component {
        id: iconFavWallet
        QIcon {
            iconSize: 24
            source: "qrc:/Images/Images/fav_wallet-dark.svg"
        }
    }
}
