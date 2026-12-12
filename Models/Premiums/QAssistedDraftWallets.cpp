#include "core/common/AppCursor.h"
#include "QAssistedDraftWallets.h"
#include "AppModel.h"
#include "Premiums/QGroupWalletDummyTx.h"
#include "Premiums/QGroupWallets.h"
#include "Premiums/QUserWalletDummyTx.h"
#include "Premiums/QWalletManagement.h"
#include "Premiums/QWalletServicesTag.h"
#include "Servers/Byzantine.h"
#include "Servers/Draco.h"
#include "ServiceSetting.h"
#include "Signers/QSignerManagement.h"
#include "ViewsEnums.h"
#include "localization/STR_CPP.h"
#include "nunchuckiface.h"
#include <QJsonDocument>
#include <QQmlEngine>
#include "Premiums/QGroupWallets.h"
#include "Premiums/QUserWallets.h"

const QMap<Key, StructAddHardware> map_keys = {
    {Key::ADD_LEDGER, {"LEDGER", "ledger", STR_CPP_122, STR_CPP_121, 124}},
    {Key::ADD_TREZOR, {"TREZOR", "trezor", STR_CPP_124, STR_CPP_123, 124}},
    {Key::ADD_COLDCARD, {"COLDCARD", "coldcard", STR_CPP_126, STR_CPP_125, 152}},
    {Key::ADD_BITBOX, {"BITBOX", "bitbox02", STR_CPP_128, STR_CPP_127, 124}},
    {Key::ADD_JADE, {"JADE", "jade", STR_CPP_133, STR_CPP_132, 152}},
    // KEEPKEY: assumed Trezor-like protocol, timeout copied from Trezor (unconfirmed).
    {Key::ADD_KEEPKEY, {"KEEPKEY", "keepkey", STR_CPP_135, STR_CPP_134, 124}},
};

namespace {

inline QString titleCase(QString str) {
    if (str.length() == 0)
        return "";
    QString tmp = str;
    // if you want to ensure all other letters are lowercase:
    tmp = tmp.toLower();
    tmp[0] = str[0].toUpper();
    return tmp;
}
} // namespace
static void clearWaitCursor() {
    while (qApp->overrideCursor()) {
        qApp->restoreOverrideCursor();
    }
}

QAssistedDraftWallets::QAssistedDraftWallets(int mode)
    : QSwitchAPI(mode), mRefreshDeviceList(QDeviceListModelPtr(new DeviceListModel())),
      m_availableSignerListPtr(QSingleSignerListModelPtr(new SingleSignerListModel())) {
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
}

QAssistedDraftWallets::~QAssistedDraftWallets() {
    mRefreshDeviceList.clear();
}

QString QAssistedDraftWallets::typeReq() const {
    if (getAddHardware() == 0)
        return "";
    return map_keys.value((Key)getAddHardware()).mType;
}

void QAssistedDraftWallets::GetListAllRequestAddKey(const QJsonArray &groups)
{
    if (!CLIENT_INSTANCE->isNunchukLoggedIn()) {
        return;
    }

    const auto mode = m_mode;
    QPointer<QAssistedDraftWallets> safeThis(this);

    runInThread(
        this,
        [groups, mode, this]() -> QMap<Key, StructAddHardware> {
            QMap<Key, StructAddHardware> requests;

            if (mode == USER_WALLET) {
                QJsonObject data;
                QString error_msg;
                Draco::instance()->assistedWalletGetListKey(data, error_msg);
                requests = QAssistedDraftWallets::addRequest(data.value("requests").toArray());
            } else if (mode == GROUP_WALLET) {
                QJsonObject data;
                QString error_msg;

                for (const QJsonValue &js : groups) {
                    QJsonObject group = js.toObject();
                    const QString status = group.value("status").toString();

                    if (status == "PENDING_WALLET") {
                        const QString group_id = group.value("id").toString();
                        Byzantine::instance()->GetAllListRequestAddKey(group_id, data, error_msg);

                        const QMap<Key, StructAddHardware> tmps =
                            QAssistedDraftWallets::addRequest(data.value("requests").toArray(), group_id);

                        for (auto it = tmps.begin(); it != tmps.end(); ++it) {
                            requests.insert(it.key(), it.value());
                        }
                    }
                }
            }

            return requests;
        },
        [safeThis](QMap<Key, StructAddHardware> requests) {
            if (!safeThis) {
                return;
            }

            safeThis->m_requests = std::move(requests);
            safeThis->makeListRequests();
        }
        );
}

void QAssistedDraftWallets::cancelRequestKey(const QString &request_id, const QString &group_id) {
    if (!request_id.isEmpty()) {
        bool ret{false};
        if (group_id.isEmpty()) {
            ret = Draco::instance()->assistedWalletRemoveId(request_id);
        } else {
            ret = Byzantine::instance()->DeleteRequestAddKey(group_id, request_id);
        }
        if (ret) {
            updateRequestKey();
        }
    }
}

bool QAssistedDraftWallets::AddOrUpdateToDraftWallet(nunchuk::SingleSigner hardware) {
    QJsonObject data = progressAddOrReplacementInfo(hardware);
    QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
    QString group_id = currentSignerInfo.value("group_id").toString();
    QString request_id = currentSignerInfo.value("request_id").toString();

    bool ret{false};
    QJsonObject output;
    auto dash = QGroupWallets::instance()->GetDashboard(group_id);
    if (group_id.isEmpty()) {
        ret = Draco::instance()->assistedWalletAddKey(request_id, data, output);
    } else {
        if (dash && dash->isUserDraftWallet()) {
            ret = Draco::instance()->assistedWalletAddKey(request_id, data, output);
        } else {
            ret = Byzantine::instance()->DraftWalletAddKey(group_id, request_id, data, output);
        }
        if (ret) {
            if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
                dashboard->GetAlertsInfo();
                dashboard->GetHealthCheckInfo();
            }
        }
    }
    DBG_INFO << "data:" << data << "output:" << output;
    QString message = output["message"].toString();
    if (message.contains("Duplicate")) {
        emit addHardwareAlert();
    }
    return ret;
}

QMap<Key, StructAddHardware> QAssistedDraftWallets::addRequest(const QJsonArray &requests, const QString &group_id) {
    DBG_INFO << requests;
    QMap<Key, StructAddHardware> reqs;
    for (QJsonValue request : requests) {
        QJsonObject requestObj = request.toObject();
        QString status = requestObj.value("status").toString();
        QJsonArray tags = requestObj.value("tags").toArray();
        QString request_id = requestObj.value("id").toString();
        int key_index = requestObj.value("key_index").toInt(-1);
        if (status == "PENDING") {
            for (Key key : map_keys.keys()) {
                StructAddHardware hardware = map_keys.value(key);
                if (tags.contains(hardware.mTag) && status == "PENDING") {
                    hardware.mGroupId = group_id;
                    hardware.mRequestId = request_id;
                    hardware.mKeyIndex = key_index;
                    hardware.mTags.clear();
                    for (auto tag : tags) {
                        hardware.mTags.append(tag.toString());
                    }
                    hardware.mConfig = requestObj;
                    reqs.insert(key, hardware);
                }
            }
        }
    }
    return reqs;
}

void QAssistedDraftWallets::makeListRequests() {
    QVariantList hardwares;
    DBG_INFO << m_requests.size();
    for (auto i = m_requests.cbegin(), end = m_requests.cend(); i != end; ++i) {
        StructAddHardware hardware = i.value();
        Key key = i.key();
        QMap<QString, QVariant> maps = hardware.mConfig.toVariantMap();
        maps["hwType"] = (int)key;
        maps["textBtn"] = hardware.mTextBtn;
        maps["title"] = hardware.mTitle;
        maps["mHeight"] = hardware.mHeight;
        maps["group_id"] = hardware.mGroupId;
        maps["request_id"] = hardware.mRequestId;
        maps["is_inheritance"] = hardware.mTag.contains("INHERITANCE");
        DBG_INFO << maps;
        hardwares.append(QVariant::fromValue(maps));
    }
    setHardwareReq(hardwares);
}

void QAssistedDraftWallets::reset() {
    m_requests.clear();
    makeListRequests();
}

DeviceListModel *QAssistedDraftWallets::refreshDeviceList() const {
    return mRefreshDeviceList.data();
}

void QAssistedDraftWallets::addHardwareFromConfig(int hardwareType, const QString &group_id, int key_index, bool isIh) {
    DBG_INFO << hardwareType << group_id << key_index;
    QSwitchAPI::setAddHardware(hardwareType);
    auto request = map_keys.value((Key)hardwareType);
    m_request = request;
    m_request.mGroupId = group_id;
    m_request.mRequestId = "";
    m_request.mKeyIndex = key_index;
    QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
    currentSignerInfo["hwType"] = hardwareType;

    bool is_inheritance = currentSignerInfo.value("is_inheritance").toBool();
    QJsonArray tags = currentSignerInfo.value("tags").toArray();
    if (!request.mTag.isEmpty()) {
        QStringList deviceTags;
        for (const auto &hw : map_keys) {
            deviceTags.append(hw.mTag);
        }
        QJsonArray updated;
        for (const auto &t : tags) {
            if (!deviceTags.contains(t.toString())) {
                updated.append(t);
            }
        }
        updated.prepend(request.mTag);
        if (is_inheritance && !updated.contains("INHERITANCE")) {
            updated.append("INHERITANCE");
        }
        currentSignerInfo["tags"] = updated;
    }

    QSignerManagement::instance()->setCurrentSigner(currentSignerInfo);
}

void QAssistedDraftWallets::addHardwareFromBanner(const QString &request_id) {
    for (int i = 0; i < m_hardwareReq.size(); ++i) {
        auto info = QJsonValue::fromVariant(m_hardwareReq.at(i)).toObject();
        auto key = static_cast<Key>(info.value("hwType").toInt());
        StructAddHardware hardware = m_requests.value(key);
        if (qUtils::strCompare(hardware.mRequestId, request_id)) {
            QSwitchAPI::setAddHardware((int)key);
            m_request = hardware;
            QJsonObject keyInfo = info.value("key").toObject();
            QJsonArray key_indices = info.value("key_indices").toArray();
            int requestKeyIndex = key_indices.isEmpty() ? info.value("key_index").toInt(-1) : key_indices.first().toInt(-1);
            auto dashboard = QGroupWallets::instance()->dashboardInfoPtr();
            QJsonObject card = dashboard ? dashboard->configurableCardForKeyIndex(requestKeyIndex) : QJsonObject();
            if (!card.isEmpty() && card.value("single_account").toBool()) {
                info["key_index"] = requestKeyIndex;
                info["key_indices"] = QJsonArray{requestKeyIndex};
                info["has"] = false;
                info["hasSecond"] = true;
                for (const QString &field : {"single_account", "card_account_index", "account_index_by_xfp", "section", "fallback_index", "card_index", "flat_index", "is_inheritance"}) {
                    if (card.contains(field)) {
                        info[field] = card.value(field);
                    }
                }
                info["new_account_index"] = card.value("card_account_index").toInt(-1) < 0 ? 0 : card.value("card_account_index").toInt();
            } else if (!keyInfo.isEmpty() || key_indices.size() == 1) {
                info["key_index"] = key_indices.last().toInt(-1);
                info["has"] = true;
                info["new_account_index"] = 1;
            } else {
                info["key_index"] = key_indices.first().toInt(-1);
                info["has"] = false;
                info["new_account_index"] = 0;
            }
            if (!card.isEmpty() && card.contains("card_account_indices")) {
                info["card_account_indices"] = card.value("card_account_indices");
                info["section"] = card.value("section");
            }
            QString magic = info.value("magic").toString();
            info["onlyUseForClaimBanner"] = magic != "";
            QSignerManagement::instance()->setCurrentSigner(info);
            QString wallet_type = info.value("wallet_type").toString();
            ServiceSetting::instance()->CreateAssignAvailableSigners(wallet_type);
        }
    }
}

int QAssistedDraftWallets::reuseKeyGetCurrentIndex(const QString &xfp) {
    QWarningMessage msg;
    int ret = bridge::nunchukGetLastUsedSignerIndex(xfp, walletType(), ENUNCHUCK::AddressType::NATIVE_SEGWIT, msg);
    if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
        DBG_INFO << msg.code() << msg.what();
    }
    return ret;
}

bool QAssistedDraftWallets::checkAndGetSingleSigner(const QString &xfp, int index, nunchuk::SingleSigner &outSigner) {
    DBG_INFO << "xfp: " << xfp << "index: " << index;
    QWarningMessage msg;
    int tmpIndex = index < 0 ? 0 : index;
    nunchuk::SingleSigner ret = bridge::nunchukGetOriginSingleSigner(xfp, walletType(), ENUNCHUCK::AddressType::NATIVE_SEGWIT, tmpIndex, msg);
    if ((int)EWARNING::WarningType::NONE_MSG == msg.type()) {
        outSigner = ret;
        return true;
    } else {
        msg.resetWarningMessage();
        ret = bridge::nunchukGetOriginSignerFromMasterSigner(xfp, walletType(), ENUNCHUCK::AddressType::NATIVE_SEGWIT, tmpIndex, msg);
        if ((int)EWARNING::WarningType::NONE_MSG == msg.type()) {
            outSigner = ret;
            return true;
        }
    }
    if ((int)EWARNING::WarningType::EXCEPTION_MSG == msg.type() && nunchuk::NunchukException::RUN_OUT_OF_CACHED_XPUB == msg.code()) {
        AppModel::instance()->showToast(msg.code(), msg.what(), EWARNING::WarningType::WARNING_MSG);
        return false;
    } else {
        AppModel::instance()->showToast(msg.code(), msg.what(), EWARNING::WarningType::EXCEPTION_MSG);
        return false;
    }
}

QJsonObject QAssistedDraftWallets::progressAddOrReplacementInfo(nunchuk::SingleSigner hardware) {
    QString xfp = hardware.get_master_fingerprint().empty() ? QString::fromStdString(hardware.get_master_signer_id()) : QString::fromStdString(hardware.get_master_fingerprint());
    QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
    QString selectXfp = currentSignerInfo.value("xfp").toString();
    QString group_id = currentSignerInfo.value("group_id").toString();
    DBG_INFO << selectXfp << "|" << xfp << "|" << group_id << "|" << currentSignerInfo;
    if (xfp.isEmpty()) {
        resultAddOrUpdateAKeyToDraftWallet("eSCREEN_ERROR");
        return {};
    }
    QJsonObject data;
    QJsonArray tags = currentSignerInfo.value("tags").toArray();
    QString tag = "";
    for (auto t : tags) {
        if (!qUtils::strCompare(t.toString(), "INHERITANCE")) {
            tag = t.toString();
        }
    }

    QString name = QString::fromStdString(hardware.get_name());
    auto dash = QGroupWallets::instance()->GetDashboard(group_id);
    QString finalName = dash.isNull() ? (name != "" ? name : titleCase(tag)) : dash->generateName({tag});
    bool is_inheritance = currentSignerInfo.value("is_inheritance").toBool();
    if (is_inheritance && !currentSignerInfo.contains("section") && !finalName.contains("(inh.)")) {
        finalName += "(inh.)";
    }
    data["name"] = finalName;
    data["xfp"] = xfp;
    data["derivation_path"] = QString::fromStdString(hardware.get_derivation_path());
    data["xpub"] = QString::fromStdString(hardware.get_xpub());
    data["pubkey"] = QString::fromStdString(hardware.get_public_key());
    data["type"] = qUtils::GetSignerTypeString(hardware.get_type());
    data["tags"] = tags;
    data["tapsigner"] = {};

    int key_index = currentSignerInfo.value("key_index").toInt(-1);
    if (key_index >= 0) {
        data["key_index"] = key_index;
    } else {
        data["key_index"] = {};
    }
    return data;
}

bool QAssistedDraftWallets::requestAddOrReplacementToServer(nunchuk::SingleSigner signer) {
    DBG_INFO << signer.get_master_fingerprint() << "tag:" << signer.get_tags();
    if (!CLIENT_INSTANCE->isNunchukLoggedIn()) {
        return false;
    }
    return canReplaceKey() ? requestKeyReplacement(signer) : AddOrUpdateToDraftWallet(signer);
}

bool QAssistedDraftWallets::canReplaceKey() {
    auto dashboard = AppModel::instance()->walletInfoPtr()->dashboard();
    if (dashboard && dashboard->canReplaceKey()) {
        return true;
    } else {
        return false;
    }
}

void QAssistedDraftWallets::resultAddOrUpdateAKeyToDraftWallet(const QString &result, bool resetFlow) {
    if (resetFlow) {
        QSignerManagement::instance()->clearState();
    }
    QJsonObject currentSigerInfo = QSignerManagement::instance()->currentSignerJs();
    QString xfp = currentSigerInfo.value("xfp").toString();
    bool isColdcardNFC = false;
    if (!m_availableSignerListPtr.isNull()) {
        auto signer = m_availableSignerListPtr->getSingleSignerByFingerPrint(xfp);
        isColdcardNFC = signer && signer->signerType() == (int)ENUNCHUCK::SignerType::COLDCARD_NFC;
    }
    DBG_INFO << result << isColdcardNFC;
    if (isColdcardNFC) {
        if (result == "eSCREEN_SUCCESS") {
            if (canReplaceKey()) {
                QSignerManagement::instance()->setScreenFlow(result);
            }
            else {
                QGroupWallets::instance()->refresh();
                if(auto dash = QGroupWallets::instance()->dashboardInfoPtr()) {
                    dash->requestShowLetAddYourKeys();
                }                
            }
        } else {
            QSignerManagement::instance()->setScreenFlow(result);
        }
    } else {
        QSignerManagement::instance()->setScreenFlow(result);
    }
}

bool QAssistedDraftWallets::requestKeyReplacement(nunchuk::SingleSigner hardware) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        QJsonObject data = progressAddOrReplacementInfo(hardware);
        DBG_INFO << data;
        bool ret = dashboard->FinishKeyReplacement(data);
        return ret;
    }
    return false;
}

static int resolvePairAccountIndex(const QJsonObject &info, int slot) {
    QJsonArray accounts = info.value("card_account_indices").toArray();
    if (slot >= 0 && slot < accounts.size() && accounts.at(slot).isDouble()) {
        return accounts.at(slot).toInt();
    }
    return slot;
}

static int pairKeyIndex(const QJsonObject &info, int slot) {
    QJsonArray key_indices = info.value("key_indices").toArray();
    if (info.contains("card_account_indices") && slot >= 0 && slot < key_indices.size()) {
        return key_indices.at(slot).toInt(-1);
    }
    return -1;
}

static int resolveSingleAccountIndex(const QJsonObject &info, const QString &xfp) {
    int cardIndex = info.value("card_account_index").toInt(-1);
    if (cardIndex >= 0) {
        return cardIndex;
    }
    QJsonObject byXfp = info.value("account_index_by_xfp").toObject();
    for (auto it = byXfp.constBegin(); it != byXfp.constEnd(); ++it) {
        if (qUtils::strCompare(it.key(), xfp)) {
            return it.value().isDouble() ? it.value().toInt() : -1;
        }
    }
    return 0;
}

QAssistedDraftWallets::ImportColdcard_t QAssistedDraftWallets::ImportColdcardViaFile(const QString &fileName, int new_index) {
    // Preserve old behavior by delegating based on canReplaceKey() 
    DBG_INFO << "canReplaceKey:" << canReplaceKey() << "fileName:" << fileName << "new_index: " << new_index;
    using Enum = QAssistedDraftWallets::ImportColdcard_t;
    QWarningMessage msg;
    QString file_path = qUtils::QGetFilePath(fileName);
    QSingleSignerPtr retJson = bridge::nunchukParseJSONSigners(file_path, ENUNCHUCK::SignerType::AIRGAP, ENUNCHUCK::AddressType::NATIVE_SEGWIT, msg);
    if (retJson && (int)EWARNING::WarningType::NONE_MSG == msg.type()) {
        msg.resetWarningMessage();
        int current_index = reuseKeyGetCurrentIndex(retJson->masterFingerPrint());
        int account_index = qUtils::GetIndexFromPath(retJson->derivationPath());
        if (new_index != -1 && current_index != new_index && new_index == account_index) {
            bool ret = requestAddOrReplacementToServer(retJson->originSingleSigner());
            return ret ? Enum::eOK : Enum::eError_Keep_Screen;
        } else if (new_index != -1 && current_index != new_index && new_index != account_index) {
            QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
            bool reusedFallback = currentSignerInfo.value("single_account").toBool() && currentSignerInfo.value("section").toString() == "FALLBACK" && new_index > 0;
            QString message = reusedFallback ? STR_CPP_138.arg(new_index) : QString("The account imported does not match the account that you entered (%1). Please try again.").arg(new_index);
            AppModel::instance()->showToast(-1, message, EWARNING::WarningType::EXCEPTION_MSG);
            return Enum::eError_Back;
        } else {
            if (bridge::nunchukHasSinger(retJson->originSingleSigner())) {
                bool ret = requestAddOrReplacementToServer(retJson->originSingleSigner());
                return ret ? Enum::eOK : Enum::eError_Keep_Screen;
            } else {
                nunchuk::SingleSigner create = bridge::nunchukCreateOriginSigner(retJson->name(), retJson->xpub(), retJson->publickey(),
                                                                                 retJson->derivationPath(), retJson->masterFingerPrint(),
                                                                                 (nunchuk::SignerType)retJson->signerType(), retJson->signerTags(), false, msg);
                if ((int)EWARNING::WarningType::NONE_MSG == msg.type()) {
                    create.set_tags({nunchuk::SignerTag::COLDCARD});
                    msg.resetWarningMessage();
                    bridge::UpdateRemoteSigner(create, msg);
                    if ((int)EWARNING::WarningType::NONE_MSG == msg.type()) {
                        msg.resetWarningMessage();
                        QSingleSignerPtr signer = QSingleSignerPtr(new QSingleSigner(create));
                        AppModel::instance()->setSingleSignerInfo(signer);
                        QSingleSignerListModelPtr remoteSigners = bridge::nunchukGetRemoteSigners();
                        if (remoteSigners) {
                            AppModel::instance()->setRemoteSignerList(remoteSigners);
                        }
                        if (signer) {
                            bool ret = requestAddOrReplacementToServer(create);
                            return ret ? Enum::eOK : Enum::eError_Keep_Screen;
                        }
                    }
                }
            }
        }
    } else if (msg.code() == -100) {
        AppModel::instance()->showToast(-1, msg.what(), EWARNING::WarningType::EXCEPTION_MSG);
        return Enum::eError_Keep_Screen;
    }
    if ((int)EWARNING::WarningType::EXCEPTION_MSG == msg.type() && nunchuk::NunchukException::RUN_OUT_OF_CACHED_XPUB == msg.code()) {
        AppModel::instance()->showToast(msg.code(), msg.what(), EWARNING::WarningType::WARNING_MSG);
        return Enum::eError_Keep_Screen;
    } else {
        AppModel::instance()->showToast(msg.code(), "XPUBs file is invalid", EWARNING::WarningType::EXCEPTION_MSG);
        return Enum::eError_Keep_Screen;
    }
}

QVariantList QAssistedDraftWallets::hardwareReq() const {
    return m_hardwareReq;
}

void QAssistedDraftWallets::setHardwareReq(const QVariantList &hardwareReq) {
    if (m_hardwareReq == hardwareReq)
        return;
    m_hardwareReq = hardwareReq;
    emit hardwareReqChanged();
}

void QAssistedDraftWallets::updateRequestKey() {
    GetListAllRequestAddKey();
}

void QAssistedDraftWallets::createAssignAvailableSigners(const QString &wallet_type) {
    nunchuk::WalletType wtype = nunchuk::WalletType::MULTI_SIG;
    if (qUtils::strCompare(wallet_type, "MINISCRIPT")) {
        wtype = nunchuk::WalletType::MINISCRIPT;
    }
    QPointer<QAssistedDraftWallets> safeThis(this);
    bridge::CreateAssignAvailableSigners(nunchuk::AddressType::NATIVE_SEGWIT, wtype, [safeThis](const QSingleSignerListModelPtr &available_signers) {
        SAFE_QPOINTER_CHECK_RETURN_VOID(ptrLamda, safeThis)
        ptrLamda->m_availableSignerListPtr = available_signers;
    });
}

QWalletServicesTagPtr QAssistedDraftWallets::servicesTagPtr() const {
    return QWalletServicesTag::instance();
}

void QAssistedDraftWallets::MixMasterSignerAndSingleSigner(const QString &tag) {
    if (m_availableSignerListPtr.isNull()) {
        DBG_ERROR << "availableSignerListPtr is null";
        return;
    }
    DBG_INFO << "tag: " << tag << "size: " << m_availableSignerListPtr->rowCount();
    QVariantList arrays;
    for (auto s : m_availableSignerListPtr->fullList()) {
        DBG_INFO << s->tag() << s->signerType();
        if ((s->tag() == tag && (s->signerType() == (int)ENUNCHUCK::SignerType::HARDWARE || s->signerType() == (int)ENUNCHUCK::SignerType::AIRGAP)) ||
            (qUtils::strCompare(tag, "COLDCARD") && s->signerType() == (int)ENUNCHUCK::SignerType::COLDCARD_NFC) || qUtils::strCompare(s->tag(), "KEEPKEY")) {
            auto signer = SingleSignerListModel::useQml(s);
            arrays.append(signer);
        }
    }
    setSignerExistList(arrays);
}

void QAssistedDraftWallets::MixMasterSignerAndSingleSignerMiniscript(const QString &tag) {
    if (m_availableSignerListPtr.isNull()) {
        DBG_ERROR << "availableSignerListPtr is null";
        return;
    }    
    QJsonObject currentSigerInfo = QSignerManagement::instance()->currentSignerJs();
    QString wallet_type = currentSigerInfo.value("wallet_type").toString();
    bool has = currentSigerInfo.value("has").toBool();
    bool hasSecond = currentSigerInfo.value("hasSecond").toBool();
    bool notAllowDisplayKeySameXfp = currentSigerInfo.value("notAllowDisplayKeySameXfp").toBool();
    
    QVariantList arrays;
    for (auto s : m_availableSignerListPtr->fullList()) {
        DBG_INFO << s->tag() << s->signerType();
        if ((s->tag() == tag && (s->signerType() == (int)ENUNCHUCK::SignerType::HARDWARE || s->signerType() == (int)ENUNCHUCK::SignerType::AIRGAP)) ||
            (qUtils::strCompare(tag, "COLDCARD") && s->signerType() == (int)ENUNCHUCK::SignerType::COLDCARD_NFC) || qUtils::strCompare(s->tag(), "KEEPKEY")) {
            auto signer = SingleSignerListModel::useQml(s);
            auto maps = signer.toMap();
            maps["wallet_type"] = wallet_type;
            signer = QVariant::fromValue(maps);
            if (notAllowDisplayKeySameXfp) {
                QString xfp = currentSigerInfo.value("xfp").toString();
                if (qUtils::strCompare(s->masterFingerPrint(), xfp)) {
                    continue;
                }
            }
            if (!has) {
                int account_index = qUtils::GetIndexFromPath(s->derivationPath());
                if (account_index == resolvePairAccountIndex(currentSigerInfo, 0)) {
                    arrays.append(signer);
                }
            } else if (has && !hasSecond) {
                int account_index = qUtils::GetIndexFromPath(s->derivationPath());
                if (account_index == resolvePairAccountIndex(currentSigerInfo, 1)) {
                    arrays.append(signer);
                }
            }
        }
    }
    DBG_INFO << "tag: " << tag << "size: " << m_availableSignerListPtr->rowCount() << "filtered size: " << arrays.size();
    setSignerExistList(arrays);
}

void QAssistedDraftWallets::finishScanDevices() {
    if (!typeReq().isEmpty()) {
        auto deviceList = AppModel::instance()->deviceListPtr();
        if (mRefreshDeviceList) {
            mRefreshDeviceList->clearList();
            for (auto device : deviceList->fullList()) {
                if (device->type() == typeReq()) {
                    mRefreshDeviceList->addDevice(device);
                }
            }
            DBG_INFO << m_mode << typeReq() << "size: " << mRefreshDeviceList->rowCount();
        }
        emit deviceListChanged();
    }
    if (auto w = AppModel::instance()->walletInfoPtr()) {
        if (auto dummy = w->groupDummyTxPtr()) {
            dummy->finishScanDevices();
        }
    }
}

QVariantList QAssistedDraftWallets::signerExistList() const {
    return m_signerExistList;
}

void QAssistedDraftWallets::setSignerExistList(QVariantList signerExistList) {
    if (m_signerExistList == signerExistList)
        return;

    m_signerExistList = signerExistList;
    emit signerExistListChanged();
}

bool QAssistedDraftWallets::requestAddOrReplacementWithIndex(const QString &xfp, int index) {
    QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
    if (currentSignerInfo.value("single_account").toBool()) {
        index = resolveSingleAccountIndex(currentSignerInfo, xfp);
        if (index < 0) {
            AppModel::instance()->showToast(0, STR_CPP_137, EWARNING::WarningType::EXCEPTION_MSG);
            resultAddOrUpdateAKeyToDraftWallet("eSCREEN_ERROR");
            return false;
        }
    } else if (currentSignerInfo.contains("card_account_indices") && (index == 0 || index == 1)) {
        int slotKeyIndex = pairKeyIndex(currentSignerInfo, index);
        if (slotKeyIndex >= 0) {
            currentSignerInfo["key_index"] = slotKeyIndex;
            QSignerManagement::instance()->setCurrentSigner(currentSignerInfo);
        }
        index = resolvePairAccountIndex(currentSignerInfo, index);
    }
    DBG_INFO << "xfp: " << xfp << "index: " << index;
    nunchuk::SingleSigner outSigner;
    bool ret = checkAndGetSingleSigner(xfp, index, outSigner);
    if (ret) {
        ret = requestAddOrReplacementToServer(outSigner);
    }
    QList<uint> states = QEventProcessor::instance()->getCurrentStates();
    if(!states.isEmpty() && states.last() == (uint)E::STATE_ID_SCR_ADD_HARDWARE_EXIST)
    {
        resultAddOrUpdateAKeyToDraftWallet(ret ? "eSCREEN_SUCCESS" : "eSCREEN_REFRESH_DEVICE");
    } else {
        resultAddOrUpdateAKeyToDraftWallet(ret ? "eSCREEN_SUCCESS" : "eSCREEN_ERROR");
    }
    return ret;
}

void QAssistedDraftWallets::requestAddOrReplacementWithIndexAsync(const QString &xfp, int index) {
    DBG_INFO << "xfp: " << xfp << "index: " << index;
    newAccountIndexCached(xfp, index);
    QtConcurrent::run([this, xfp, index]() {
        requestAddOrReplacementWithIndex(xfp, index);
    });
}

void QAssistedDraftWallets::addExistingKeyAsync(const QString &xfp) {
    QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
    int accountIndex = currentSignerInfo.value("single_account").toBool() ? resolveSingleAccountIndex(currentSignerInfo, xfp) : 0;
    if (accountIndex < 0) {
        emit existingKeyResult(0, accountIndex, STR_CPP_137);
        return;
    }
    currentSignerInfo["xfp"] = xfp;
    currentSignerInfo["preset_account"] = accountIndex;
    QSignerManagement::instance()->setCurrentSigner(currentSignerInfo);
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, xfp, accountIndex]() -> bool {
        QWarningMessage msg;
        nunchuk::SingleSigner signer = bridge::nunchukGetOriginSingleSigner(xfp, walletType(), ENUNCHUCK::AddressType::NATIVE_SEGWIT, accountIndex, msg);
        if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
            emit existingKeyResult(2, accountIndex, QString());
            return false;
        }
        bool ret = requestAddOrReplacementToServer(signer);
        emit existingKeyResult(ret ? 1 : 0, accountIndex, QString());
        return ret;
    }, [](bool) {
        qApp->restoreOverrideCursor();
    });
}

QString QAssistedDraftWallets::bip32path(const QString &xfp, int index) {
    DBG_INFO << xfp << index;
    nunchuk::SingleSigner outSigner;
    bool ret = checkAndGetSingleSigner(xfp, index, outSigner);
    if (ret) {
        return QString::fromStdString(outSigner.get_derivation_path());
    }
    return "";
}

QString QAssistedDraftWallets::reuseKeyXfp(const QString &fileName) {
    QWarningMessage msg;
    QString file_path = qUtils::QGetFilePath(fileName);
    QSingleSignerPtr retJson = bridge::nunchukParseJSONSigners(file_path, ENUNCHUCK::SignerType::AIRGAP, ENUNCHUCK::AddressType::NATIVE_SEGWIT, msg);
    if (retJson && (int)EWARNING::WarningType::NONE_MSG == msg.type()) {
        return retJson->masterFingerPrint();
    }
    return "";
}

StructAddHardware QAssistedDraftWallets::request() const {
    return m_request;
}

ENUNCHUCK::WalletType QAssistedDraftWallets::walletType() const {
    QJsonObject currentSigerInfo = QSignerManagement::instance()->currentSignerJs();
    QString wallet_type = currentSigerInfo.value("wallet_type").toString();
    if (qUtils::strCompare(wallet_type, "MINISCRIPT")) {
        return ENUNCHUCK::WalletType::MINISCRIPT;
    } else {
        return ENUNCHUCK::WalletType::MULTI_SIG;
    }
}

bool QAssistedDraftWallets::expectedSignerForVerify(const QString &xfp, const QString &derivationPath, const QJsonObject &signerInfo, nunchuk::SingleSigner &out) {
    auto normalizePath = [](QString path) {
        path = path.trimmed().toLower().replace("'", "h");
        if (path.startsWith("m/"))
            path = path.mid(2);
        return path;
    };
    const QString wantPath = normalizePath(derivationPath);
    if (xfp.isEmpty() || wantPath.isEmpty()) {
        return false;
    }
    QString xpub;
    if (qUtils::strCompare(signerInfo.value("xfp").toString(), xfp) && normalizePath(signerInfo.value("derivation_path").toString()) == wantPath) {
        xpub = signerInfo.value("xpub").toString();
    }
    if (xpub.isEmpty()) {
        QWarningMessage msg;
        std::vector<nunchuk::SingleSigner> remotes = nunchukiface::instance()->GetRemoteSigners(msg);
        for (const auto &r : remotes) {
            if (qUtils::strCompare(QString::fromStdString(r.get_master_fingerprint()), xfp) &&
                normalizePath(QString::fromStdString(r.get_derivation_path())) == wantPath && !r.get_xpub().empty()) {
                xpub = QString::fromStdString(r.get_xpub());
                break;
            }
        }
    }
    if (xpub.isEmpty()) {
        return false;
    }
    out = nunchuk::SingleSigner(signerInfo.value("name").toString().toStdString(), xpub.toStdString(), "", derivationPath.toStdString(), {0, 1},
                                xfp.toLower().toStdString(), 0);
    return true;
}

void QAssistedDraftWallets::requestVerifySingleSignerViaConnectDevice(const int index, const QString &verifyType, const QString &verificationMethod, const QString &xfp, const QString &derivationPath) {

    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, verifyType, verificationMethod, index, xfp, derivationPath]() ->bool{
        // Prefer the caller-provided xfp/derivationPath (see header comment); only fall back to the
        // global for any other caller that still doesn't pass them.
        auto currentSigerInfo = QSignerManagement::instance()->currentSignerJs();
        auto xfpSelected = !xfp.isEmpty() ? xfp : currentSigerInfo.value("xfp").toString();
        DBG_INFO << "index: " << index << "verifyType: " << verifyType << "xfpSelected: " << xfpSelected << "derivationPath: " << derivationPath;
        QWarningMessage msg;
        QDeviceListModelPtr deviceList = bridge::nunchukGetDevices(msg);
        if (deviceList) {
            auto device = deviceList->getDeviceByIndex(qMax(0, index));
            if (device) {
                QWarningMessage msg;
                auto derivation_path = !derivationPath.isEmpty() ? derivationPath : currentSigerInfo.value("derivation_path").toString();
                auto signer = bridge::nunchukGetSignerFromMasterSigner(xfpSelected, derivation_path, msg);
                if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
                    nunchuk::SingleSigner expected;
                    if (expectedSignerForVerify(xfpSelected, derivation_path, currentSigerInfo, expected)) {
                        msg.resetWarningMessage();
                        signer = QSingleSignerPtr(new QSingleSigner(expected));
                    }
                }
                if ((int)EWARNING::WarningType::NONE_MSG == msg.type()) {
                    msg.resetWarningMessage();
                    bridge::nunchukVerifySingleSigner(device, signer, msg);
                }
                // BUGFIX (Setup 13cD root cause): a pubkey mismatch is detected HERE, client-side,
                // before requestVerifySingleSigner() (the backend call) is ever reached - so the API-level
                // emit added there can never fire for this case. Only a toast was shown, with no signal for
                // QML to route to a result screen. Now emits the same signal the API path uses.
                if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
                    emit verifySingleSignerResult(0, msg.what());
                } else {
                    if (signer) {
                        setRecoveredVerifyKey(signer->originSingleSigner());
                    }
                    requestVerifySingleSigner(verifyType, verificationMethod);
                }
            }
        }
        return true;
    },[](bool ret) {
        clearWaitCursor();
    });
}

void QAssistedDraftWallets::requestVerifySingleSignerViaQR(const QStringList &qr_data, const QString &verifyType, const QString &verificationMethod) {
    DBG_INFO << "verifyType: " << verifyType << "qr_data size: " << qr_data.size();
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, qr_data, verifyType, verificationMethod]() ->bool{
        QWarningMessage msg;
        nunchuk::SingleSigner qrSigner = bridge::nunchukParseQRSigners(qr_data, configurableVerifyAccountIndex(), msg);
        // BUGFIX (Setup 13cD): invalid/unmatched QR content used to fall through to the descriptor
        // comparison below with an empty signer instead of failing immediately here, same as ViaConnectDevice.
        if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
            emit verifySingleSignerResult(0, msg.what());
            return true;
        }
        auto xfpSelected = QSignerManagement::instance()->currentSignerJs().value("xfp").toString();
        auto derivation_path = QSignerManagement::instance()->currentSignerJs().value("derivation_path").toString();
        auto signer = bridge::nunchukGetOriginSingleSigner(xfpSelected, walletType(), ENUNCHUCK::AddressType::NATIVE_SEGWIT, configurableVerifyAccountIndex(), msg);
        // BUGFIX (Setup 13cD root cause): same as ViaConnectDevice - descriptor mismatch is caught here,
        // before the backend call, so it must emit the result signal too, not just a toast.
        if (signer.get_descriptor() != qrSigner.get_descriptor()) {
            emit verifySingleSignerResult(0, msg.what());
        } else {
            setRecoveredVerifyKey(qrSigner);
            requestVerifySingleSigner(verifyType, verificationMethod);
        }
        return true;
    },[](bool ret) {
        clearWaitCursor();
    });
}

void QAssistedDraftWallets::requestVerifySingleSignerViaFile(const QString &fileName, const QString &verifyType, const QString &verificationMethod) {
    DBG_INFO << "verifyType: " << verifyType << "fileName: " << fileName;
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, fileName, verifyType, verificationMethod]() ->bool{
        QWarningMessage msg;
        QString file_path = qUtils::QGetFilePath(fileName);
        nunchuk::SingleSigner fileSigner = bridge::nunchukParseJSONSigners(file_path, configurableVerifyAccountIndex(), nunchuk::SignerType::AIRGAP, msg);
        // BUGFIX (Setup 13cD): a wrong-format/invalid file (e.g. a .bsms file instead of a Coldcard JSON
        // export) used to fall through to the descriptor comparison below with an empty signer instead
        // of failing immediately here, same as ViaConnectDevice - this is why an invalid file could still
        // show "Seed phrase verified".
        if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
            emit verifySingleSignerResult(0, msg.what());
            return true;
        }
        auto xfpSelected = QSignerManagement::instance()->currentSignerJs().value("xfp").toString();
        auto derivation_path = QSignerManagement::instance()->currentSignerJs().value("derivation_path").toString();
        auto signer = bridge::nunchukGetOriginSingleSigner(xfpSelected, walletType(), ENUNCHUCK::AddressType::NATIVE_SEGWIT, configurableVerifyAccountIndex(), msg);
        // BUGFIX (Setup 13cD root cause): same as ViaConnectDevice.
        if (signer.get_descriptor() != fileSigner.get_descriptor()) {
            emit verifySingleSignerResult(0, msg.what());
        } else {
            setRecoveredVerifyKey(fileSigner);
            requestVerifySingleSigner(verifyType, verificationMethod);
        }
        return true;
    },[](bool ret) {
        clearWaitCursor();
    });
}

bool QAssistedDraftWallets::requestVerifySingleSigner(const QString &verifyType, const QString &verificationMethod, const QString &keyChecksum) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        if (dashboard->canReplaceKey()) {
            return replacementVerifySingleSigner(verifyType, verificationMethod, keyChecksum);
        } else {
            return addVerifySingleSigner(verifyType, verificationMethod, keyChecksum);
        }
    }
    return false;
}

bool QAssistedDraftWallets::isConfigurableDraft() const {
    auto dashboard = QGroupWallets::instance()->dashboardInfoPtr();
    return dashboard && (dashboard->isConfigurablePolicy() || (dashboard->canReplaceKey() && dashboard->isConfigurableReplacement()));
}

int QAssistedDraftWallets::configurableVerifyAccountIndex() const {
    if (!isConfigurableDraft()) {
        return 0;
    }
    QString path = QSignerManagement::instance()->currentSignerJs().value("derivation_path").toString();
    return path.isEmpty() ? 0 : qMax(0, qUtils::GetIndexFromPath(path));
}

void QAssistedDraftWallets::setRecoveredVerifyKey(const nunchuk::SingleSigner &signer) {
    m_recoveredVerifyKey = {};
    if (!isConfigurableDraft()) {
        return;
    }
    QString xfp = QString::fromStdString(signer.get_master_fingerprint());
    m_recoveredVerifyKey["xfp"] = xfp.isEmpty() ? QString::fromStdString(signer.get_master_signer_id()) : xfp;
    m_recoveredVerifyKey["derivation_path"] = QString::fromStdString(signer.get_derivation_path());
    m_recoveredVerifyKey["xpub"] = QString::fromStdString(signer.get_xpub());
    m_recoveredVerifyKey["type"] = qUtils::GetSignerTypeString(signer.get_type());
}

QJsonObject QAssistedDraftWallets::configurableVerifyKey(const QString &verifyType, const QString &verificationMethod) {
    Q_UNUSED(verifyType)
    QJsonObject key = m_recoveredVerifyKey;
    m_recoveredVerifyKey = {};
    if (!verificationMethod.isEmpty() || !isConfigurableDraft()) {
        return {};
    }
    if (key.isEmpty()) {
        QJsonObject current = QSignerManagement::instance()->currentSignerJs();
        key["xfp"] = current.value("xfp").toString();
        key["derivation_path"] = current.value("derivation_path").toString();
        key["xpub"] = current.value("xpub").toString();
    }
    if (key.value("type").toString().isEmpty()) {
        key["type"] = QSignerManagement::instance()->currentSignerJs().value("type").toString();
    }
    return key;
}

bool QAssistedDraftWallets::addVerifySingleSigner(const QString &verifyType, const QString &verificationMethod, const QString &keyChecksum) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        QString error_msg;
        auto xfpSelected = QSignerManagement::instance()->currentSignerJs().value("xfp").toString();
        bool ret{false};
        QJsonObject key = configurableVerifyKey(verifyType, verificationMethod);
        if (dashboard->isUserWallet() || dashboard->isUserDraftWallet()) {
            ret = Draco::instance()->DraftWalletSignerVerify(xfpSelected, verificationMethod, verifyType, keyChecksum, error_msg, key);
        } else {
            ret = Byzantine::instance()->DraftWalletSignerVerify(dashboard->groupId(), xfpSelected, verificationMethod, verifyType, keyChecksum, error_msg, key);
        }
        if (ret && !key.isEmpty()) {
            dashboard->GetDraftWalletInfo();
        }
        DBG_INFO << "xfpSelected: " << xfpSelected << "verifyType: " << verifyType << "verificationMethod: " << verificationMethod << "ret: " << ret << "error_msg: " << error_msg;
        // BUGFIX: used to only emit on success, so QML had no way to detect/route a failed verify
        // (e.g. re-added device derives a different pubkey) - now always emits, carrying error_msg on failure.
        emit verifySingleSignerResult(ret ? 1 : 0, ret ? QString() : error_msg);
        return ret;
    }
    return false;
}

bool QAssistedDraftWallets::replacementVerifySingleSigner(const QString &verifyType, const QString &verificationMethod, const QString &keyChecksum) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        QJsonObject result;
        auto xfpSelected = QSignerManagement::instance()->currentSignerJs().value("xfp").toString();
        bool ret{false};
        QJsonObject key = configurableVerifyKey(verifyType, verificationMethod);
        if (verifyType == "SKIPPED_VERIFICATION") {
            key = {};
        }
        if (dashboard->isUserWallet() || dashboard->isUserDraftWallet()) {
            ret = Draco::instance()->VerifyKeyReplacement(dashboard->wallet_id(), xfpSelected, verificationMethod, verifyType, keyChecksum, servicesTagPtr()->passwordToken(), result, key);
        } else {
            ret = Byzantine::instance()->VerifyKeyReplacement(dashboard->groupId(), dashboard->wallet_id(), xfpSelected, verificationMethod, verifyType, keyChecksum, servicesTagPtr()->passwordToken(), result, key);
        }
        if (ret && dashboard->isConfigurableReplacement()) {
            dashboard->GetKeyReplacementStatus();
        }
        DBG_INFO << "xfpSelected: " << xfpSelected << "verifyType: " << verifyType << "verificationMethod: " << verificationMethod << "result: " << result;
        // BUGFIX: same as addVerifySingleSigner - always emit; on failure, "result" is the server's
        // errorObj (VerifyKeyReplacement contract), so forward its "message" field.
        emit verifySingleSignerResult(ret ? 1 : 0, ret ? QString() : result.value("message").toString());
        return ret;
    }
    return false;
}

bool QAssistedDraftWallets::requestVerifyEncryptedBackup(const QString &verifyType) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        QString keyChecksum = dashboard->lastUploadedBackupChecksum();
        return requestVerifySingleSigner(verifyType, "ENCRYPTED_BACKUP", keyChecksum);
    }
    return false;
}

bool QAssistedDraftWallets::requestSetClaimOptions(const QStringList &claimOptions) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        auto xfpSelected = QSignerManagement::instance()->currentSignerJs().value("xfp").toString();
        QJsonObject output;
        QString error_msg;
        bool ret{false};
        if (dashboard->canReplaceKey()) {
            if (dashboard->isUserWallet() || dashboard->isUserDraftWallet()) {
                ret = Draco::instance()->SetClaimOptionsKeyReplacement(dashboard->wallet_id(), xfpSelected, claimOptions, servicesTagPtr()->passwordToken(), output, error_msg);
            } else {
                ret = Byzantine::instance()->SetClaimOptionsKeyReplacement(dashboard->groupId(), dashboard->wallet_id(), xfpSelected, claimOptions, servicesTagPtr()->passwordToken(), output, error_msg);
            }
        } else {
            if (dashboard->isUserWallet() || dashboard->isUserDraftWallet()) {
                ret = Draco::instance()->DraftWalletSetClaimOptions(xfpSelected, claimOptions, output, error_msg);
            } else {
                ret = Byzantine::instance()->DraftWalletSetClaimOptions(dashboard->groupId(), xfpSelected, claimOptions, output, error_msg);
            }
        }
        DBG_INFO << "xfpSelected: " << xfpSelected << "claimOptions: " << claimOptions << "ret: " << ret << "error_msg: " << error_msg;
        return ret;
    }
    return false;
}

bool QAssistedDraftWallets::requestRemoveSingleSigner(const QString &xfp) {
    if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
        QJsonObject result;
        auto xfpSelected = QSignerManagement::instance()->currentSignerJs().value("xfp").toString();
        bool ret{false};
        if (dashboard->isUserWallet() || dashboard->isUserDraftWallet()) {
            ret = Draco::instance()->RemoveKeyReplacement(dashboard->wallet_id(), xfpSelected, servicesTagPtr()->passwordToken(), result);
        } else {
            ret = Byzantine::instance()->RemoveKeyReplacement(dashboard->groupId(), dashboard->wallet_id(), xfpSelected, servicesTagPtr()->passwordToken(), result);
        }
        if (ret) {
            // QString 
            // emit removeSingleSignerResult(1);
        }
        return ret;
    }
    return false;
}

void QAssistedDraftWallets::newAccountIndexCached(const QString &xfp, int index) {
    auto currentSigerInfo = QSignerManagement::instance()->currentSignerJs();
    currentSigerInfo["new_account_index"] = index;
    QSignerManagement::instance()->setCurrentSigner(currentSigerInfo);
    
}

bool QAssistedDraftWallets::requestQRAddOrReplacementWithIndexAsync(const QStringList &qr_data, int index) {
    DBG_INFO << "index: " << index << "qr_data size: " << qr_data.size();
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, index, qr_data]() ->bool{
        QWarningMessage msg;
        int accountIndex = index;
        QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
        if (currentSignerInfo.value("single_account").toBool()) {
            QJsonObject parsed = QJsonDocument::fromJson(bridge::nunchukParseQRSigners(qr_data).toUtf8()).object();
            accountIndex = resolveSingleAccountIndex(currentSignerInfo, parsed.value("fingerprint").toString());
            if (accountIndex < 0) {
                AppModel::instance()->showToast(0, STR_CPP_137, EWARNING::WarningType::EXCEPTION_MSG);
                resultAddOrUpdateAKeyToDraftWallet("eSCREEN_ERROR");
                return false;
            }
        }
        else if (currentSignerInfo.contains("card_account_indices") && (index == 0 || index == 1)) {
            int slotKeyIndex = pairKeyIndex(currentSignerInfo, index);
            if (slotKeyIndex >= 0) {
                currentSignerInfo["key_index"] = slotKeyIndex;
                QSignerManagement::instance()->setCurrentSigner(currentSignerInfo);
            }
            accountIndex = resolvePairAccountIndex(currentSignerInfo, index);
        }
        nunchuk::SingleSigner qrSigner = bridge::nunchukParseQRSigners(qr_data, accountIndex, msg);
        if ((int)EWARNING::WarningType::NONE_MSG == msg.type()) {
            bool ret = requestAddOrReplacementToServer(qrSigner);
            QList<uint> states = QEventProcessor::instance()->getCurrentStates();
            if(!states.isEmpty() && states.last() == (uint)E::STATE_ID_SCR_ADD_HARDWARE_EXIST)
            {
                resultAddOrUpdateAKeyToDraftWallet(ret ? "eSCREEN_SUCCESS" : "eSCREEN_REFRESH_DEVICE");
            } else {
                resultAddOrUpdateAKeyToDraftWallet(ret ? "eSCREEN_SUCCESS" : "eSCREEN_ERROR");
            }
            return ret;
        } else {
            bool reusedFallback = currentSignerInfo.value("single_account").toBool() && currentSignerInfo.value("section").toString() == "FALLBACK" && accountIndex > 0;
            AppModel::instance()->showToast(msg.code(), reusedFallback ? STR_CPP_138.arg(accountIndex) : msg.what(), EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
        return false;  
    },[](bool ret) {
        qApp->restoreOverrideCursor();
    });
    return false;    
}

bool QAssistedDraftWallets::requestImportFileAddOrReplacementWithIndexAsync(const QString &fileName, int index) {
    DBG_INFO << "index: " << index << "fileName: " << fileName;
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, index, fileName]() ->bool{
        int accountIndex = index;
        QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
        if (currentSignerInfo.value("single_account").toBool()) {
            accountIndex = resolveSingleAccountIndex(currentSignerInfo, reuseKeyXfp(fileName));
            if (accountIndex < 0) {
                AppModel::instance()->showToast(0, STR_CPP_137, EWARNING::WarningType::EXCEPTION_MSG);
                resultAddOrUpdateAKeyToDraftWallet("eSCREEN_INPUT_INDEX");
                return false;
            }
        }
        else if (currentSignerInfo.contains("card_account_indices") && (index == 0 || index == 1)) {
            int slotKeyIndex = pairKeyIndex(currentSignerInfo, index);
            if (slotKeyIndex >= 0) {
                currentSignerInfo["key_index"] = slotKeyIndex;
                QSignerManagement::instance()->setCurrentSigner(currentSignerInfo);
            }
            accountIndex = resolvePairAccountIndex(currentSignerInfo, index);
        }
        auto ret = ImportColdcardViaFile(fileName, accountIndex);
        using Enum = QAssistedDraftWallets::ImportColdcard_t;
        if (ret == Enum::eOK) {
            resultAddOrUpdateAKeyToDraftWallet("eSCREEN_SUCCESS");
            if (auto dashboard = QGroupWallets::instance()->dashboardInfoPtr()) {
                dashboard->GetAlertsInfo();
            }
        }
        else if (ret == Enum::eError_Keep_Screen) {
            // Don't need emit
        }
        else if (ret == Enum::eError_Back) {
            resultAddOrUpdateAKeyToDraftWallet("eSCREEN_INPUT_INDEX");
        }
        return ret == Enum::eOK;
    },[](bool ret) {
        qApp->restoreOverrideCursor();
    });
    return false;
}

bool QAssistedDraftWallets::requestAddOrReplacementBothIndicesIfPossible(const QString &xfp) {
    QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
    const QString wallet_type = currentSignerInfo.value("wallet_type").toString();
    const bool isMiniscript = qUtils::strCompare(wallet_type, "MINISCRIPT") && !currentSignerInfo.value("single_account").toBool();

    auto handleMiniscript = [&, this]() -> bool {
        bool has = currentSignerInfo.value("has").toBool();
        bool hasSecond = currentSignerInfo.value("hasSecond").toBool();
        // First time: need indices 0 and 1
        if (!has) {
            if (!requestAddOrReplacementWithIndex(xfp, 0)) {
                return false;
            }
            if (currentSignerInfo.contains("card_account_indices")) {
                currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
            }
            currentSignerInfo["has"] = true;
            currentSignerInfo["hasSecond"] = false;
            currentSignerInfo["key_index"] = currentSignerInfo.value("key_index").toInt(-1) + 1;
            currentSignerInfo["new_account_index"] = 1;
            QSignerManagement::instance()->setCurrentSigner(currentSignerInfo);
            return requestAddOrReplacementWithIndex(xfp, 1);
        }

        // Second pending: add index 1 (or provided newIndex)
        if (has && !hasSecond) {
            return requestAddOrReplacementWithIndex(xfp, 1);
        }

        // Already have both, nothing to do
        return true;
    };

    auto handleNormal = [&, this]() -> bool {
        int newIndex = currentSignerInfo.value("new_account_index").toInt(-1);
        return requestAddOrReplacementWithIndex(xfp, newIndex);
    };

    return isMiniscript ? handleMiniscript() : handleNormal();
}

bool QAssistedDraftWallets::requestAddOrReplacementBothIndicesIfPossibleAsync(const QString &xfp) {
    qApp->setOverrideCursor(QCursor(kBusyCursorShape));
    runInConcurrent([this, xfp]() ->bool{
        bool ret = requestAddOrReplacementBothIndicesIfPossible(xfp);
        return ret;
    },[](bool ret) {
        qApp->restoreOverrideCursor();
    });
    return false;
}
