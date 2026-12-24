#include "QSignerManagement.h"
#include "Chats/ClientController.h"
#include "Models/AppModel.h"
#include "Models/MasterSignerModel.h"
#include "Servers/Draco.h"
#include "ViewsEnums.h"
#include "bridgeifaces.h"
#include "localization/STR_CPP.h"
#include "Models/OnBoardingModel.h"
#include "Premiums/QWalletServicesTag.h"
#include "Wallets/Bip138Recovery.h"

QSignerManagement::QSignerManagement() {
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
}

QSignerManagement::~QSignerManagement() {}

QSignerManagement *QSignerManagement::instance() {
    static QSignerManagement mInstance;
    return &mInstance;
}

void QSignerManagement::registerCreateMasterSigner(Execute func) {
    m_executeMaster = func;
}

bool QSignerManagement::finishCreateMasterSigner() {
    if (m_executeMaster != nullptr) {
        if (m_executeMaster()) {
            if (auto s = AppModel::instance()->masterSignerInfoPtr()) {
                QString msg = QString("<b>%1</b> has been added successfully!").arg(s->name());
                AppModel::instance()->showToast(0, msg, EWARNING::WarningType::SUCCESS_MSG);
            }
        }
        m_executeMaster = nullptr;
        return true;
    }
    return false;
}

void QSignerManagement::registerCreateRemoteSigner(Execute func) {
    m_executeRemote = func;
}

bool QSignerManagement::finishCreateRemoteSigner() {
    if (m_executeRemote != nullptr) {
        if (m_executeRemote()) {
            if (auto s = AppModel::instance()->singleSignerInfoPtr()) {
                QString msg = QString("<b>%1</b> has been added successfully!").arg(s->name());
                AppModel::instance()->showToast(0, msg, EWARNING::WarningType::SUCCESS_MSG);
            }
        }
        m_executeRemote = nullptr;
        return true;
    }
    return false;
}

void QSignerManagement::registerCreateSoftwareSigner(Execute func) {
    m_executeSoftware = func;
}

bool QSignerManagement::finishCreateSoftwareSigner() {
    if (m_executeSoftware != nullptr) {
        if (m_executeSoftware()) {
            if (auto s = AppModel::instance()->masterSignerInfoPtr()) {
                QString msg = QString("<b>%1</b> has been added successfully!").arg(s->name());
                AppModel::instance()->showToast(0, msg, EWARNING::WarningType::SUCCESS_MSG);
            }
        }
        m_executeSoftware = nullptr;
        return true;
    }
    return false;
}

void QSignerManagement::registerCreateSoftwareSignerXprv(Execute func) {
    m_executeSoftXprv = func;
}

bool QSignerManagement::finishCreateSoftwareSignerXprv() {
    if (m_executeSoftXprv != nullptr) {
        if (m_executeSoftXprv()) {
            if (auto s = AppModel::instance()->masterSignerInfoPtr()) {
                QString msg = QString("<b>%1</b> has been added successfully!").arg(s->name());
                AppModel::instance()->showToast(0, msg, EWARNING::WarningType::SUCCESS_MSG);
            }
        }
        m_executeSoftXprv = nullptr;
        return true;
    }
    return false;
}

void QSignerManagement::clearExecute() {
    DBG_INFO << "clearExecute";
    if (m_executeMaster != nullptr) {
        m_executeMaster = nullptr;
    }
    if (m_executeRemote != nullptr) {
        m_executeRemote = nullptr;
    }
    if (m_executeSoftware != nullptr) {
        m_executeSoftware = nullptr;
    }
    if (m_executeSoftXprv != nullptr) {
        m_executeSoftXprv = nullptr;
    }
}

void QSignerManagement::requestCreateSoftwareSigner(const QString &signername, const QString &mnemonic, const QString &passphrase, bool replace) {
    if (QEventProcessor::instance()->currentFlow() != (int)ENUNCHUCK::IN_FLOW::FLOW_PRIMARY_KEY &&
        QEventProcessor::instance()->currentFlow() != (int)ENUNCHUCK::IN_FLOW::FLOW_REPLACE_PRIMARY_KEY) {
        DBG_INFO << "signername" << signername << replace;
        AppModel::instance()->startCreateSoftwareSigner(signername, mnemonic.trimmed(), passphrase, replace);
    } else {
        requestCreateSoftwareSignerPrimaryKey(signername, mnemonic.trimmed(), passphrase, replace);
    }
}
void QSignerManagement::requestCreateSoftwareSignerXprv(const QString &name, const QString &xprv, bool replace) {
    if (QEventProcessor::instance()->currentFlow() != (int)ENUNCHUCK::IN_FLOW::FLOW_PRIMARY_KEY &&
        QEventProcessor::instance()->currentFlow() != (int)ENUNCHUCK::IN_FLOW::FLOW_REPLACE_PRIMARY_KEY) {
        DBG_INFO << "signername" << name << replace;
        AppModel::instance()->startCreateSoftwareSignerXprv(name, xprv);
    } else {
        requestCreateSoftwareSignerXprvPrimaryKey(name, xprv, replace);
    }
}

void QSignerManagement::requestCreateSignerFromHomeScreen() {
    QSignerManagement::instance()->clearExecute();
    AppModel::instance()->setNewWalletInfo(nullptr);
    auto softwareFunc = []() -> bool {
        QEventProcessor::instance()->sendEvent(E::EVT_ADD_SOFTWARE_SIGNER_RESULT);
        return true;
    };
    QString mnemonic = qUtils::GenerateMnemonic();
    AppModel::instance()->setMnemonic(mnemonic);
    QSignerManagement::instance()->registerCreateSoftwareSigner(softwareFunc);
    QSignerManagement::instance()->registerCreateSoftwareSignerXprv(softwareFunc);
    // request show screen
    QEventProcessor::instance()->sendEvent(E::EVT_HOME_ADD_NEW_SIGNER_REQUEST);
}

void QSignerManagement::requestCreateSignerFromReplaceScreen() {
    QSignerManagement::instance()->clearExecute();
    auto softwareFunc = []() -> bool {
        if (auto w = AppModel::instance()->newWalletInfoPtr()) {
            auto newsigner = AppModel::instance()->masterSignerInfoPtr();
            if (newsigner) {
                w->updateNewKeyReplace(newsigner->fingerPrint());
                AppModel::instance()->showToast(0, STR_CPP_062, EWARNING::WarningType::SUCCESS_MSG);
            }
        }
        return true;
    };
    QString mnemonic = qUtils::GenerateMnemonic();
    AppModel::instance()->setMnemonic(mnemonic);
    QSignerManagement::instance()->registerCreateSoftwareSigner(softwareFunc);
    QSignerManagement::instance()->registerCreateSoftwareSignerXprv(softwareFunc);
    // request show screen
    QEventProcessor::instance()->sendEvent(E::EVT_HOME_ADD_NEW_SIGNER_REQUEST);
}

void QSignerManagement::requestCreateSignerFromClaimScreen() {
    QSignerManagement::instance()->clearExecute();
    AppModel::instance()->setNewWalletInfo(nullptr);
    auto softwareFunc = []() -> bool {
        OnBoardingModel::instance()->setScreenFlow("claimAddAWallet");
        QEventProcessor::instance()->sendEvent(E::EVT_ONBOARDING_REQUEST);
        return true;
    };
    QString mnemonic = qUtils::GenerateMnemonic();
    AppModel::instance()->setMnemonic(mnemonic);
    QSignerManagement::instance()->registerCreateSoftwareSigner(softwareFunc);
    QSignerManagement::instance()->registerCreateSoftwareSignerXprv(softwareFunc);
    QSignerManagement::instance()->registerCreateMasterSigner(softwareFunc);
    // request show screen
    QEventProcessor::instance()->sendEvent(E::EVT_HOME_ADD_NEW_SIGNER_REQUEST);
}
  
void QSignerManagement::requestCreateSignerFromBip138Recovery() {
    clearExecute();
    AppModel::instance()->setNewWalletInfo(nullptr);
    auto resumeFunc = []() -> bool {
        return Bip138Recovery::instance()->resumeAfterKeyAdded();
    };
    AppModel::instance()->setMnemonic(qUtils::GenerateMnemonic());
    registerCreateMasterSigner(resumeFunc);
    registerCreateRemoteSigner(resumeFunc);
    registerCreateSoftwareSigner(resumeFunc);
    registerCreateSoftwareSignerXprv(resumeFunc);
    QEventProcessor::instance()->sendEvent(E::EVT_HOME_ADD_NEW_SIGNER_REQUEST);
}

void QSignerManagement::registerCreateTopUpXpub(Execute func) {
    m_executeTopUpXpub = func;
}

void QSignerManagement::clearTopUpXpub() {
    m_executeTopUpXpub = nullptr;
}

bool QSignerManagement::finishCreateTopUpXpub() {
    if (m_executeTopUpXpub != nullptr) {
        Execute func = m_executeTopUpXpub;
        m_executeTopUpXpub = nullptr;
        if (func()) {
            // Top up xpub done
        }
        return true;
    }
    return false;
}

QJsonObject QSignerManagement::currentSignerJs() const {
    return m_currentSigner;
}

QVariant QSignerManagement::currentSigner() const {
    return QVariant::fromValue(m_currentSigner);
}

void QSignerManagement::setCurrentSigner(const QJsonObject &data) {
    if (m_currentSigner != data) {
        DBG_INFO << "data:" << data;
        m_currentSigner = data;
        emit currentSignerChanged();
    }
}

void QSignerManagement::updateXfpOfCurrentSigner(const QString &xfp) {
    m_currentSigner["xfp"] = xfp;
    emit currentSignerChanged();
}

bool QSignerManagement::requestStartKeyReplacement(const QString &tag, std::function<void()> progress) {
    DBG_INFO << "tag:" << tag;
    QSignerManagement::instance()->clearState();
    QSignerManagement::instance()->clearExecute();
    if (progress) {
        progress();
    }
    if (ServiceSetting::instance()->existHardware(tag)) {
        QEventProcessor::instance()->sendEvent(E::EVT_EXIST_HARDWARE_REQ);
    } else {
        QEventProcessor::instance()->sendEvent(E::EVT_ADD_HARDWARE_REQUEST);
    }
    return true;
}

bool  QSignerManagement::requestStartKeyCreate(const QString &tag, std::function<void()> progress) {
    DBG_INFO << "tag:" << tag;
    QSignerManagement::instance()->clearState();
    QSignerManagement::instance()->clearExecute();
    if (progress) {
        progress();
    }
    if (ServiceSetting::instance()->existHardware(tag)) {
        QEventProcessor::instance()->sendEvent(E::EVT_ADD_HARDWARE_KEY_EXIST_REQ);
    } else {
        QEventProcessor::instance()->sendEvent(E::EVT_ADD_HARDWARE_KEY_REQUEST);
    }
    return true;
}

QVariant QSignerManagement::miniscriptSupportedFirmwares(const QString& tag) const {
    QJsonObject config = QWalletServicesTag::instance()->setupConfigJs();
    QJsonArray miniscript_supported_firmwares = config["miniscript_supported_firmwares"].toArray();
    for (auto js : miniscript_supported_firmwares) {
        QJsonObject obj = js.toObject();
        if (qUtils::strCompare(obj["signer_tag"].toString(), tag)) {
            return QVariant::fromValue(obj);
        }
    }
    return QVariant();
}

// True if supported_signers[] has at least one entry for walletType. Used to detect a backend
// rollout gap (wallet_type not configured yet) vs. a real "not supported" result.
static bool hasEntryForWalletType(const QJsonArray &supported_signers, const QString &walletType) {
    for (auto js : supported_signers) {
        if (qUtils::strCompare(js.toObject()["wallet_type"].toString(), walletType)) return true;
    }
    return false;
}

// BUGFIX: supported_signers[] (NUN-10192) has per-entry wallet_type; these 4 functions used to filter
// by signer_tag only, so a shared tag with different MULTI_SIG/MINISCRIPT entries could match the wrong one.
// BUGFIX: if the backend hasn't published any entry at all for this wallet_type yet, filtering by it
// would break the pre-existing add/replace-key feature for that wallet_type entirely. Fall back to the
// old tag-only matching (pre-NUN-10192) in that case; only filter by wallet_type once backend data exists.
bool QSignerManagement::isSupportedInheritance(const QString& tag, const QString& walletType) const {
    QJsonObject config = QWalletServicesTag::instance()->setupConfigJs();
    QJsonArray supported_signers = config["supported_signers"].toArray();
    bool filterByWalletType = !walletType.isEmpty() && hasEntryForWalletType(supported_signers, walletType);
    for (auto js : supported_signers) {
        QJsonObject obj = js.toObject();
        if (filterByWalletType && !qUtils::strCompare(obj["wallet_type"].toString(), walletType)) {
            continue;
        }
        bool isInheritance = obj["is_inheritance_key"].toBool();
        if (isInheritance && qUtils::strCompare(obj["signer_tag"].toString(), tag)) {
            return true;
        }
    }
    return false;
}

bool QSignerManagement::isSupportedNotInheritance(const QString& tag, const QString& walletType) const {
    QJsonObject config = QWalletServicesTag::instance()->setupConfigJs();
    QJsonArray supported_signers = config["supported_signers"].toArray();
    bool filterByWalletType = !walletType.isEmpty() && hasEntryForWalletType(supported_signers, walletType);
    for (auto js : supported_signers) {
        QJsonObject obj = js.toObject();
        if (filterByWalletType && !qUtils::strCompare(obj["wallet_type"].toString(), walletType)) {
            continue;
        }
        bool isInheritance = obj["is_inheritance_key"].toBool();
        if (!isInheritance && qUtils::strCompare(obj["signer_tag"].toString(), tag)) {
            return true;
        }
    }
    return false;
}

QVariant QSignerManagement::claimOptionsForTag(const QString& tag, const QString& walletType) const {
    QJsonObject config = QWalletServicesTag::instance()->setupConfigJs();
    QJsonArray supported_signers = config["supported_signers"].toArray();
    for (auto js : supported_signers) {
        QJsonObject obj = js.toObject();
        if (!walletType.isEmpty() && !qUtils::strCompare(obj["wallet_type"].toString(), walletType)) {
            continue;
        }
        if (qUtils::strCompare(obj["signer_tag"].toString(), tag)) {
            return QVariant::fromValue(obj["claim_options"].toArray().toVariantList());
        }
    }
    return QVariant::fromValue(QVariantList());
}

// BUGFIX: setupConfigJs() only fetches once per app session (cached even if stale/legacy);
// call this before reading claim options so a server-side rollout doesn't need an app restart.
void QSignerManagement::refreshSetupConfig() {
    QWalletServicesTag::instance()->configWalletSetup();
}

QString QSignerManagement::claimNoteForTag(const QString& tag, const QString& walletType) const {
    QJsonObject config = QWalletServicesTag::instance()->setupConfigJs();
    QJsonArray supported_signers = config["supported_signers"].toArray();
    for (auto js : supported_signers) {
        QJsonObject obj = js.toObject();
        if (!walletType.isEmpty() && !qUtils::strCompare(obj["wallet_type"].toString(), walletType)) {
            continue;
        }
        if (qUtils::strCompare(obj["signer_tag"].toString(), tag)) {
            return obj["claim_note"].toString();
        }
    }
    return QString();
}
