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
import "../../../Components/origins"
import "../../../Components/customizes"
import "../../../Components/customizes/Chats"
import "../../../Components/customizes/Texts"
import "../../../Components/customizes/Buttons"
import "../../../../localization/STR_QML.js" as STR

Rectangle {
    width: 350
    height: 480
    radius: 12
    border.color: "#EAEAEA"
    color: "#FFFFFF"
    // OpacityMask removed — same fix as QSendAddressArea.qml.
    // Flickable already has clip: true; border now renders natively.
    property string myRole: ""
    property var transactionInfo
    signal addrToVerify(var addr)
    signal newMemoNotify(var newMemo)
    Flickable {
        anchors.fill: parent
        flickableDirection: Flickable.VerticalFlick
        clip: true
        interactive: contentHeight > height
        contentHeight: contentDisp.height
        ScrollBar.vertical: QScrollBar { }
        Column {
            id: contentDisp
            width: parent.width - 8
            spacing: 12
            anchors.horizontalCenter: parent.horizontalCenter
            QSendToAddressBlock {
                id: sendToAddress
                useMouseArea: true
                anchors.horizontalCenter: parent.horizontalCenter
                onAddressClicked: (addr) => {
                    addrToVerify(addr)
                }
            }
            QChangeAddressBlock {
                id: changeAddress
                visible: transactionInfo.hasChange
                anchors.horizontalCenter: parent.horizontalCenter
            }
            QTransactionNoteBlock {
                id: transationNote
                onMemoNotify: (newMemo) => {
                    newMemoNotify(newMemo)
                }
            }
            QSignaturesBlock {
                id: signatures
                visible: (transactionInfo.status === NUNCHUCKTYPE.PENDING_SIGNATURES)
                         && transactionInfo.m > 0
                         && !transactionInfo.isScriptPath
                anchors.horizontalCenter: parent.horizontalCenter
                pendingSignature: visible ? transactionInfo.pendingSignatures : 0
            }
        }
    }
}
