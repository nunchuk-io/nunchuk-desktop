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
import "../../../../Components/origins"
import "../../../../Components/customizes"
import "../../../../Components/customizes/Signers"
import "../../../../Components/customizes/Chats"
import "../../../../Components/customizes/Texts"
import "../../../../Components/customizes/Buttons"
import "../../../../../localization/STR_QML.js" as STR

Item {
    property alias signerData: dataSingle
    property int actionWidth: 0
    property bool showDerivationPath: false
    QSingleSignerData {
        id: dataSingle
    }

    Row {
        anchors.fill: parent
        spacing: 4
        QIcon {
            iconSize: 20
            source: "qrc:/Images/Images/key-dark.svg"
            anchors {
                top: parent.top
                topMargin: 8
            }
        }
        Column {
            id: column
            anchors{ 
                top: parent.top
                topMargin: 8
            }
            width: parent.width
            spacing: 2
            Row {
                width: parent.width
                height: 20
                spacing: 4
                QLato {
                    id: firstLineText
                    width: paintedWidth
                    height: 20
                    text: miniscript.firstLine
                    font.weight: Font.Normal
                    horizontalAlignment: Text.AlignLeft
                    verticalAlignment: Text.AlignVCenter
                }
                QLato {
                    width: (actionWidth > 0 || nfcBadge.visible) ? Math.max(0, Math.min(implicitWidth, column.width - 24 - firstLineText.paintedWidth - 4 - (actionWidth > 0 ? actionWidth + 8 : 36) - (nfcBadge.visible ? nfcBadge.width + 4 : 0))) : implicitWidth
                    elide: width < implicitWidth ? Text.ElideRight : Text.ElideNone
                    height: 20
                    text: {
                        if(miniscript.keyObj !== null && miniscript.keyObj !== undefined) {
                            return miniscript.keyObj.singleSigner_name
                        } else if (miniscript.key !== "") {
                            return qsTr("Key %1").arg(miniscript.key)
                        } else {
                            return qsTr("Unknown Key")
                        }                        
                    }
                    font.weight: Font.Normal
                    horizontalAlignment: Text.AlignLeft
                    verticalAlignment: Text.AlignVCenter
                }
                Rectangle {
                    id: nfcBadge
                    width: nfcText.width + 10
                    height: 16
                    radius: 8
                    color: "#EAEAEA"
                    anchors.verticalCenter: parent.verticalCenter
                    visible: (miniscript.keyObj !== null) && (miniscript.keyObj !== undefined)
                             && [NUNCHUCKTYPE.NFC, NUNCHUCKTYPE.COLDCARD_NFC, NUNCHUCKTYPE.SATOCHIP_NFC, NUNCHUCKTYPE.PORTAL_NFC].indexOf(miniscript.keyObj.single_signer_type) >= 0
                    QLato {
                        id: nfcText
                        anchors.centerIn: parent
                        text: "NFC"
                        font.pixelSize: 10
                        font.weight: Font.Bold
                    }
                }
            }
        
            QLato {
                width: parent.width
                visible: (miniscript.keyObj !== null) && (miniscript.keyObj !== undefined) && (miniscript.keyObj.single_signer_type !== NUNCHUCKTYPE.SERVER) && (miniscript.keyObj.single_signer_type !== NUNCHUCKTYPE.PLATFORM)
                text: {
                    if (miniscript.keyObj.single_signer_device_cardid !== "") {
                        var card_id_text = miniscript.keyObj.single_signer_device_cardid
                        var textR = card_id_text.substring(card_id_text.length - 5, card_id_text.length).toUpperCase()
                        return "Card ID: ••" + textR
                    } else {
                        "XFP: " + miniscript.keyObj.singleSigner_masterFingerPrint
                    }
                }
                horizontalAlignment: Text.AlignLeft
                verticalAlignment: Text.AlignVCenter
                font.capitalization: Font.AllUppercase
                font.pixelSize: 12
            }
            QLato {
                width: parent.width
                visible: showDerivationPath
                text: showDerivationPath ? qsTr("BIP32 path: %1").arg(miniscript.keyObj.singleSigner_derivationPath) : ""
                color: "#757575"
                horizontalAlignment: Text.AlignLeft
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: 12
            }
            QLato {
                height: 16
                visible: (is_cosigning || serverkeyMessage !== "") && (signerType === NUNCHUCKTYPE.SERVER)
                font.pixelSize: 12
                color: "#A66800"
                text:  is_cosigning ? STR.STR_QML_1002 : serverkeyMessage
            }
            QLato {
                height: 16
                visible: (text !== "") && (signerType === NUNCHUCKTYPE.PLATFORM)
                font.pixelSize: 12
                color: "#A66800"
                text:  platformkeyMessage
            }
        }
    }
}
