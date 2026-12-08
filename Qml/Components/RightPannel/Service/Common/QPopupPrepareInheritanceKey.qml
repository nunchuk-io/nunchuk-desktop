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
import Qt.labs.platform 1.1
import HMIEVENTS 1.0
import EWARNING 1.0
import NUNCHUCKTYPE 1.0
import DataPool 1.0
import "./../../../origins"
import "./../../../customizes"
import "./../../../customizes/Buttons"
import "./../../../customizes/Popups"
import "./../../../customizes/services"
import "./../../../customizes/Texts"
import "../../../RightPannel/Service/Common"
import "../../../../Screens/OnlineMode/SetupWallets"
import "../../../../Screens/OnlineMode/SetupWallets/TimeLocks"
import "../../../../Screens/OnlineMode/AddHardwareKeys"
import "../../../../../localization/STR_QML.js" as STR

QPopupOverlayScreen {
    id: _infoPopup
    signal nextClicked()
    property int inheritance_key_count: 0
    property bool isKeyHolderLimited: false
    property bool isMiniscript: true
    QScreenStateFlow {
        id: stateScreen
    }

    property var map_flow: [
        { screen: "your-plan-requires-two-inheritance-keys",  screen_component: your_plan_requires_two_inheritance_keys },
        { screen: "prepare-inheritance-key",                  screen_component: prepare_inheritance_key },
        { screen: "recover-inheritance-key",                  screen_component: recover_inheritance_key },
        { screen: "restore-seed-phrase-to-hardware-device",   screen_component: restore_seed_phrase_to_hardware_device },
        { screen: "your-plan-requires-two-inheritance-keys-added-one",  screen_component: your_plan_requires_two_inheritance_keys_added_one },
        { screen: "recover-an-existing-seed",               screen_component: _recoverAnExistingSeed },
        { screen: "choose-key-count",                       screen_component: _chooseKeyCount },
        { screen: "safety-notice",                          screen_component: _safetyNotice },
        { screen: "separate-devices",                       screen_component: _separateDevices },
    ]
    property var keyCounts: []
    property string noticeType: ""
    function showNotices() {
        return ServiceSetting.servicesTag.usesClaimKeyCounts()
    }
    function openNotice(type) {
        _infoPopup.noticeType = type
        stateScreen.setScreenFlow("safety-notice")
    }
    function onChainChooseCount(counts) {
        _infoPopup.keyCounts = counts
        stateScreen.setScreenFlow("choose-key-count")
        _infoPopup.open()
    }

    content: {
        var itemScreen = map_flow.find(function(e) {if (e.screen === stateScreen.screenFlow) return true; else return false})
        if (itemScreen) {
            return itemScreen.screen_component
        } else {
            _infoPopup.close()
            return null
        }
    }

    function onChainClaimSecond(inheritance_key_count) {
        _infoPopup.inheritance_key_count = inheritance_key_count
        stateScreen.setScreenFlow("your-plan-requires-two-inheritance-keys-added-one")
        _infoPopup.open()
    }

    function onChainClaim(inheritance_key_count) {
        _infoPopup.inheritance_key_count = inheritance_key_count
        if (inheritance_key_count == 1) {
            stateScreen.setScreenFlow("prepare-inheritance-key")
        } else if (ServiceSetting.servicesTag.showSeparateDevices(inheritance_key_count)) {
            stateScreen.setScreenFlow("separate-devices")
        } else {
            stateScreen.setScreenFlow("your-plan-requires-two-inheritance-keys")
        }
        _infoPopup.open()
    }

    Component {
        id: your_plan_requires_two_inheritance_keys
        QYourPlanRequiresTwoInheritanceKeys { 
            onCloseClicked: _infoPopup.close()
            onPrevClicked: {
                if (stateScreen.screenFlowStack.length > 1) {
                    stateScreen.backScreen()
                } else {
                    _infoPopup.close()
                }
            }
            onNextClicked: {
                stateScreen.setScreenFlow("prepare-inheritance-key")
            }
        }
    }

    Component {
        id: prepare_inheritance_key
        QPrepareInheritanceKey { 
            onCloseClicked: _infoPopup.close()
            onPrevClicked: stateScreen.backScreen()
            onNextClicked: {
                if (key_option === "hardware-device") {
                    if (_infoPopup.showNotices()) {
                        _infoPopup.openNotice("use-device")
                    } else {
                        _hardwareAddKey.isInheritance = true
                        _hardwareAddKey.open()
                    }
                } else {
                    stateScreen.setScreenFlow("recover-inheritance-key")
                }
            }
        }
    }

    Component {
        id: recover_inheritance_key
        QRecoverInheritanceKey { 
            onCloseClicked: _infoPopup.close()
            onPrevClicked: stateScreen.backScreen()
            onNextClicked: {
                if (key_option === "hardware-device") {
                    if (_infoPopup.showNotices()) {
                        _infoPopup.openNotice("recover-key")
                    } else {
                        stateScreen.setScreenFlow("restore-seed-phrase-to-hardware-device")
                    }
                } else if (_infoPopup.showNotices()) {
                    _infoPopup.openNotice("enter-seed")
                } else {
                    stateScreen.setScreenFlow("recover-an-existing-seed")
                }                
            }
        }
    }

    Component {
        id: restore_seed_phrase_to_hardware_device
        QRestoreSeedPhraseToHardwareDevice {
            onCloseClicked: _infoPopup.close()
            onPrevClicked: stateScreen.backScreen()
            onNextClicked: {
                _hardwareAddKey.isInheritance = true
                _hardwareAddKey.open()
            }
        }
    }

    Component {
        id: your_plan_requires_two_inheritance_keys_added_one
        QYourPlanRequiresTwoInheritanceKeysAddedOne { 
            onCloseClicked: _infoPopup.close()
            onPrevClicked: stateScreen.backScreen()
            onNextClicked: {
                stateScreen.setScreenFlow("prepare-inheritance-key")
            }
        }
    }

    Component {
        id: _recoverAnExistingSeed
        QRecoverAnExistingSeed {            
            onCloseClicked: _infoPopup.close()
            onPrevClicked: stateScreen.backScreen()
            onNextClicked: {
                _infoPopup.close()
            }
        }
    }

    Component {
        id: _chooseKeyCount
        QClaimChooseKeyCount {
            counts: _infoPopup.keyCounts
            onCloseClicked: _infoPopup.close()
            onPrevClicked: _infoPopup.close()
            onNextClicked: {
                ServiceSetting.servicesTag.setClaimKeyCount(selectedCount)
                _infoPopup.inheritance_key_count = selectedCount
                if (selectedCount <= 1) {
                    stateScreen.setScreenFlow("prepare-inheritance-key")
                } else if (ServiceSetting.servicesTag.showSeparateDevices(selectedCount)) {
                    stateScreen.setScreenFlow("separate-devices")
                } else {
                    stateScreen.setScreenFlow("your-plan-requires-two-inheritance-keys")
                }
            }
        }
    }

    Component {
        id: _separateDevices
        QClaimSeparateDevices {
            keyCount: _infoPopup.inheritance_key_count
            onCloseClicked: _infoPopup.close()
            onPrevClicked: {
                if (stateScreen.screenFlowStack.length > 1) stateScreen.backScreen()
                else _infoPopup.close()
            }
            onNextClicked: stateScreen.setScreenFlow("your-plan-requires-two-inheritance-keys")
        }
    }

    Component {
        id: _safetyNotice
        QClaimSafetyNotice {
            noticeType: _infoPopup.noticeType
            onCloseClicked: _infoPopup.close()
            onPrevClicked: stateScreen.backScreen()
            onNextClicked: {
                if (_infoPopup.noticeType === "recover-key") {
                    stateScreen.setScreenFlow("restore-seed-phrase-to-hardware-device")
                } else if (_infoPopup.noticeType === "enter-seed") {
                    stateScreen.setScreenFlow("recover-an-existing-seed")
                } else {
                    _hardwareAddKey.isInheritance = true
                    _hardwareAddKey.open()
                }
            }
        }
    }

    readonly property var usbClaimTags: ["JADE", "COLDCARD", "LEDGER", "TREZOR", "BITBOX"]
    readonly property var usbOnlyClaimTags: ["LEDGER", "TREZOR", "BITBOX"]
    readonly property var deviceNames: ({ "JADE": "Jade", "COLDCARD": "COLDCARD", "LEDGER": "Ledger", "TREZOR": "Trezor",
                                          "BITBOX": "BitBox", "KEYSTONE": "Keystone", "PASSPORT": "Passport", "SEEDSIGNER": "SeedSigner", "SATOCHIP": "Satochip" })
    function openAccountRequired() {
        var pending = ServiceSetting.servicesTag.claimPendingAccount()
        var tag = pending.tag !== undefined ? pending.tag : ""
        if (_infoPopup.usbOnlyClaimTags.indexOf(tag) >= 0) {
            ServiceSetting.requestSignerInitialClaimSetup(tag)
            ServiceSetting.requestStartAddHardwareKey(tag)
            return
        }
        var device = _infoPopup.deviceNames[tag] !== undefined ? _infoPopup.deviceNames[tag] : (pending.name !== undefined && pending.name !== "" ? pending.name : tag)
        _accountRequired.deviceTag = tag
        _accountRequired.title = STR.STR_QML_2560.arg(pending.account).arg(device)
        _accountRequired.contentText = STR.STR_QML_2561.arg(device).arg(pending.account)
        _accountRequired.open()
    }

    QPopupInfoTwoButtons {
        id: _accountRequired
        property string deviceTag: ""
        isVertical: true
        labels: [STR.STR_QML_2562, STR.STR_QML_035]
        funcs: [
            function() {
                _accountRequired.close()
                if (_infoPopup.usbClaimTags.indexOf(_accountRequired.deviceTag) >= 0) {
                    ServiceSetting.requestSignerInitialClaimSetup(_accountRequired.deviceTag)
                    ServiceSetting.requestStartAddHardwareKey(_accountRequired.deviceTag)
                } else {
                    _hardwareAddKey.isInheritance = true
                    _hardwareAddKey.open()
                }
            },
            function() {
                _accountRequired.close()
            }
        ]
    }

    QPopupHardwareAddKey {
        id: _hardwareAddKey
        titleText: STR.STR_QML_2050 + "\n\n" + STR.STR_QML_2051
        supportWarning: false
        isKeyHolderLimited: _infoPopup.isKeyHolderLimited
        isMiniscript: _infoPopup.isMiniscript
        onNextClicked: {
            _hardwareAddKey.close()
            _checkFirmware.hadwareTag = hardware
            _checkFirmware.open()
        }
    }

    QPopupCheckYourFirmware {
        id: _checkFirmware
        onNextClicked: {
            _infoPopup.close()
            _checkFirmware.close()
            ServiceSetting.requestSignerInitialClaimSetup(hadwareTag)
            ServiceSetting.requestStartAddHardwareKey(hadwareTag)
        }
    }

    QPopupInfoTwoButtons {
        id: _info
        signal yesClicked()
        title: STR.STR_QML_661
        labels: [STR.STR_QML_433,STR.STR_QML_432]
        funcs: [
            function() { yesClicked() },
            function() {}
        ]
    }
    Connections {
        target: AppModel
        function onNotifySignerExist(isSoftware, fingerPrint) {
            showPopupInfo(isSoftware, fingerPrint)
        }
    }
    function showPopupInfo(isSoftware, fingerPrint){
        if (isSoftware) {
            _info.contentText = STR.STR_QML_1283.arg(fingerPrint.toUpperCase())
            _info.contentTextTwo = STR.STR_QML_1284
            _info.open()
        }
        else {
            _info.contentText = STR.STR_QML_1283.arg(fingerPrint.toUpperCase())
            _info.contentTextTwo = ""
            _info.open()
        }
    }

    Connections {
        target: ServiceSetting.servicesTag
        function onResultClaimInheritanceAlert(result) {
            if (result === "CLAIM_INHERITANCE_SECOND_KEY") {
                _infoPopup.onChainClaimSecond(inheritance_key_count)
            } else if (result === "CLAIM_INHERITANCE_ACCOUNT_REQUIRED") {
                _infoPopup.openAccountRequired()
            } else if (result === "CLAIM_INHERITANCE_MORE_KEY") {
                stateScreen.setScreenFlow("prepare-inheritance-key")
                _infoPopup.open()
            } else if (result === "CLAIM_INHERITANCE_PLAN_RESULT_SUCCESS") {
                _infoPopup.close()
            }
        }
    }
}
