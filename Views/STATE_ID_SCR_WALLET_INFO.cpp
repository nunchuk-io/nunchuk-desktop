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
#include "core/common/AppCursor.h"
#include "STATE_ID_SCR_WALLET_INFO.h"
#include "QEventProcessor.h"
#include "Models/AppModel.h"
#include "Models/SingleSignerModel.h"
#include "Models/WalletModel.h"
#include "bridgeifaces.h"
#include "localization/STR_CPP.h"
#include "Chats/matrixbrigde.h"
#include "Chats/ClientController.h"
#include "Servers/Draco.h"
#include "ServiceSetting.h"
#include "Premiums/QWalletServicesTag.h"
#include "features/wallets/usecases/DeleteWalletUseCase.h"
#include <QApplication>
#include <QCursor>

void SCR_WALLET_INFO_Entry(QVariant msg) {
    AppModel::instance()->setQrExported(QStringList());
    if(AppModel::instance()->walletInfo() && AppModel::instance()->walletInfo()->isSharedWallet() && AppModel::instance()->walletInfo()->singleSignersAssigned()){
        if(AppModel::instance()->walletInfo()->singleSignersAssigned()->needSyncNunchukEmail()){
            AppModel::instance()->walletInfo()->syncCollabKeyname();
        }
    }
}

void SCR_WALLET_INFO_Exit(QVariant msg) {

}

void EVT_WALLET_INFO_EDIT_NAME_HANDLER(QVariant msg) {
    QString name        = msg.toMap().value("name").toString();
    QString description = msg.toMap().value("description").toString();
    DBG_INFO << name << description;
    if (auto w = AppModel::instance()->walletInfo()) {
        bridge::nunchukUpdateWallet(w->walletId(), name, description);
    }
}

static void removeDeletedWallet(const QString &wallet_id) {
    QWarningMessage msgwarning;
    bool ret = bridge::nunchukDeleteWallet(wallet_id, msgwarning);
    if (ret && (int)EWARNING::WarningType::NONE_MSG == msgwarning.type()) {
        AppModel::instance()->removeWallet(wallet_id);
        AppSetting::instance()->deleteWalletCached(wallet_id);
        AppSetting::instance()->deleteSortCoinByAge(wallet_id);
        QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_BACK_REQUEST);
        AppModel::instance()->setWalletListCurrentIndex(0);
    } else {
        AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type());
    }
}

void deleteDeprecatedWallet(const QString &wallet_id) {
    const QString type = ServiceSetting::instance()->servicesTagPtr()->reqiredSignaturesJs()["type"].toString();
    DBG_INFO << wallet_id << "required signature type:" << type;
    if (type == "SECURITY_QUESTION") {
        return;
    }
    if (type != "NONE") {
        AppModel::instance()->showToast(-1, STR_CPP_141, EWARNING::WarningType::EXCEPTION_MSG);
        return;
    }
    QWalletPtr wallet = AppModel::instance()->walletListPtr()->getWalletById(wallet_id);
    if (!wallet) {
        return;
    }
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    const bool deleted = wallet->DeleteAssistedWallet();
    qApp->restoreOverrideCursor();
    if (deleted) {
        removeDeletedWallet(wallet_id);
    }
}

void deleteClaimedWallet(const QString &wallet_id) {
    features::wallets::usecases::DeleteWalletInput input;
    input.wallet_id = wallet_id;
    input.group_id = "";
    input.isClaimed = true;
    features::wallets::usecases::DeleteWalletUseCase deleteWalletUseCase;
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    auto result = deleteWalletUseCase.execute(input);
    qApp->restoreOverrideCursor();
    if (!result.isSuccess()) {
        QString error = result.error().trimmed();
        AppModel::instance()->showToast(-1, error.isEmpty() ? STR_CPP_111 : error, EWARNING::WarningType::EXCEPTION_MSG);
        return;
    }
    removeDeletedWallet(wallet_id);
}

void EVT_WALLET_INFO_REMOVE_HANDLER(QVariant msg) {
    Wallet *wallet = msg.value<Wallet*>();
    if(wallet){
        QString wallet_id = wallet->walletId();
        if (wallet->isDeleting()) {
            // Store wallet_id before sync call - the wallet pointer may become invalid
            // during nested event loop in secQuesAnswer()
            if (ServiceSetting::instance()->servicesTagPtr()->secQuesAnswer()) {
                // Re-fetch wallet pointer after sync call as the original may be invalid
                QWalletPtr walletPtr = AppModel::instance()->walletListPtr()->getWalletById(wallet_id);
                if (walletPtr && walletPtr->DeleteAssistedWallet()) {
                    QWarningMessage msgwarning;
                    bool ret = bridge::nunchukDeleteWallet(wallet_id, msgwarning);
                    if(ret && (int)EWARNING::WarningType::NONE_MSG == msgwarning.type()) {
                        AppModel::instance()->removeWallet(wallet_id);
                        AppSetting::instance()->deleteWalletCached(wallet_id);
                        AppSetting::instance()->deleteSortCoinByAge(wallet_id);

                        QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_BACK_REQUEST);
                        AppModel::instance()->setWalletListCurrentIndex(0);
                    }
                    else {
                        AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
                    }
                }
            }
        }
        else {
            bool needPassword = !wallet->isSandboxWallet() && (wallet->isAssistedWallet() || wallet->isClaimed() || wallet->isRemovableDeprecatedWallet());
            DBG_INFO << "DELETE_WALLET_ID:" << wallet_id << wallet->slugs() << 
            wallet->isAssistedWallet() << wallet->isClaimed() << wallet->isSandboxWallet() << "needPassword: " << needPassword;
            if (needPassword) {
                QMap<QString, QVariant> data;
                data["state_id"] = E::STATE_ID_SCR_WALLET_INFO;
                data["wallet_id"] = wallet->walletId();
                QEventProcessor::instance()->sendEvent(E::EVT_REENTER_YOUR_PASSWORD_REQUEST, data);
            }
            else {
                bool is_shared_wallet = wallet->isSharedWallet();
                QWarningMessage msgwarning;
                bool ret = bridge::nunchukDeleteWallet(wallet_id, msgwarning);
                if(ret && (int)EWARNING::WarningType::NONE_MSG == msgwarning.type()) {
                    AppModel::instance()->removeWallet(wallet_id);
                    QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_BACK_REQUEST);
                    AppModel::instance()->setWalletListCurrentIndex(0);
                    if(is_shared_wallet){
                        QString roomId = CLIENT_INSTANCE->rooms()->getRoomIdByWalletId(wallet_id);
                        int index = CLIENT_INSTANCE->rooms()->getIndex(roomId);
                        if(index >= 0){
                            ClientController::instance()->leaveRoom(index);
                        }
                    }
                }
                else {
                    AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
                }
            }
        }
    }
}

void EVT_WALLET_INFO_BACK_REQUEST_HANDLER(QVariant msg) {

}

void EVT_WALLET_INFO_UTXOS_REQUEST_HANDLER(QVariant msg) {
    AppModel::instance()->walletInfo()->RequestGetCoins();
}

void EVT_WALLET_INFO_CHANGE_ADDRESS_REQUEST_HANDLER(QVariant msg) {

}

void EVT_WALLET_INFO_EXPORT_WALLET_REQUEST_HANDLER(QVariant msg) {

}

void EVT_WALLET_INFO_MASTER_SIGNER_INFO_REQUEST_HANDLER(QVariant msg) {
}

void EVT_WALLET_INFO_REMOTE_SIGNER_INFO_REQUEST_HANDLER(QVariant msg) {
}

void EVT_WALLET_INFO_EXPORT_DB_HANDLER(QVariant msg) {
    
}

void EVT_WALLET_INFO_EXPORT_CSV_HANDLER(QVariant msg) {
    
}

void EVT_WALLET_INFO_EXPORT_DESCRIPTOR_HANDLER(QVariant msg) {
    
}

void EVT_WALLET_INFO_EXPORT_COLDCARD_HANDLER(QVariant msg) {
    
}

void EVT_WALLET_INFO_SIGNER_INFO_REQUEST_HANDLER(QVariant msg) {

    QString requestType = msg.toMap().value("requestType").toString();
    if(qUtils::strCompare("signerInfo", requestType)){
        int index = msg.toMap().value("requestData").toInt();
        if((index >= 0) && AppModel::instance()->walletInfo() && AppModel::instance()->walletInfo()->singleSignersAssigned() ){
            QSingleSignerPtr it = AppModel::instance()->walletInfo()->singleSignersAssigned()->getSingleSignerByIndex(index);
            if(it)
            {
                AppModel::instance()->setSingleSignerInfo(it);
                if((int)ENUNCHUCK::SignerType::AIRGAP == it.data()->signerType()){
                    AppModel::instance()->setWalletsUsingSigner(AppModel::instance()->walletList()->walletListByFingerPrint(it.data()->masterFingerPrint()));
                    QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_REMOTE_SIGNER_INFO_REQUEST);
                }
                else{
                    if(AppModel::instance()->masterSignerList()){
                        QMasterSignerPtr localsigner = AppModel::instance()->masterSignerList()->getMasterSignerById(it.data()->masterSignerId());
                        if(localsigner){
                            AppModel::instance()->setMasterSignerInfo(localsigner);
                            AppModel::instance()->setWalletsUsingSigner(AppModel::instance()->walletList()->walletListByMasterSigner(it.data()->masterSignerId()));
                            QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_MASTER_SIGNER_INFO_REQUEST);
                        }
                        else{
                            AppModel::instance()->setWalletsUsingSigner(AppModel::instance()->walletList()->walletListByFingerPrint(it.data()->masterFingerPrint()));
                            QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_REMOTE_SIGNER_INFO_REQUEST);
                        }
                    }
                }
            }
        }
    }
    else if(qUtils::strCompare("viewPolicies", requestType)){
        QString wallet_id = msg.toMap().value("requestData").toString();
        DBG_INFO << wallet_id << "REQUEST POLICES";
        QEventProcessor::instance()->sendEvent(E::EVT_GOTO_SERVICE_SETTING_TAB, 7);
    }
    else {
        DBG_INFO << msg;
    }
}

void EVT_WALLET_INFO_EDIT_DESCRIPTION_HANDLER(QVariant msg) {
    if(AppModel::instance()->walletInfo() && AppModel::instance()->walletList()){
        QString name        = msg.toMap().value("name").toString();
        QString description = msg.toMap().value("description").toString();

        bridge::nunchukUpdateWallet(AppModel::instance()->walletInfo()->walletId(), name, description);
        AppModel::instance()->walletList()->updateDescription(AppModel::instance()->walletInfo()->walletId(), description);
    }
}

void EVT_WALLET_INFO_EXPORT_QRCODE_HANDLER(QVariant msg) {
    AppModel::instance()->setQrExported(QStringList());
    if(AppModel::instance()->walletInfo()){
        QString qrtype = msg.toMap().value("qrtype").toString();;
        DBG_INFO << qrtype;
        QWarningMessage msgwarning;
        if(qUtils::strCompare(qrtype, "BC-UR2-QR")){ // Seedhammer
            QStringList qrtags = bridge::nunchukExportBCR2020010Wallet(AppModel::instance()->walletInfo()->walletId(), msgwarning);
            if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type() && !qrtags.isEmpty()){
                AppModel::instance()->setQrExported(qrtags);
            }
            else{
                AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
            }
        }
        else if(qUtils::strCompare(qrtype, "BC-UR2-QR-Legacy")){ //Keystone, Passport, SeedSigner, Jade
            QStringList qrtags = bridge::nunchukExportKeystoneWallet(AppModel::instance()->walletInfo()->walletId(), msgwarning);
            if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type() && !qrtags.isEmpty()){
                AppModel::instance()->setQrExported(qrtags);
            }
            else{
                AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
            }
        }
        else { // if(qUtils::strCompare(qrtype, "BBQR-Coldcard")){ //Keystone, Passport, SeedSigner, Jade
            QStringList qrtags = qUtils::ExportBBQRWallet(AppModel::instance()->walletInfo()->nunchukWallet(), msgwarning);
            if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type() && !qrtags.isEmpty()){
                AppModel::instance()->setQrExported(qrtags);
            }
            else{
                AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
            }
        }
    }
}

void EVT_WALLET_INFO_IMPORT_PSBT_HANDLER(QVariant msg) {
    QString file_path = qUtils::QGetFilePath(msg.toString());
    QWalletPtr wallet = AppModel::instance()->walletInfoPtr();
    if (file_path != "" && wallet){
        QString wallet_id = wallet->walletId();
        QWarningMessage msgwarning;
        QTransactionPtr trans = bridge::nunchukImportTransaction(wallet_id, file_path, msgwarning);
        if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type()){
            if(trans){
                AppModel::instance()->setTransactionInfo(trans);
                wallet.data()->CreateAsisstedTxs(trans.data()->txid(), trans.data()->psbt(), trans.data()->memo());
                AppModel::instance()->requestSyncWalletDb(wallet_id);
                QEventProcessor::instance()->sendEvent(E::EVT_WALLET_INFO_BACK_REQUEST);
                AppModel::instance()->showToast(0, STR_CPP_091, EWARNING::WarningType::SUCCESS_MSG);
            }
        }
        else{
            AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
        }
    }
}

void EVT_WALLET_INFO_REFRESH_WALLET_REQUEST_HANDLER(QVariant msg) {
    DBG_INFO << msg;
    QString wallet_id = msg.toString();
    QWarningMessage message;
    bridge::ForceRefreshWallet(wallet_id,message);
}

void EVT_WALLET_INFO_GAP_LIMIT_REQUEST_HANDLER(QVariant msg)
{
    if (AppModel::instance()->walletInfo()){
        QString wallet_id = AppModel::instance()->walletInfo()->walletId();
        uint gap_limit = msg.toUInt();
        bridge::nunchukUpdateWalletGapLimit(wallet_id, gap_limit);
        AppModel::instance()->walletInfo()->setWalletGapLimit(gap_limit);
    }
}
