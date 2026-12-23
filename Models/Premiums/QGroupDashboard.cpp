#include "core/common/AppCursor.h"
#include "QGroupDashboard.h"
#include "AppSetting.h"
#include "Chats/ClientController.h"
#include "Premiums/QGroupWallets.h"
#include "Premiums/QInheritancePlan.h"
#include "Premiums/QKeyRecovery.h"
#include "Premiums/QRecurringPayment.h"
#include "Premiums/QServerKey.h"
#include "Premiums/QUserWallets.h"
#include "Premiums/QWalletServicesTag.h"
#include "QGroupWalletDummyTx.h"
#include "QGroupWalletHealthCheck.h"
#include "Servers/Byzantine.h"
#include "Servers/Draco.h"
#include "ServiceSetting.h"
#include "Signers/QSignerManagement.h"
#include "bridgeifaces.h"
#include "ViewsEnums.h"
#include "features/wallets/usecases/GetGroupWalletAlertsUseCase.h"
#include "qUtils.h"

int StringToInt(const QString &type) {
    const QMetaObject &mo = AlertEnum::staticMetaObject;
    int enum_index = mo.indexOfEnumerator("E_Alert_t");
    QMetaEnum metaEnum = mo.enumerator(enum_index);
    return metaEnum.keyToValue(type.toStdString().c_str());
}

QString IntToString(const int type) {
    const QMetaObject &mo = AlertEnum::staticMetaObject;
    int enum_index = mo.indexOfEnumerator("E_Alert_t");
    QMetaEnum metaEnum = mo.enumerator(enum_index);
    return QString(metaEnum.valueToKey(type));
}

QGroupDashboard::QGroupDashboard(const QString &wallet_id) : QBasePremium(wallet_id) {
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);

    connect(CLIENT_INSTANCE, &ClientController::byzantineRoomCreated, this, &QGroupDashboard::byzantineRoomCreated);
    connect(CLIENT_INSTANCE, &ClientController::byzantineRoomDeleted, this, &QGroupDashboard::byzantineRoomDeleted);
    mTimer = new QTimer(this);
    connect(mTimer, &QTimer::timeout, this, &QGroupDashboard::updateProgress);
}

QGroupDashboard::~QGroupDashboard() {}

GroupId QGroupDashboard::groupId() const {
    GroupId group_id = WalletsMng->groupId(wallet_id());
    return group_id.isEmpty() ? groupInfo()["id"].toString() : group_id;
}

QString QGroupDashboard::walletType() const {
    return m_walletInfo.isEmpty() ? m_walletDraftInfo["wallet_type"].toString() : m_walletInfo["wallet_type"].toString();
}

QJsonObject QGroupDashboard::groupInfo() const {
    return m_groupInfo;
}

void QGroupDashboard::setGroupInfo(const QJsonObject &groupInfo) {
    QJsonArray members_old = m_groupInfo["members"].toArray();
    QJsonArray members_new = groupInfo["members"].toArray();
    if (!groupInfo["id"].toString().isEmpty() && (members_old.size() == 0 || members_new.size() != 0)) {
        m_groupInfo = groupInfo;
        QJsonArray members = members_new;
        for (QJsonValue js : members) {
            QJsonObject member = js.toObject();
            QString inviter_user_id = member["inviter_user_id"].toString();
            if (inviter_user_id == "") {
                setInviterInfo(member);
            }
            DracoUser me = ClientController::instance()->getMe();
            QString user_id = member["user"].toObject()["id"].toString();
            if (qUtils::strCompare(user_id, me.id)) {
                setMyInfo(member);
            }
        }
        emit groupInfoChanged();
    }
}

QString QGroupDashboard::groupStatus() const {
    DBG_INFO << groupInfo()["status"].toString();
    return groupInfo()["status"].toString();
}

QString QGroupDashboard::myRole() const {
    return myInfo()["role"].toString();
}

QString QGroupDashboard::walletname() const {
    return walletJson()["name"].toString();
}

QString QGroupDashboard::walletStatus() const {
    return walletJson()["status"].toString();
}

bool QGroupDashboard::isReplaced() {
    return qUtils::strCompare("REPLACED", walletStatus());
}

bool QGroupDashboard::accepted() const {
    bool ret{false};
    auto w = walletInfoPtr();
    if (isUserWallet()) {
        ret = true;
    } else if (w && w->isSandboxWallet()) {
        ret = true;
    } else {
        ret = qUtils::strCompare(myInfo()["status"].toString(), "ACTIVE");
    }
    return ret;
}

QString QGroupDashboard::userName() const {
    return inviterInfo()["user"].toObject()["name"].toString();
}

QString QGroupDashboard::userEmail() const {
    return inviterInfo()["user"].toObject()["email"].toString();
}

QVariantList QGroupDashboard::members() const {
    if (isUserDraftWallet()) {
        return {};
    }
    return groupInfo()["members"].toArray().toVariantList();
}

QVariantList QGroupDashboard::memberSignatures() {
    QJsonArray origin = groupInfo()["members"].toArray();
    QJsonArray result;
    QString my_membership_id = myInfo()["membership_id"].toString();

    for (auto member : origin) {
        QJsonObject it = member.toObject();
        QString membership_id = it["membership_id"].toString();
        QString status = it["status"].toString();
        QString role = it["role"].toString(); // MASTER, ADMIN, KEYHOLDER, KEYHOLDER_LIMITED, OBSERVER, CUSTOMIZE

        bool isNotMe = !qUtils::strCompare(my_membership_id, membership_id);
        bool isActived = qUtils::strCompare(status, "ACTIVE");
        bool role_allowed = !qUtils::strCompare(role, "OBSERVER");
        if (isNotMe && isActived && role_allowed) {
            result.push_back(member);
        }
    }
    return result.toVariantList();
}

QVariant QGroupDashboard::inviter() const {
    return QVariant::fromValue(inviterInfo());
}

QString QGroupDashboard::timelockDisplay() {
    if (!m_walletInfo.contains("timelock") || !m_walletInfo["timelock"].isObject()) {
        return QString();
    }
    QJsonObject timelockObj = m_walletInfo["timelock"].toObject();
    QString based = timelockObj.value("based").toString();

    qint64 value = timelockObj.value("value").toVariant().toLongLong();
    QString timezoneStr = timelockObj.value("timezone").toString();

    if (value <= 0) {
        return QString();
    }

    // convert unix timestamp -> UTC
    QDateTime utcTime = QDateTime::fromSecsSinceEpoch(value, Qt::UTC);

    // apply timezone
    QTimeZone tz(timezoneStr.toUtf8());
    if (!tz.isValid()) {
        tz = QTimeZone::systemTimeZone(); // fallback
    }

    QDateTime localTime = utcTime.toTimeZone(tz);

    return localTime.toString("MM/dd/yyyy HH:mm");
}

QVariantMap QGroupDashboard::timelockObj() {
    if (!m_walletInfo.contains("timelock") || !m_walletInfo["timelock"].isObject()) {
        return QVariantMap();
    }
    QJsonObject timelockObj = m_walletInfo["timelock"].toObject();
    QVariantMap timelockMap = timelockObj.toVariantMap();
    return timelockMap;
}

QJsonObject QGroupDashboard::walletJson() const {
    return m_walletInfo;
}

QJsonObject QGroupDashboard::walletDraftJson() const {
    return m_walletDraftInfo;
}

void QGroupDashboard::GetMemberInfo() {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, &QGroupDashboard::GetMemberInfo, Qt::QueuedConnection);
        return;
    }
    if (isUserWallet() || isReplaced() || isUserDraftWallet()) {
        return;
    }

    const QString groupIdSnap = groupId();
    QPointer<QGroupDashboard> safeThis(this);

    runInThread(
        this,
        [groupIdSnap]() -> QJsonObject {
            QJsonObject output;
            QString error_msg;
            Byzantine::instance()->GetOneGroupWallets(groupIdSnap, output, error_msg);
            return output.value("group").toObject();
        },
        [safeThis](QJsonObject group) {
            if (!safeThis) {
                return;
            }

            if (!group.isEmpty()) {
                safeThis->setGroupInfo(group);
            }
        });
}

void QGroupDashboard::GetAlertsInfo() {
    // GetAlertsInfo may be called from pool threads (e.g. QtConcurrent::run blocks).
    // runInThread() creates a child QFutureWatcher with `this` as parent — this is
    // undefined behaviour when called from a thread other than this object's thread.
    // Guard: re-dispatch to the correct thread and return immediately.
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, &QGroupDashboard::GetAlertsInfo, Qt::QueuedConnection);
        return;
    }

    if (isReplaced()) {
        return;
    }

    const bool isDraft = isUserDraftWallet();
    const bool isUser = isUserWallet();
    const QString walletId = wallet_id();
    const QString gid = groupId();
    const bool isGroupWallet = !isDraft && !isUser && gid.isEmpty();

    QPointer<QGroupDashboard> safeThis(this);

    runInThread(
        this,
        [isDraft, isUser, walletId, gid, this]() -> QJsonArray {
            QJsonObject output;
            QString error_msg;

            if (isDraft) {
                Draco::instance()->DraftWalletGetAlerts(output, error_msg);
            } else if (isUser) {
                Draco::instance()->GetAlerts(walletId, output, error_msg);
            } else if (!gid.isEmpty()) {
                Byzantine::instance()->GetGroupAlerts(gid, output, error_msg);
            } else {
                const QJsonArray groupWalletAlerts = GetGroupWalletAlerts();
                output["alerts"] = groupWalletAlerts;
            }

            return output.value("alerts").toArray();
        },
        [safeThis, isGroupWallet](QJsonArray alerts) {
            if (!safeThis) {
                return;
            }

            QJsonArray v_alerts;

            for (const auto &js : alerts) {
                QJsonObject alert = js.toObject();

                const qint64 created_time_secs = static_cast<qint64>(alert.value("created_time_millis").toDouble() / 1000.0);

                const QDateTime date_time = QDateTime::fromSecsSinceEpoch(created_time_secs);
                alert["created_time_millis"] = QString("%1 at %2").arg(date_time.date().toString("MM/dd/yyyy")).arg(date_time.time().toString("hh:mm AP"));

                const QString type = alert.value("type").toString();
                alert["type"] = StringToInt(type);

                v_alerts.append(alert);
            }

            safeThis->m_alertInfo["alerts"] = v_alerts;
            emit safeThis->alertInfoChanged();
            safeThis->setAlertId(safeThis->alertId());
            if (isGroupWallet) {
                if (auto walletList = AppModel::instance()->walletListPtr()) {
                    walletList->refreshAlertCounts();
                }
            }
        });
}

QJsonArray QGroupDashboard::GetGroupWalletAlerts() {
    auto wallet = walletInfoPtr();
    if (!wallet || !wallet->isSandboxWallet()) {
        return QJsonArray();
    }

    using namespace features::wallets::usecases;

    GetGroupWalletAlertsInput input;
    input.wallet_id = wallet->walletId();

    GetGroupWalletAlertsUseCase alertUseCase;
    auto result = alertUseCase.execute(input);

    if (result.isSuccess()) {
        return result.value().alerts; // Already converted to QJsonArray by usecase
    }

    return QJsonArray();
}

bool QGroupDashboard::MarkAlertAsRead(const QString &alert_id) {
    DBG_INFO << alert_id;
    if (alert_id.isEmpty())
        return false;
    QPointer<QGroupDashboard> safeThis(this);
    runInConcurrent(
        [safeThis, alert_id]() -> bool {
            SAFE_QPOINTER_CHECK(ptrLamda, safeThis)
            QJsonObject output;
            QString error_msg = "";
            bool ret{false};
            if (ptrLamda->isUserDraftWallet()) {
                ret = Draco::instance()->DraftWalletMarkAnAlertAsRead(alert_id, output, error_msg);
            } else if (ptrLamda->isUserWallet()) {
                ret = Draco::instance()->MarkAlertAsRead(ptrLamda->wallet_id(), alert_id, output, error_msg);
            } else {
                ret = Byzantine::instance()->MarkGroupAlertAsRead(ptrLamda->groupId(), alert_id, output, error_msg);
            }
            DBG_INFO << ret << error_msg;
            return ret;
        },
        [safeThis](bool ret) {
            SAFE_QPOINTER_CHECK_RETURN_VOID(ptrLamda, safeThis)
            if (ret) {
                ptrLamda->GetAlertsInfo();
            }
        });
    return true;
}

bool QGroupDashboard::DismissAlert(const QString &alert_id) {
    QPointer<QGroupDashboard> safeThis(this);
    runInConcurrent(
        [safeThis, alert_id]() -> bool {
            SAFE_QPOINTER_CHECK(ptrLamda, safeThis)
            QJsonObject output;
            QString error_msg = "";
            bool ret{false};
            if (ptrLamda->isUserDraftWallet()) {
                ret = Draco::instance()->DraftWalletDismissAnAlert(alert_id, output, error_msg);
            } else if (ptrLamda->isUserWallet()) {
                ret = Draco::instance()->DismissAlert(ptrLamda->wallet_id(), alert_id, output, error_msg);
            } else {
                ret = Byzantine::instance()->DismissGroupAlert(ptrLamda->groupId(), alert_id, output, error_msg);
            }
            DBG_INFO << ret << error_msg;
            return ret;
        },
        [safeThis](bool ret) {
            SAFE_QPOINTER_CHECK_RETURN_VOID(ptrLamda, safeThis)
            if (ret) {
                ptrLamda->GetAlertsInfo();
            }
        });
    return false;
}

bool QGroupDashboard::dismissAlert() {
    return DismissAlert(alertId());
}

void QGroupDashboard::GetWalletInfo() {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, &QGroupDashboard::GetWalletInfo, Qt::QueuedConnection);
        return;
    }
    const bool isDraft = isUserDraftWallet();
    const bool isUser = isUserWallet();
    const QString walletId = wallet_id();
    const QString gid = groupId();

    QPointer<QGroupDashboard> safeThis(this);

    runInThread(
        this,
        [isDraft, isUser, walletId, gid]() -> QJsonObject {
            if (isDraft) {
                return {};
            }

            QJsonObject output;
            QString error_msg;

            if (isUser) {
                Draco::instance()->assistedWalletGetInfo(walletId, output, error_msg);
            } else {
                Byzantine::instance()->GetCurrentGroupWallet(gid, output, error_msg);
            }

            return output.value("wallet").toObject();
        },
        [safeThis](QJsonObject wallet) {
            if (!safeThis || wallet.isEmpty()) {
                return;
            }

            safeThis->m_walletInfo = wallet;
            safeThis->m_signerInfo = wallet.value("signers").toArray();
            safeThis->checkInheritanceWallet();
            emit safeThis->groupInfoChanged();
            if (auto health = safeThis->healthPtr()) {
                health->refreshKeyInfo();
            }

            if (auto info = safeThis->walletInfoPtr()) {
                if (info->serverKeyPtr()) {
                    info->serverKeyPtr()->UpdateFromWallet(wallet);
                }
                // Auto-archive replaced wallets so they move to the archived list
                // instead of remaining visible in the active wallet list.
                // Skip if the user has explicitly unarchived this wallet (tracked in AppSetting).
                if (safeThis->isReplaced() && !info->isArchived()) {
                    QStringList manuallyUnarchived = AppSetting::instance()->value("manually_unarchived_wallets").toStringList();
                    if (!manuallyUnarchived.contains(info->walletId())) {
                        info->setArchived(true);
                    }
                }
            }
        });
}

void QGroupDashboard::checkInheritanceWallet() {
    int size = 0;
    for (auto js : m_signerInfo) {
        QJsonObject signer = js.toObject();
        QJsonArray tags = signer["tags"].toArray();
        if (tags.contains("INHERITANCE")) {
            size++;
        }
    }
    setInheritanceCount(size);
}

void QGroupDashboard::GetDraftWalletInfo() {
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, &QGroupDashboard::GetDraftWalletInfo, Qt::QueuedConnection);
        return;
    }
    const bool isDraft = isUserDraftWallet();
    const bool isUser = isUserWallet();
    const QString gid = groupId();

    QPointer<QGroupDashboard> safeThis(this);

    runInThread(
        this,
        [isDraft, isUser, gid]() -> QJsonObject {
            QJsonObject output;
            QString error_msg;

            if (isDraft) {
                Draco::instance()->DraftWalletGetCurrent(output, error_msg);
            } else if (!isUser) {
                Byzantine::instance()->GetCurrentGroupDraftWallet(gid, output, error_msg);
            }

            return output.value("draft_wallet").toObject();
        },
        [safeThis](QJsonObject draft_wallet) {
            if (!safeThis || draft_wallet.isEmpty()) {
                return;
            }

            DBG_INFO << draft_wallet;
            auto draftSigners = draft_wallet.value("signers").toArray();
            if (!draftSigners.isEmpty()) {
                safeThis->m_signerInfo = draftSigners;
                if (auto health = safeThis->healthPtr()) {
                    health->refreshKeyInfo();
                }
            }
            safeThis->m_walletDraftInfo = draft_wallet;
            safeThis->UpdateKeys(draft_wallet);
        });
}

void QGroupDashboard::GetHealthCheckInfo() {
    // GetHealthCheckInfo may be called from pool threads (e.g. QtConcurrent::run blocks,
    // requestUpdateDummyTx). runInThread() inside GetKeyHealthReminder/GetStatuses creates
    // a child QFutureWatcher with `this` as parent — undefined behaviour when not on
    // this object's thread. Guard: re-dispatch to the correct thread and return immediately.
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, &QGroupDashboard::GetHealthCheckInfo, Qt::QueuedConnection);
        return;
    }

    if (!healthPtr() || wallet_id().isEmpty() || isReplaced())
        return;
    healthPtr()->GetKeyHealthReminder();
}

QString QGroupDashboard::getOurId() const {
    QJsonArray origin = groupInfo()["members"].toArray();
    QString our_id = "";
    for (auto member : origin) {
        QJsonObject it = member.toObject();
        QString user_id = it["user"].toObject()["id"].toString();
        QString email_or_username = it["email_or_username"].toString();
        if (qUtils::strCompare(ClientController::instance()->getMe().email, email_or_username)) {
            our_id = user_id;
            break;
        }
    }
    return our_id;
}

const QMap<int, QList<int>> mapIndexMultiSig = {{0, {0}}, {1, {1}}, {2, {2}}, {3, {3}}, {4, {4}}, {5, {5}}, {6, {6}}};

const QMap<int, QList<int>> mapIndexMiniscript = {{0, {0 * 2, 0 * 2 + 1}}, {1, {1 * 2, 1 * 2 + 1}}, {2, {2 * 2, 2 * 2 + 1}}, {3, {3 * 2, 3 * 2 + 1}},
                                                  {4, {4 * 2, 4 * 2 + 1}}, {5, {5 * 2, 5 * 2 + 1}}, {6, {6 * 2, 6 * 2 + 1}}};

const QMap<QString, int> mapTagkeys = {
    {"LEDGER", (int)Key::ADD_LEDGER}, {"TREZOR", (int)Key::ADD_TREZOR}, {"COLDCARD", (int)Key::ADD_COLDCARD},
    {"BITBOX", (int)Key::ADD_BITBOX}, {"JADE", (int)Key::ADD_JADE},
    // KEEPKEY needs this map or hwType defaults to -1, blanking the add/backup screen.
    // KRUX omitted: goes through the shared airgap/remote flow instead, like KEYSTONE/PASSPORT.
    {"KEEPKEY", (int)Key::ADD_KEEPKEY},
};

QJsonObject QGroupDashboard::createOrUpdateSignerInfo(const QJsonObject &info, int index) {
    QString our_id = getOurId();
    QJsonObject signer = info;
    QString wallet_type = walletType();
    QString xfp = signer.value("xfp").toString();
    if (!xfp.isEmpty()) {
        signer["ourAccount"] = false;
        signer["signer_type"] = (int)qUtils::GetSignerType(signer.value("type").toString());
        QJsonObject tapsignerObj = signer.value("tapsigner").toObject();
        signer["card_id"] = tapsignerObj.isEmpty() ? "" : tapsignerObj.value("card_id").toString();
        QString added_by_user_id = signer.value("added_by_user_id").toString();
        if (our_id == added_by_user_id) {
            signer["ourAccount"] = true;
            WalletsMng->UpdateSigner(signer);
        }

        QJsonArray tags = signer.value("tags").toArray();
        signer["is_inheritance"] = tags.contains("INHERITANCE");
        for (auto tag : tags) {
            if (tag.toString() != "INHERITANCE") {
                signer["tag"] = tag.toString();
                signer["hwType"] = mapTagkeys.value(tag.toString(), -1);
            }
        }
    } else {
        signer["is_inheritance"] = false;
    }

    bool has = signer.value("has").toBool();
    if (!has) {
        signer["new_account_index"] = 0;
    } else {
        signer["new_account_index"] = 1;
    }
    return signer;
}

QJsonObject QGroupDashboard::CreateAccountIndexAndKeyIndices(const QJsonArray &signers, int idx) {
    std::function<QJsonObject(const int, const QJsonArray &)> findSigner = [](const int key_index, const QJsonArray &signers_tmp) {
        for (const auto &js : signers_tmp) {
            QJsonObject signer = js.toObject();
            int k_index = signer.value("key_index").toInt();
            QString xfp = signer.value("xfp").toString();
            if (k_index == key_index && !xfp.isEmpty()) {
                return signer;
            }
        }
        return QJsonObject();
    };
    QString wallet_type = walletType();
    if (wallet_type == "MULTI_SIG") {
        // For MULTI_SIG, just map index directly
        QList<int> indices = mapIndexMultiSig.value(idx);
        int key_index = indices.value(0, -1);
        QJsonObject signer = findSigner(key_index, signers);
        if (signer.isEmpty()) {
            signer["key_index"] = key_index;
            signer["account_indexs"] = {};
            signer["account_index"] = 0;
            signer["has"] = false;
        } else {
            QString xfp = signer.value("xfp").toString();
            int index = qUtils::GetIndexFromPath(signer.value("derivation_path").toString());
            QList<QString> accountIndexs = {QString::number(index)};
            signer["account_indexs"] = QJsonArray::fromStringList(accountIndexs);
            signer["account_index"] = index;
            signer["has"] = true;
        }
        signer["key_indices"] = QJsonArray::fromVariantList({key_index});
        signer["wallet_type"] = wallet_type;
        signer["group_id"] = groupId();
        return signer;
    } else if (wallet_type == "MINISCRIPT") {
        QList<int> indices = mapIndexMiniscript.value(idx);
        return BuildMiniscriptPair(signers, indices.value(0, -1), indices.value(1, -1));
    }
    return QJsonObject();
}

QJsonObject QGroupDashboard::BuildMiniscriptPair(const QJsonArray &signers, int key_index_first, int key_index_second) {
    auto findSigner = [](const int key_index, const QJsonArray &signers_tmp) {
        for (const auto &js : signers_tmp) {
            QJsonObject signer = js.toObject();
            if (signer.value("key_index").toInt() == key_index && !signer.value("xfp").toString().isEmpty()) {
                return signer;
            }
        }
        return QJsonObject();
    };
    QString wallet_type = walletType();
    QJsonObject signer_first = findSigner(key_index_first, signers);
    QJsonObject signer_second = findSigner(key_index_second, signers);
    QJsonObject ret;

    if (signer_first.isEmpty() && signer_second.isEmpty()) {
        // No keys yet: mark both slots as placeholders X/Y
        ret["key_index"] = key_index_first;
        ret["account_indexs"] = QJsonArray::fromStringList({"X", "Y"});
        ret["account_index"] = 0;
    } else if (!signer_first.isEmpty() && !signer_second.isEmpty()) {
        // Both keys present: collect both indices
        const int index_first = qUtils::GetIndexFromPath(signer_first.value("derivation_path").toString());
        const int index_second = qUtils::GetIndexFromPath(signer_second.value("derivation_path").toString());
        QList<QString> accountIndexs{QString::number(index_first), QString::number(index_second)};
        ret = signer_first;
        ret["account_indexs"] = QJsonArray::fromStringList(accountIndexs);
        // No single "account_index" is primary in this combined case
        ret["account_index"] = {};
        // Both present; no "next" key_index to set
        ret["key_index"] = key_index_second;
    } else if (!signer_first.isEmpty()) {
        // Only first present: second missing
        const int index_first = qUtils::GetIndexFromPath(signer_first.value("derivation_path").toString());
        QList<QString> accountIndexs{QString::number(index_first), "Y"};
        ret = signer_first;
        ret["account_indexs"] = QJsonArray::fromStringList(accountIndexs);
        // Next expected key_index should be the second slot
        ret["key_index"] = key_index_second;
        // Indicate next expected slot (second)
        ret["account_index"] = 1;
    } else { // only signer_second present
        const int index_second = qUtils::GetIndexFromPath(signer_second.value("derivation_path").toString());
        QList<QString> accountIndexs{"X", QString::number(index_second)};
        ret = signer_second;
        ret["account_indexs"] = QJsonArray::fromStringList(accountIndexs);
        // Next expected key_index should be the first slot
        ret["key_index"] = key_index_first;
        // Indicate current filled slot (first missing -> 0)
        ret["account_index"] = 0;
    }

    // Always provide both key indices for the logical slot
    ret["key_indices"] = QJsonArray::fromVariantList({key_index_first, key_index_second});

    // hasSecond denotes whether the second slot is already present
    const QJsonArray ret_accountIndexs = ret.value("account_indexs").toArray();
    if (!ret_accountIndexs.isEmpty()) {
        ret["has"] = !ret_accountIndexs.contains("X");
        ret["hasSecond"] = !ret_accountIndexs.contains("Y");
    }
    ret["wallet_type"] = wallet_type;
    ret["group_id"] = groupId();
    return ret;
}

void QGroupDashboard::UpdateKeys(const QJsonObject &data) {
    m_policy = data["onchain_inheritance_policy"].toObject();
    if (isConfigurablePolicy()) {
        UpdateConfigurableKeys(data);
        return;
    }
    m_primaryPolicy.clear();
    m_fallbackPolicies.clear();
    m_generalValidationErrors.clear();
    QJsonObject wallet_config = data["wallet_config"].toObject();
    QString wallet_type = data["wallet_type"].toString();
    bool allow_inheritance = wallet_config["allow_inheritance"].toBool();
    int n = m_nInfo = wallet_config["n"].toInt();
    int m = m_mInfo = wallet_config["m"].toInt();
    DBG_INFO << data;
    m_allow_inheritance = allow_inheritance;
    bool required_server_key = wallet_config["required_server_key"].toBool();

    QJsonArray signers = data["signers"].toArray();
    QString our_id = getOurId();
    QJsonArray signers_tmp = signers;
    signers = {};
    for (int i = 0; i < n; i++) {
        QJsonObject signer = CreateAccountIndexAndKeyIndices(signers_tmp, i);
        auto tmp = createOrUpdateSignerInfo(signer, i);
        signers.append(tmp);
    }
    emit WalletsMng->signalUpdateSigner();

    QList<QJsonObject> tmp_keys;

    bool is_wallet_2_of_4 = (m == 2 && n == 4);
    bool is_wallet_3_of_5 = (m == 3 && n == 5);
    int last_index = required_server_key ? n - 1 : n;
    bool is_premier = CLIENT_INSTANCE->isByzantinePremier() || isPremierGroup();
    bool hasServer = !CLIENT_INSTANCE->isFinney();
    DBG_INFO << is_premier << allow_inheritance << m_mInfo << m_nInfo;
    // Improved logic for assigning inheritance and server key properties
    for (int i = 0; i < signers.size(); i++) {
        QJsonObject obj = signers.at(i).toObject();
        // Assign inheritance keys based on wallet type and conditions
        if (is_wallet_2_of_4 && i == 0 && allow_inheritance && !is_premier) {
            obj["is_inheritance"] = true;
        } else if (is_wallet_3_of_5 && (i == 0 || i == 1) && allow_inheritance && !is_premier) {
            obj["is_inheritance"] = true;
        }

        // Assign server key properties if required
        if (i == last_index && required_server_key && hasServer) {
            bool has = obj["has"].toBool();
            if (!has) {
                obj["type"] = "SERVER";
                obj["has"] = false;
            }
        }

        DBG_INFO << obj;
        tmp_keys.insert(i, obj);
    }
    QJsonArray array;
    for (const QJsonObject &obj : tmp_keys) {
        array.append(obj);
    }
    m_keys = array;
    emit draftWalletChanged();

    ServiceSetting::instance()->CreateAssignAvailableSigners(wallet_type);
}

void QGroupDashboard::UpdateReplacementKeys(const QJsonObject &data) {
    QJsonObject wallet_config = data["wallet_config"].toObject();
    QString wallet_type = data["wallet_type"].toString();
    bool allow_inheritance = wallet_config["allow_inheritance"].toBool();
    int n = m_nInfo = wallet_config["n"].toInt();
    int m = m_mInfo = wallet_config["m"].toInt();
    DBG_INFO << data;
    m_allow_inheritance = allow_inheritance;
    bool required_server_key = wallet_config["required_server_key"].toBool();

    QJsonArray signers = data["signers"].toArray();
    QString our_id = getOurId();
    QJsonArray signers_tmp = signers;
    signers = {};
    for (int i = 0; i < n; i++) {
        QJsonObject signer = CreateAccountIndexAndKeyIndices(signers_tmp, i);
        QString xfp = signer.value("xfp").toString();
        QJsonObject replacementSigner = GetSigerReplacement(xfp);
        if (!replacementSigner.isEmpty()) {
            QJsonArray replacements = replacementSigner["replacements"].toArray();
            QJsonObject new_signer = CreateAccountIndexAndKeyIndices(replacements, i);
            new_signer["replacements"] = replacements;
            auto tmp = createOrUpdateSignerInfo(new_signer, i);
            tmp["old_singer"] = signer;
            signers.append(tmp);
        } else {
            auto tmp = createOrUpdateSignerInfo(signer, i);
            tmp["replacements"] = QJsonArray();
            QJsonObject sub_singer = CreateAccountIndexAndKeyIndices(QJsonArray(), i);
            tmp["sub_singer"] = sub_singer;
            signers.append(tmp);
        }
    }
    m_replaceKeys = signers;
    emit replacementKeysChanged();
    DBG_INFO << m_replaceKeys;
    ServiceSetting::instance()->CreateAssignAvailableSigners(wallet_type);
}

bool QGroupDashboard::GetKeyReplacementStatus() {
    QJsonObject output;
    QString errormsg;
    bool ret{false};
    if (isUserWallet()) {
        ret = Draco::instance()->GetKeyReplacementStatus(wallet_id(), output, errormsg);
    } else {
        ret = Byzantine::instance()->GetKeyReplacementStatus(groupId(), wallet_id(), output, errormsg);
    }
    if (ret) {
        DBG_INFO << output;
        m_keyReplacementInfo = output["status"].toObject();
        if (isConfigurableReplacement()) {
            UpdateConfigurableReplacementKeys();
        } else {
            m_replacePolicy.clear();
            preparingKeyTobeReplaced();
        }
    }
    return ret;
}

void QGroupDashboard::CorrectCurrentSignerInfoForReplacementKey(const QString &xfp) {
    int index_of_xfp = -1;
    ;
    for (int i = 0; i < m_replaceKeys.size(); i++) {
        QJsonObject signer = m_replaceKeys.at(i).toObject();
        QJsonArray replacements = signer["replacements"].toArray();
        QJsonObject old_singer = signer["old_singer"].toObject();
        if (replacements.size() == 0) {
            if (qUtils::strCompare(signer["xfp"].toString(), xfp)) {
                index_of_xfp = i;
                break;
            }
        } else {
            if (qUtils::strCompare(old_singer["xfp"].toString(), xfp)) {
                index_of_xfp = i;
                break;
            }
        }
    }
    DBG_INFO << index_of_xfp;
    startReplaceKeyAtIndex(index_of_xfp);
}

QJsonObject QGroupDashboard::GetSigerReplacement(const QString &xfp) {
    auto signers = m_keyReplacementInfo["signers"].toArray();
    for (auto js : signers) {
        QJsonObject signer = js.toObject();
        if (qUtils::strCompare(signer["xfp"].toString(), xfp)) {
            return signer;
        }
    }
    return QJsonObject();
}

QMap<QString, QVariant> QGroupDashboard::requestBodyUploadBackupFile(const QString &xfp, const QString &filePath) {
    QString file_path = qUtils::QGetFilePath(filePath);
    QMap<QString, QVariant> body;
    QSingleSignerPtr single = AppModel::instance()->remoteSignerListPtr()->getSingleSignerByFingerPrint(xfp);
    if (single.isNull()) {
        QMasterSignerPtr master = AppModel::instance()->masterSignerListPtr()->getMasterSignerByXfp(xfp);
        if (master.isNull()) {
            QJsonObject json = GetDraftSigner(xfp);
            if (json.isEmpty()) {
                json = GetSigner(xfp);
            }
            DBG_INFO << json;
            body["key_name"] = json["name"].toString();
            body["key_type"] = json["type"].toString();
            body["key_xfp"] = json["xfp"].toString();
            QJsonObject tapsigner = json["tapsigner"].toObject();
            body["card_id"] = tapsigner["card_id"].toString();
            body["file"] = file_path;
        } else {
            body["key_name"] = master->name();
            body["key_type"] = qUtils::GetSignerTypeString(master->originMasterSigner().get_type());
            ;
            body["key_xfp"] = master->fingerPrint();
            body["card_id"] = master->devicePtr()->cardId();
            body["file"] = file_path;
        }
    } else {
        body["key_name"] = single->name();
        body["key_type"] = qUtils::GetSignerTypeString(single->originSingleSigner().get_type());
        ;
        body["key_xfp"] = single->fingerPrint();
        body["card_id"] = single->cardId();
        body["file"] = file_path;
    }
    QMap<QString, QVariant> filteredMap;
    for (auto it = body.constBegin(); it != body.constEnd(); ++it) {
        if (it.value().isValid() && !it.value().toString().isEmpty()) {
            filteredMap.insert(it.key(), it.value());
        }
    }
    return filteredMap;
}

bool QGroupDashboard::ReplacementUploadBackupFile(const QString &xfp, const QString &filePath) {
    if (mTimer != nullptr) {
        AppModel::instance()->setAddSignerPercentage(1);
        mTimer->start(100);
    }
    DBG_INFO << xfp << filePath;
    QJsonObject output;
    QString error_msg = "";
    QMap<QString, QVariant> body = requestBodyUploadBackupFile(xfp, filePath);
    DBG_INFO << wallet_id();
    bool ret{false};
    if (isUserWallet()) {
        ret = Draco::instance()->ReplacementUploadBackupFile(wallet_id(), servicesTagPtr()->passwordToken(), body, output, error_msg);
    } else {
        ret = Byzantine::instance()->ReplacementUploadBackupFile(groupId(), wallet_id(), servicesTagPtr()->passwordToken(), body, output, error_msg);
    }
    if (ret) {
        // NOTE (assumed field name, needs backend confirmation): "key_checksum" used to verify ENCRYPTED_BACKUP later.
        m_lastUploadedBackupChecksum = output.value("key_checksum").toString();
        emit lastUploadedBackupChecksumChanged();
        updateSuccess();
    } else {
        // Defensive: clear stale checksum on failed upload so a later verify can't reuse it.
        m_lastUploadedBackupChecksum.clear();
        emit lastUploadedBackupChecksumChanged();
        updateFail();
    }
    return ret;
}

bool QGroupDashboard::DraftWalletUploadBackupFile(const QString &xfp, const QString &filePath) {
    if (mTimer != nullptr) {
        AppModel::instance()->setAddSignerPercentage(1);
        mTimer->start(100);
    }
    DBG_INFO << xfp << filePath;
    QJsonObject output;
    QString error_msg = "";
    QMap<QString, QVariant> body = requestBodyUploadBackupFile(xfp, filePath);
    bool ret{false};
    if (isUserWallet() || isUserDraftWallet()) {
        ret = Draco::instance()->DraftWalletUploadBackupFile(body, output, error_msg);
    } else {
        ret = Byzantine::instance()->DraftWalletUploadBackupFile(groupId(), body, output, error_msg);
    }
    if (ret) {
        m_lastUploadedBackupChecksum = output.value("key_checksum").toString();
        emit lastUploadedBackupChecksumChanged();
        updateSuccess();
    } else {
        // Defensive: same reasoning as ReplacementUploadBackupFile.
        m_lastUploadedBackupChecksum.clear();
        emit lastUploadedBackupChecksumChanged();
        updateFail();
    }
    return ret;
}

QJsonObject QGroupDashboard::myInfo() const {
    return m_myInfo;
}

void QGroupDashboard::setMyInfo(const QJsonObject &myInfo) {
    m_myInfo = myInfo;
    emit groupInfoChanged();
}

bool QGroupDashboard::register_wallet() {
    if (auto dummy = groupDummyTxPtr()) {
        QString current_xfp = dummy->currentXfp();
        return xfpExport(current_xfp);
    }
    return false;
}

bool QGroupDashboard::isLocked() const {
    return groupInfo().contains("is_locked") ? groupInfo()["is_locked"].toBool() : false;
}

bool QGroupDashboard::registerKeyDone() {
    QJsonObject payload = alertJson()["payload"].toObject();
    if (payload.contains("register_key_xfps")) {
        QStringList register_key_xfps = payload["register_key_xfps"].toVariant().toStringList();
        bool ret = m_registered_key_xfps.size() == register_key_xfps.size() && m_registered_key_xfps.size() > 0;
        if (ret) {
            dismissAlert();
        } else if (register_key_xfps.size() == 0) {
            dismissAlert();
        }
        return ret;
    }
    return false;
}

bool QGroupDashboard::registerKeyNext() {
    QWalletPtr w = walletInfoPtr();
    if (w.isNull())
        return false;
    nunchuk::WalletType wallet_type = w->nunchukWallet().get_wallet_type();
    QJsonObject payload = alertJson()["payload"].toObject();
    QStringList register_key_xfps = payload["register_key_xfps"].toVariant().toStringList();
    QStringList::iterator not_register =
        std::find_if_not(register_key_xfps.begin(), register_key_xfps.end(), [this](QString xfp) { return m_registered_key_xfps.contains(xfp); });
    if (not_register != register_key_xfps.end()) {
        m_registered_key_xfps.append(*not_register);
        if (wallet_type == nunchuk::WalletType::MINISCRIPT) {
            setConfigFlow("register-wallet-hardware");
            registerKeyDone();
            DBG_INFO << "GROUP_WALLET_SETUP " << "register-wallet-hardware";
            return true;
        } else {
            return xfpExport(*not_register);
        }
    }
    return false;
}

QString QGroupDashboard::alertId() const {
    return alertJson()["id"].toString();
}

void QGroupDashboard::proceedpayload() {
    int flow = alertJson()["type"].toInt();
    setFlow(flow);
}

bool QGroupDashboard::canEntryClickAlert() {
    QJsonObject payload = alertJson()["payload"].toObject();
    DBG_INFO << ".qml " << IntToString(flow()) << alertJson();
    QString dummy_transaction_id = payload["dummy_transaction_id"].toString();
    QString xfp = payload["xfp"].toString();
    // BUGFIX: dummyXfp locks the Sign button to ONE specific key (see
    // BaseTransaction::updateSignaturesForDummyTx). That's correct only for per-key
    // health-check/claim-key alerts; group-signing alerts (inheritance plan, server key,
    // etc.) need ANY eligible key to sign, so don't lock/carry over xfp for those -
    // otherwise an unrelated "xfp" left in the payload wrongly hides the Sign button for
    // every key except that one (e.g. missing Sign button on inheritance-plan dummy tx).
    AlertEnum::E_Alert_t alertFlow = (AlertEnum::E_Alert_t)flow();
    bool isSingleKeyFlow = (alertFlow == AlertEnum::E_Alert_t::HEALTH_CHECK_REQUEST ||
                            alertFlow == AlertEnum::E_Alert_t::HEALTH_CHECK_PENDING ||
                            alertFlow == AlertEnum::E_Alert_t::HEALTH_CHECK_REMINDER ||
                            alertFlow == AlertEnum::E_Alert_t::GROUP_WALLET_SETUP);
    if (auto dummy = groupDummyTxPtr()) {
        dummy->setCurrentXfp(isSingleKeyFlow ? xfp : QString());
    }
    if (!dummy_transaction_id.isEmpty()) {
        if (healthPtr()) {
            healthPtr()->HealthCheckPendingForTx(dummy_transaction_id);
        }
    }
    switch ((AlertEnum::E_Alert_t)flow()) {
    case AlertEnum::E_Alert_t::GROUP_WALLET_SETUP: {
        if (hasWallet()) {
            GetWalletInfo();
        }
        QStringList register_key_xfps = payload["register_key_xfps"].toVariant().toStringList();
        bool isClaimkey = payload["claim_key"].toBool();
        bool isRegisterkey = register_key_xfps.size() > 0;
        if (isClaimkey) {
            GetHealthCheckInfo();
            this->setConfigFlow("register-claim");
            return true;
        } else if (isRegisterkey) {
            return registerKeyNext();
        } else {
            this->setConfigFlow("accessing-wallet-configuration");
            return true;
        }
    }
    case AlertEnum::E_Alert_t::CHANGE_TIMELOCK_TYPE:
    case AlertEnum::E_Alert_t::WALLET_PENDING:
    case AlertEnum::E_Alert_t::GROUP_WALLET_PENDING: {
        GetDraftWalletInfo();
        if (hasWallet()) {
            GetWalletInfo();
        }
        return true;
    }
    case AlertEnum::E_Alert_t::KEY_RECOVERY_APPROVED: {
        QString key_xfp = payload["key_xfp"].toString();
        return servicesTagPtr()->keyRecoveryPtr()->UserKeysRecoveryKey(key_xfp);
    }
    case AlertEnum::E_Alert_t::RECURRING_PAYMENT_CANCELATION_PENDING: {
        if (auto payment = recurringPaymentPtr()) {
            payment->CancelPaymentFromAlert();
        }
        return true;
    }
    case AlertEnum::E_Alert_t::RECURRING_PAYMENT_REQUEST: {
        if (auto payment = recurringPaymentPtr()) {
            payment->CreatePaymentFromAlert();
        }
        return true;
    }
    case AlertEnum::E_Alert_t::CHANGE_EMAIL_REQUEST:
    case AlertEnum::E_Alert_t::HEALTH_CHECK_REMINDER:
    case AlertEnum::E_Alert_t::UPDATE_SECURITY_QUESTIONS:
    case AlertEnum::E_Alert_t::CREATE_INHERITANCE_PLAN_SUCCESS:
    case AlertEnum::E_Alert_t::KEY_RECOVERY_REQUEST:
    case AlertEnum::E_Alert_t::CREATE_INHERITANCE_PLAN:
    case AlertEnum::E_Alert_t::UPDATE_INHERITANCE_PLAN:
    case AlertEnum::E_Alert_t::CANCEL_INHERITANCE_PLAN:
    case AlertEnum::E_Alert_t::UPDATE_SERVER_KEY:
    case AlertEnum::E_Alert_t::REQUEST_INHERITANCE_PLANNING:
    case AlertEnum::E_Alert_t::HEALTH_CHECK_PENDING:
    case AlertEnum::E_Alert_t::BACKUP_WALLET:
    case AlertEnum::E_Alert_t::HEALTH_CHECK_REQUEST: {
        if (hasWallet()) {
            GetWalletInfo();
        }
        return true;
    }
    case AlertEnum::E_Alert_t::TRANSACTION_SIGNATURE_REQUEST: {
        return true;
    }
    case AlertEnum::E_Alert_t::KEY_REPLACEMENT_PENDING: {
        auto signer = GetSigner(xfp);
        payload["keyname"] = signer["name"].toString();
        QJsonArray tags = signer["tags"].toArray();
        bool is_inheritance = signer["tapsigner"].toObject()["is_inheritance"].toBool() || tags.contains("INHERITANCE");
        payload["is_inheritance"] = is_inheritance;
        payload["key_index"] = signer["key_index"].toInt();
        auto alert = alertJson();
        alert["payload"] = payload;
        setAlertId(alert);
        GetKeyReplacementStatus();
        CorrectCurrentSignerInfoForReplacementKey(xfp);
        return true;
    }
    case AlertEnum::E_Alert_t::KEY_TIMELOCK_UPDATE_PENDING: {
        auto alert = alertJson();
        setAlertId(alert);
        if (canReplaceKey()) {
            QMap<QString, QVariant> data;
            data["state_id"] = E::STATE_ID_SCR_DASHBOARD_ALERT_INFO;
            data["wallet_id"] = wallet_id();
            QEventProcessor::instance()->sendEvent(E::EVT_REENTER_YOUR_PASSWORD_REQUEST, data);
        }
        GetKeyReplacementStatus();
        return false;
    }
    default:
        break;
    }
    return false;
}

bool QGroupDashboard::allowInheritance() const {
    return m_allow_inheritance;
}

int QGroupDashboard::inheritanceCount() const {
    return m_inheritanceCount;
}

void QGroupDashboard::setInheritanceCount(int count) {
    if (m_inheritanceCount == count)
        return;
    m_inheritanceCount = count;
    emit inheritanceCountChanged();
}

void QGroupDashboard::GetGroupChat() {
    QJsonObject output;
    QString error_msg = "";
    bool ret = Byzantine::instance()->GetGroupChat(groupId(), output, error_msg);
    if (ret) {
        DBG_INFO << output;
        QJsonObject chat = output["chat"].toObject();
        QJsonObject history_period = chat["history_period"].toObject();
        QString id = history_period["id"].toString();
        setHistoryPeriodId(id);
    } else {
        // Show error
        DBG_INFO << error_msg;
    }
}

void QGroupDashboard::UpdateGroupChat(const QString &history_period_id) {
    QJsonObject output;
    QString error_msg = "";
    bool ret = Byzantine::instance()->UpdateGroupChat(groupId(), history_period_id, output, error_msg);
    if (ret) {
        DBG_INFO << output;
        QJsonObject chat = output["chat"].toObject();
        QJsonObject history_period = chat["history_period"].toObject();
        QString id = history_period["id"].toString();
        setHistoryPeriodId(id);
        QString room_id = chat["room_id"].toString();
        double duration_in_millis = history_period["duration_in_millis"].toDouble();
        ClientController::instance()->updateMessageMaxLifeTime(room_id, duration_in_millis);
        // show toast success
        AppModel::instance()->showToast(0, "Chat settings updated", EWARNING::WarningType::SUCCESS_MSG);
    } else {
        // Show error
        DBG_INFO << error_msg;
    }
}

QString QGroupDashboard::historyPeriodId() const {
    return mHistoryPeriodId;
}

void QGroupDashboard::setHistoryPeriodId(const QString &newHistoryPeriodId) {
    if (mHistoryPeriodId == newHistoryPeriodId)
        return;

    mHistoryPeriodId = newHistoryPeriodId;
    emit historyPeriodIdChanged();
}

void QGroupDashboard::getChatInfo() {
    QPointer<QGroupDashboard> safeThis(this);
    QtConcurrent::run([safeThis]() {
        if (!safeThis)
            return;
        QJsonObject output;
        QString error_msg = "";
        bool ret = Byzantine::instance()->GetCurrentGroupChat(safeThis->groupId(), output, error_msg);
        if (ret) {
            DBG_INFO << output;
            if (output.contains("chat")) {
                QJsonObject chat = output["chat"].toObject();
                QString room_id = chat["room_id"].toString();
                DBG_INFO << room_id;
                ret = (room_id != "");
            }
        }
        // setGroupChatExisted emits a NOTIFY signal — must run on main thread.
        QMetaObject::invokeMethod(
            safeThis,
            [safeThis, ret]() {
                if (safeThis)
                    safeThis->setGroupChatExisted(ret);
            },
            Qt::QueuedConnection);
    });
}

bool QGroupDashboard::groupChatExisted() {
    return m_groupChatExisted;
}

void QGroupDashboard::setGroupChatExisted(bool existed) {
    if (m_groupChatExisted != existed) {
        m_groupChatExisted = existed;
        emit groupChatExistedChanged();
    }
}

bool QGroupDashboard::EditGroupMembers() {
    QJsonObject output;
    QString error_msg = "";
    bool ret = Byzantine::instance()->EditGroupMembers(groupId(), servicesTagPtr()->confirmCodeNonceBody(), {}, servicesTagPtr()->passwordToken(),
                                                       servicesTagPtr()->secQuesToken(), servicesTagPtr()->confirmToken(), output, error_msg);
    if (ret) {
        DBG_INFO << output;
        QEventProcessor::instance()->sendEvent(E::EVT_ONS_CLOSE_REQUEST);
        GetMemberInfo();
    }
    return ret;
}

bool QGroupDashboard::CalculateRequireSignaturesForEditingMembers() {
    QJsonObject output;
    QString error_msg = "";
    bool ret = Byzantine::instance()->CalculateRequireSignaturesForEditingMembers(groupId(), bodyEditMembers(), output, error_msg);
    if (ret) {
        DBG_INFO << output;
        QJsonObject resultObj = output["result"].toObject();
        servicesTagPtr()->setReqiredSignatures(resultObj);
        auto info = servicesTagPtr()->reqiredSignaturesInfo();
        if (info.type == (int)REQUIRED_SIGNATURE_TYPE_INT::CONFIRMATION_CODE) {
            if (RequestConfirmationCodeEditMembers()) {
                emit editMembersSuccessChanged();
            }
        } else if (info.type == (int)REQUIRED_SIGNATURE_TYPE_INT::SECURITY_QUESTION) {
            emit editMembersSuccessChanged();
        } else {
            QString message = QString("Not Support Dummy Transaction");
            AppModel::instance()->showToast(0, message, EWARNING::WarningType::ERROR_MSG);
        }
    }
    return ret;
}

bool QGroupDashboard::requestStartKeyReplacement(const QString &tag) {
    return QSignerManagement::instance()->requestStartKeyReplacement(tag, registerAddKey);
}

bool QGroupDashboard::requestStartKeyCreate(const QString &tag, bool isFirst) {
    DBG_INFO << "isFirst:" << isFirst << "tag:" << tag;
    if (!isFirst) {
        QSignerManagement::instance()->requestStartKeyCreate(tag, registerAddKey);
    } else {
        QSignerManagement::instance()->clearState();
        QSignerManagement::instance()->clearExecute();
        registerAddKey();
        qApp->setOverrideCursor(QCursor(kBusyCursorShape));
        runInConcurrent(
            []() -> bool {
                auto draftWallet = QAssistedDraftWallets::IsByzantine() ? dynamic_cast<QAssistedDraftWallets *>(QGroupWallets::instance())
                                                                        : dynamic_cast<QAssistedDraftWallets *>(QUserWallets::instance());
                auto currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
                QString xfp = currentSignerInfo.value("xfp").toString();
                QString account1Path = draftWallet->bip32path(xfp, 1);
                draftWallet->newAccountIndexCached(xfp, 1);
                if (!account1Path.isEmpty()) {
                    bool ret = draftWallet->requestAddOrReplacementWithIndex(xfp, 1);
                    QEventProcessor::instance()->sendEvent(E::EVT_ADD_HARDWARE_KEY_REQUEST);
                } else {
                    draftWallet->resultAddOrUpdateAKeyToDraftWallet("eSCREEN_REFRESH_DEVICE", true);
                    QEventProcessor::instance()->sendEvent(E::EVT_ADD_HARDWARE_KEY_REQUEST);
                }
                return true;
            },
            [](bool ret) { qApp->restoreOverrideCursor(); });
    }
    return true;
}

void registerAddKey() {
    auto masterFunc = []() -> bool {
        auto draftWallet = QAssistedDraftWallets::IsByzantine() ? dynamic_cast<QAssistedDraftWallets *>(QGroupWallets::instance())
                                                                : dynamic_cast<QAssistedDraftWallets *>(QUserWallets::instance());
        if (!draftWallet) {
            return false;
        }

        QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
        const QString xfp = currentSignerInfo.value("xfp").toString();
        if (xfp.isEmpty()) {
            return false;
        }

        // Normal case: add/reuse at computed index
        return draftWallet->requestAddOrReplacementBothIndicesIfPossible(xfp);
    };

    auto masterFuncClaimInheritance = []() -> bool {
        QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
        const QString xfp = currentSignerInfo.value("xfp").toString();
        if (xfp.isEmpty()) {
            return false;
        }

        return ServiceSetting::instance()->servicesTagPtr()->requestDownloadWalletWithIndexAsync(xfp);
    };
    bool onlyUseForClaim = QSignerManagement::instance()->currentSignerJs().value("onlyUseForClaim").toBool();
    DBG_INFO << "onlyUseForClaim:" << onlyUseForClaim;
    QSignerManagement::instance()->registerCreateMasterSigner(onlyUseForClaim ? masterFuncClaimInheritance : masterFunc);
}

void QGroupDashboard::requestHealthCheck(const QString &xfp) {
    if (auto wallet = walletInfoPtr()) {
        setConfigFlow("health-check-procedure");
        setFlow((int)AlertEnum::E_Alert_t::HEALTH_CHECK_STATUS);
        AppModel::instance()->setWalletInfo(wallet);
        QGroupWallets::instance()->setDashboardInfo(wallet);
        QEventProcessor::instance()->sendEvent(E::EVT_HEALTH_CHECK_STARTING_REQUEST);
        if (auto health = healthPtr()) {
            health->HealthCheckForKey(xfp);
        }
    }
}

bool QGroupDashboard::requestByzantineChat() {
    if (!groupInfo().empty()) {
        QStringList invitees_id;
        QStringList invitees_name;
        QString group_id = groupId();
        QJsonArray members = groupInfo()["members"].toArray();
        DracoUser me = CLIENT_INSTANCE->getMe();
        for (QJsonValue js : members) {
            QJsonObject member = js.toObject();
            QString chat_id = member["user"].toObject()["chat_id"].toString();
            QString chat_name = member["user"].toObject()["name"].toString();
            if (!qUtils::strCompare(chat_id, me.chat_id)) {
                QString chat_id = member["user"].toObject()["chat_id"].toString();
                QString chat_name = member["user"].toObject()["name"].toString();
                if (chat_id != "") {
                    invitees_id << chat_id;
                    invitees_name << chat_name;
                }
            }
        }
        if (hasWallet()) {
            QString wallet_name = AppModel::instance()->walletInfo() ? AppModel::instance()->walletInfo()->walletName() : "";
            if (wallet_name != "") {
                invitees_name.clear();
                invitees_name.append(wallet_name);
            }
        }
        DBG_INFO << invitees_id << invitees_name << historyPeriodId();
        if (invitees_id.size() > 0) {
            CLIENT_INSTANCE->createRoomByzantineChat(invitees_id, invitees_name, group_id, "");
        }
    }
    return true;
}

void QGroupDashboard::byzantineRoomCreated(QString room_id, QString group_id, bool existed) {
    if (isUserWallet())
        return;
    QEventProcessor::instance()->sendEvent(E::EVT_GOTO_HOME_CHAT_TAB);
    if (qUtils::strCompare(group_id, groupId()) && room_id != "" && !existed) {
        DBG_INFO << room_id << existed;
        QJsonObject output;
        QString error_msg = "";
        bool ret = Byzantine::instance()->CreateGroupChat(groupId(), room_id, output, error_msg);
        if (!ret) {
            // TBD
        }
        getChatInfo();
    }
}

void QGroupDashboard::byzantineRoomDeleted(QString room_id, QString group_id) {
    if (isUserWallet())
        return;
    if (qUtils::strCompare(group_id, groupId())) {
        DBG_INFO << room_id << group_id;
        QJsonObject output;
        QString error_msg = "";
        bool ret = Byzantine::instance()->DeleteGroupChat(group_id, output, error_msg);
        if (!ret) {
            DBG_INFO << output << error_msg;
        }
    }
}

void QGroupDashboard::requestShowLetAddYourKeys() {
    if (m_keyReplacementInfo.isEmpty()) {
        setFlow((int)AlertEnum::E_Alert_t::WALLET_PENDING);
    } else {
        setFlow((int)AlertEnum::E_Alert_t::KEY_TIMELOCK_UPDATE_PENDING);
    }
    DBG_INFO << "requestShowLetAddYourKeys: " << m_keyReplacementInfo.isEmpty() << flow();
    QEventProcessor::instance()->sendEvent(E::EVT_SHOW_GROUP_WALLET_CONFIG_REQUEST);
}

void QGroupDashboard::requestShowReplacementKey() {
    setFlow((int)AlertEnum::E_Alert_t::KEY_REPLACEMENT_PENDING);
    QEventProcessor::instance()->sendEvent(E::EVT_SHOW_GROUP_WALLET_CONFIG_REQUEST);
}

bool QGroupDashboard::isDowngrade(QString email_or_username, QString roleNew) {
    QString roleOld = "";
    for (auto js : groupInfo()["members"].toArray()) {
        auto email_or_username_tmp = js.toObject()["email_or_username"].toString();
        if (qUtils::strCompare(email_or_username, email_or_username_tmp)) {
            roleOld = js.toObject()["role"].toString();
        }
    }
    DBG_INFO << email_or_username << roleOld << roleNew;
    if (roleOld.isEmpty())
        return false;

    static QMap<QString, int> maps = {{"MASTER", 1},   {"ADMIN", 2},    {"KEYHOLDER", 3}, {"KEYHOLDER_LIMITED", 4}, {"FACILITATOR_ADMIN", 5},
                                      {"OBSERVER", 6}, {"CUSTOMIZE", 7}};
    if (qUtils::strCompare(roleOld, "FACILITATOR_ADMIN") && qUtils::strCompare(myRole(), "FACILITATOR_ADMIN")) {
        return false;
    }
    return maps[roleOld] < maps[roleNew] && qUtils::strCompare(myRole(), "FACILITATOR_ADMIN");
}

void QGroupDashboard::updateProgress() {
    int current = AppModel::instance()->getAddSignerPercentage();
    if (current + 20 < 100) {
        AppModel::instance()->setAddSignerPercentage(current + 10);
    }
}

void QGroupDashboard::updateSuccess() {
    AppModel::instance()->setAddSignerPercentage(100);
    mTimer->stop();
}

void QGroupDashboard::updateFail() {
    AppModel::instance()->setAddSignerPercentage(-1);
    mTimer->stop();
}

void QGroupDashboard::markRead() {
    MarkAlertAsRead(alertId());
}

void QGroupDashboard::requestBackupColdcard(QVariant msg) {
    QMap<QString, QVariant> maps = msg.toMap();
    QString type = maps["type"].toString();
    DBG_INFO << maps;
    if (type == "import-encrypted-backup") {
        QString currentFile = maps["currentFile"].toString();
        QString selectXfp = maps["fingerPrint"].toString();
        if (selectXfp.isEmpty()) {
            QJsonObject currentSignerInfo = QSignerManagement::instance()->currentSignerJs();
            selectXfp = currentSignerInfo.value("xfp").toString();
        }
        if (canReplaceKey()) {
            ReplacementUploadBackupFile(selectXfp, currentFile);
        } else {
            DraftWalletUploadBackupFile(selectXfp, currentFile);
        }
    } else if (type == "open-import-encrypted-backup") {
        AppModel::instance()->setAddSignerPercentage(0);
    }
}

void QGroupDashboard::startAddKeyAtIndex(int index) {
    if (index < 0 || index >= m_keys.size())
        return;
    QJsonObject key = m_keys.at(index).toObject();
    QSignerManagement::instance()->setCurrentSigner(key);
}

void QGroupDashboard::startChangeKeyAtIndex(int index) {
    if (index < 0 || index >= m_keys.size())
        return;
    QJsonObject key = m_keys.at(index).toObject();
    QJsonObject change;
    for (const QString &field : {"key_index", "key_indices", "wallet_type", "group_id", "section", "fallback_index", "card_index", "flat_index",
                                 "single_account", "card_account_index", "account_index_by_xfp", "is_inheritance"}) {
        if (key.contains(field)) {
            change[field] = key.value(field);
        }
    }
    change["has"] = false;
    change["hasSecond"] = true;
    change["account_indexs"] = QJsonArray{QString("X")};
    change["new_account_index"] = key.value("card_account_index").toInt(-1) < 0 ? 0 : key.value("card_account_index").toInt();
    QSignerManagement::instance()->setCurrentSigner(change);
}

void QGroupDashboard::startReplaceKeyAtIndex(int index) {
    if (index < 0 || index >= m_replaceKeys.size())
        return;

    QJsonObject key = m_replaceKeys.at(index).toObject();
    QJsonArray replacements = key["replacements"].toArray();
    if (replacements.size() > 0) {
        QSignerManagement::instance()->setCurrentSigner(key);
        QJsonObject old_singer = key["old_singer"].toObject();
        QJsonObject payload;
        payload["xfp"] = old_singer["xfp"].toString();
        auto alert = alertJson();
        alert["payload"] = payload;
        setAlertId(alert);
    } else {
        QJsonObject sub_singer = key["sub_singer"].toObject();
        sub_singer["notAllowDisplayKeySameXfp"] = true;
        sub_singer["xfp"] = key["xfp"].toString();
        QSignerManagement::instance()->setCurrentSigner(sub_singer);
        QJsonObject payload;
        payload["xfp"] = key["xfp"].toString();
        auto alert = alertJson();
        alert["payload"] = payload;
        setAlertId(alert);
    }
}

bool QGroupDashboard::deviceExport(const QStringList tags, nunchuk::SignerType type) {
    bool ret{true};
    if (type == nunchuk::SignerType::COLDCARD_NFC || tags.contains("COLDCARD")) {
        setConfigFlow("register-COLDCARD");
    } else if (tags.contains("BITBOX")) {
        setConfigFlow("register-BitBox");
    } else if (type == nunchuk::SignerType::AIRGAP) {
        setConfigFlow("register-gapped-device");
    } else {
        ret = false;
        QString errormsg = "This device not support register wallet via QR and file";
        AppModel::instance()->showToast(0, errormsg, EWARNING::WarningType::ERROR_MSG);
    }
    return ret;
}

bool QGroupDashboard::xfpExport(const QString xfp) {
    QWalletPtr w = walletInfoPtr();
    if (w.isNull())
        return false;
    nunchuk::Wallet wallet = w->nunchukWallet();
    nunchuk::SingleSigner signer = *std::find_if(wallet.get_signers().begin(), wallet.get_signers().end(),
                                                 [xfp](const nunchuk::SingleSigner &s) { return s.get_master_fingerprint() == xfp.toStdString(); });
    QStringList tags;
    for (auto tag : signer.get_tags()) {
        tags.append(QString::fromStdString(SignerTagToStr(tag)));
    }
    return deviceExport(tags, signer.get_type());
}

QJsonObject QGroupDashboard::inviterInfo() const {
    return m_inviterInfo;
}

void QGroupDashboard::setInviterInfo(const QJsonObject &inviterInfo) {
    m_inviterInfo = inviterInfo;
    emit groupInfoChanged();
}

QVariant QGroupDashboard::myInfoModel() const {
    return QVariant::fromValue(myInfo());
}

QString QGroupDashboard::role() const {
    return myInfo()["role"].toString();
}

QString QGroupDashboard::walletunUsedAddress() const {
    return m_walletunUsedAddress;
}

void QGroupDashboard::setWalletunUsedAddress(const QString &walletunUsedAddress) {
    m_walletunUsedAddress = walletunUsedAddress;
    emit walletunUsedAddressChanged();
}

QString QGroupDashboard::configFlow() const {
    return m_configFlow;
}

void QGroupDashboard::setConfigFlow(const QString &configFlow) {
    m_configFlow = configFlow;
    emit configFlowChanged();
}

int QGroupDashboard::flow() const {
    if (auto w = walletInfoPtr()) {
        return w->flow();
    }
    return 0;
}

void QGroupDashboard::setFlow(int flow) {
    if (auto w = walletInfoPtr()) {
        w->setFlow(flow);
    }
}

bool QGroupDashboard::hasWallet() const {
    return wallet_id() != "";
}

bool QGroupDashboard::showDashBoard() {
    if (qUtils::strCompare(myRole(), "KEYHOLDER_LIMITED")) {
        m_showDashBoard = true;
    }
    if (myRole().isEmpty()) {
        auto wallet = AppModel::instance()->walletInfoPtr();
        if (wallet && qUtils::strCompare(wallet->myRole(), "KEYHOLDER_LIMITED")) {
            m_showDashBoard = true;
        }
    }
    return m_showDashBoard;
}

void QGroupDashboard::setShowDashBoard(bool showDashBoard) {
    if (m_showDashBoard == showDashBoard)
        return;
    m_showDashBoard = showDashBoard;
    emit showDashBoardChanged();
}

int QGroupDashboard::mInfo() const {
    return m_mInfo;
}

int QGroupDashboard::nInfo() const {
    return m_nInfo;
}

QJsonObject QGroupDashboard::GetDraftSigner(const QString &xfp) const {
    QJsonArray signers = m_walletDraftInfo["signers"].toArray();
    for (QJsonValue js : signers) {
        QJsonObject signer = js.toObject();
        // BUGFIX: callers can pass a libnunchuk-sourced xfp (lowercase) against this backend
        // JSON (uppercase) - raw == silently never matched.
        if (qUtils::strCompare(signer["xfp"].toString(), xfp)) {
            return signer;
        }
    }
    return {};
}

QJsonObject QGroupDashboard::GetSigner(const QString &xfp) const {
    QJsonArray origin = groupInfo()["members"].toArray();
    QString our_id = "";
    for (auto member : origin) {
        QJsonObject it = member.toObject();
        QString user_id = it["user"].toObject()["id"].toString();
        QString email_or_username = it["email_or_username"].toString();
        if (qUtils::strCompare(ClientController::instance()->getMe().email, email_or_username)) {
            our_id = user_id;
            break;
        }
    }
    for (QJsonValue js : m_signerInfo) {
        QJsonObject signer = js.toObject();
        // BUGFIX: same xfp case mismatch as GetDraftSigner() above - use case-insensitive compare.
        if (qUtils::strCompare(signer["xfp"].toString(), xfp)) {
            QJsonArray tags = signer["tags"].toArray();
            // BUGFIX: "tags" can hold both the hardware tag (BITBOX/JADE/...) and the
            // "INHERITANCE" marker together; blindly taking the last entry picked up
            // "INHERITANCE" instead of the hardware tag, so QSignerBadgeName.qml's tag
            // switch fell through to "Unknown" for inheritance-tagged BitBox/Jade keys.
            signer["tag"] = "";
            for (auto tag : tags) {
                QString tagStr = tag.toString();
                if (tagStr != "INHERITANCE") {
                    signer["tag"] = tagStr;
                }
            }
            signer["account_index"] = qUtils::GetIndexFromPath(signer["derivation_path"].toString());
            signer["signer_type"] = (int)qUtils::GetSignerType(signer["type"].toString());
            auto key = AppModel::instance()->masterSignerListPtr()->getMasterSignerByXfp(xfp);
            if (!key.isNull()) {
                signer["signer_type"] = key->signerType();
                signer["type"] = QString::fromStdString(SignerTypeToStr((nunchuk::SignerType)key->signerType()));
            } else {
                auto key = AppModel::instance()->remoteSignerListPtr()->getSingleSignerByFingerPrint(xfp);
                if (!key.isNull()) {
                    signer["type"] = QString::fromStdString(SignerTypeToStr((nunchuk::SignerType)key->signerType()));
                    signer["signer_type"] = key->signerType();
                }
            }
            signer["signer_is_primary"] = qUtils::isPrimaryKey(xfp);
            QString added_by_user_id = signer["added_by_user_id"].toString();
            signer["ourAccount"] = false;
            if (our_id == added_by_user_id) {
                signer["ourAccount"] = true;
            }
            return signer;
        }
    }
    return {};
}

QVariant QGroupDashboard::health() const {
    // Refresh the strong reference each time health() is called.
    // This ensures the QGroupWalletHealthCheck object cannot be freed by
    // QWalletManagement::clear() while this QGroupDashboard (which may be kept
    // alive via QGroupWallets::mDashboard) still exists and QML still holds the
    // raw pointer returned below.  Without m_healthRef, clear() drops the only
    // QSharedPointer, the object is deleted, and QML's QObjectWrapper becomes a
    // dangling pointer → crash at QQmlData::wasDeleted on the next binding
    // re-evaluation triggered by groupInfoChanged().
    m_healthRef = healthPtr();
    // Return QObject* null explicitly (not invalid QVariant) so QML sees JS null
    // rather than undefined — preserving the same falsy semantics as before while
    // all guards use truthiness checks.
    return QVariant::fromValue<QObject *>(m_healthRef ? m_healthRef.data() : nullptr);
}

void QGroupDashboard::setAlertId(const QString &alertId) {
    QJsonArray array = m_alertInfo["alerts"].toArray();
    for (auto js : array) {
        QJsonObject alert = js.toObject();
        if (alert["id"].toString() == alertId) {
            setAlertId(alert);
        }
    }
}

void QGroupDashboard::setAlertId(const QJsonObject &alert) {
    QJsonObject payload = m_currentAlertInfo["payload"].toObject();
    QJsonObject new_payload = alert["payload"].toObject();
    for (auto it = new_payload.begin(); it != new_payload.end(); ++it) {
        payload[it.key()] = it.value();
    }
    QJsonObject tmp_alert = alert;
    tmp_alert["payload"] = payload;
    DBG_INFO << QString::asprintf("%p", this) << tmp_alert;
    m_currentAlertInfo = tmp_alert;
    emit alertInfoChanged();
}

void QGroupDashboard::setDummyTxAlert(const QJsonObject &dummy_transaction) {
    QJsonObject alert = alertJson();
    QJsonObject payload = alert["payload"].toObject();
    payload["dummy_transaction_id"] = dummy_transaction["id"].toString();
    QJsonObject dummy_payload = dummy_transaction["payload"].toObject();
    for (auto it = dummy_payload.begin(); it != dummy_payload.end(); ++it) {
        payload[it.key()] = it.value();
    }
    payload["pending_signatures"] = dummy_transaction["pending_signatures"].toInt();
    payload["required_signatures"] = dummy_transaction["required_signatures"].toInt();
    alert["payload"] = payload;
    setAlertId(alert);
}

bool QGroupDashboard::CancelRecoveryKey() {
    if (auto dummy = groupDummyTxPtr()) {
        return dummy->CancelDummyTransaction();
    }
    return false;
}

bool QGroupDashboard::CancelKeyReplacement() {
    QJsonObject output;
    QString error_msg = "";
    QJsonObject payload = alertJson()["payload"].toObject();
    QString xfp = payload["xfp"].toString();
    bool can_cancel = payload["can_cancel"].toBool();
    if (can_cancel == false)
        return false;
    bool ret{false};
    if (isUserWallet()) {
        ret = Draco::instance()->CancelKeyReplacement(wallet_id(), xfp, output, error_msg);
    } else {
        ret = Byzantine::instance()->CancelKeyReplacement(groupId(), wallet_id(), xfp, output, error_msg);
    }
    DBG_INFO << ret << error_msg;
    if (ret) {
        // Handle preparing model here.
    } else {
        // Show error
    }
    return ret;
}

bool QGroupDashboard::FinishKeyReplacement(const QJsonObject &requestBody) {
    QJsonObject output{};
    QJsonObject payload = alertJson()["payload"].toObject();
    QString xfp = payload["xfp"].toString();
    QString verifyToken = servicesTagPtr()->passwordToken();
    bool ret{false};
    if (isUserWallet()) {
        ret = Draco::instance()->ReplaceKey(wallet_id(), xfp, verifyToken, requestBody, output);
    } else {
        ret = Byzantine::instance()->ReplaceKey(groupId(), wallet_id(), xfp, verifyToken, requestBody, output);
    }
    DBG_INFO << "requestBody:" << requestBody << "output:" << output << ret;
    if (ret) {
        // Handle preparing model here.
        GetAlertsInfo();
        GetHealthCheckInfo();
        GetKeyReplacementStatus();
        if (isConfigurableReplacement() && replaceSiblingCards(xfp, requestBody)) {
            GetKeyReplacementStatus();
        }
    } else {
        // Show error
        QString error_msg = output.value("message").toString();
        AppModel::instance()->showToast(-1, error_msg, EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool QGroupDashboard::canReplaceKey() {
    auto type = static_cast<AlertEnum::E_Alert_t>(alertJson()["type"].toInt());
    if (type == AlertEnum::E_Alert_t::KEY_REPLACEMENT_PENDING) {
        QJsonObject payload = alertJson()["payload"].toObject();
        return payload["can_replace"].toBool();
    } else if (type == AlertEnum::E_Alert_t::KEY_TIMELOCK_UPDATE_PENDING) {
        return true;
    }
    return false;
}

bool QGroupDashboard::isInheritance() {
    auto type = static_cast<AlertEnum::E_Alert_t>(alertJson()["type"].toInt());
    if (type == AlertEnum::E_Alert_t::KEY_REPLACEMENT_PENDING || type == AlertEnum::E_Alert_t::KEY_TIMELOCK_UPDATE_PENDING) {
        QJsonObject payload = alertJson()["payload"].toObject();
        return payload["is_inheritance"].toBool();
    } else {
        auto signer = QSignerManagement::instance()->currentSignerJs();
        return signer["is_inheritance"].toBool();
    }
}

QStringList QGroupDashboard::getNameSameTag(const QString &tag) {
    QStringList ret;
    for (QJsonValue js : m_signerInfo) {
        QJsonObject signer = js.toObject();
        QJsonArray tagsJs = signer["tags"].toArray();
        if (tagsJs.contains(tag)) {
            ret.append(signer["name"].toString());
        }
    }
    return ret;
}

QString QGroupDashboard::createName(const QString &tag, int &index) {
    QMap<QString, QString> maps;
    maps["COLDCARD"] = "COLDCARD";
    maps["BITBOX"] = "BitBox";
    maps["LEDGER"] = "Ledger";
    maps["TREZOR"] = "Trezor";
    maps["JADE"] = "Jade";
    QStringList names = getNameSameTag(tag);
    QString name = maps[tag] + (index == 0 ? "" : QString(" #%1").arg(index + 1));
    if (names.contains(name)) {
        index++;
        name = createName(tag, index);
    }
    return name;
}

QString QGroupDashboard::generateName(const QStringList &tags) {
    QStringList tagList = tags;
    tagList.removeOne("INHERITANCE");
    QString tag = tagList.first();
    int index = 0;
    return createName(tag, index);
}

static QString formatPolicyTimelock(const QJsonObject &timelock) {
    qint64 timestamp = timelock.value("value").toVariant().toLongLong();
    if (timestamp <= 0) {
        return QString();
    }
    QDateTime dt = qUtils::convertTimestampToDateTime(timestamp, timelock.value("timezone").toString());
    return dt.toString("MM/dd/yyyy HH:mm");
}

static bool matchValidationTarget(const QJsonObject &error, const QString &section, int fallback_index) {
    if (error.value("section").toString() != section) {
        return false;
    }
    if (section == "FALLBACK") {
        return error.value("fallback_index").toInt(-1) == fallback_index;
    }
    return true;
}

static QString formatPolicyTimelockZone(const QJsonObject &timelock) {
    qint64 timestamp = timelock.value("value").toVariant().toLongLong();
    if (timestamp <= 0) {
        return QString();
    }
    QDateTime dt = qUtils::convertTimestampToDateTime(timestamp, timelock.value("timezone").toString());
    int offset = dt.offsetFromUtc();
    QString sign = offset < 0 ? "-" : "+";
    offset = qAbs(offset);
    return QString("%1 (GMT%2%3:%4)").arg(dt.toString("MM/dd/yyyy HH:mm")).arg(sign).arg(offset / 3600).arg((offset % 3600) / 60, 2, 10, QChar('0'));
}

static QVariantMap timelockVariant(const QJsonObject &timelock) {
    QVariantMap ret = timelock.toVariantMap();
    ret["display"] = formatPolicyTimelock(timelock);
    ret["displayWithZone"] = formatPolicyTimelockZone(timelock);
    ret["timestamp"] = timelock.value("value").toVariant().toLongLong();
    ret["isHeightLock"] = timelock.value("based").toString() == "HEIGHT_LOCK";
    return ret;
}

void QGroupDashboard::UpdateConfigurableKeys(const QJsonObject &data) {
    QJsonObject wallet_config = data["wallet_config"].toObject();
    QString wallet_type = data["wallet_type"].toString();
    m_nInfo = wallet_config["n"].toInt();
    m_mInfo = wallet_config["m"].toInt();
    m_allow_inheritance = wallet_config["allow_inheritance"].toBool();
    bool hasServer = !CLIENT_INSTANCE->isFinney();

    QJsonArray signers = data["signers"].toArray();
    QJsonArray cards = data["cards"].toArray();
    QJsonArray errors = data["validation_errors"].toArray();

    auto findSigner = [&signers](int key_index) {
        for (const auto &js : signers) {
            QJsonObject signer = js.toObject();
            if (signer.value("key_index").toInt(-1) == key_index && !signer.value("xfp").toString().isEmpty()) {
                return signer;
            }
        }
        return QJsonObject();
    };

    QJsonArray array;
    for (int ci = 0; ci < cards.size(); ci++) {
        QJsonObject card = cards.at(ci).toObject();
        QJsonArray cardKeys = card.value("keys").toArray();
        if (cardKeys.isEmpty()) {
            continue;
        }
        QString section = card.value("section").toString();
        int fallback_index = card.value("fallback_index").toInt(-1);
        bool cardInheritance = card.value("tags").toArray().contains("INHERITANCE");
        QJsonObject obj;
        if (card.value("type").toString() == "SERVER_KEY") {
            int key_index = cardKeys.first().toObject().value("key_index").toInt(-1);
            QJsonObject signer = findSigner(key_index);
            if (signer.isEmpty()) {
                obj["key_index"] = key_index;
                obj["has"] = false;
                if (hasServer) {
                    obj["type"] = "SERVER";
                }
            } else {
                obj = signer;
                obj["has"] = true;
            }
            obj["account_indexs"] = QJsonArray();
            obj["key_indices"] = QJsonArray{key_index};
            obj["wallet_type"] = wallet_type;
            obj["group_id"] = groupId();
            obj = createOrUpdateSignerInfo(obj, ci);
        } else if (cardKeys.size() >= 2) {
            int first = cardKeys.at(0).toObject().value("key_index").toInt(-1);
            int second = cardKeys.at(1).toObject().value("key_index").toInt(-1);
            obj = createOrUpdateSignerInfo(BuildMiniscriptPair(signers, first, second), ci);
            QJsonArray allAccounts = obj.value("account_indexs").toArray();
            QJsonArray shownAccounts;
            for (int ki = 0; ki < 2 && ki < allAccounts.size(); ki++) {
                if (!cardKeys.at(ki).toObject().value("section").isNull()) {
                    shownAccounts.append(allAccounts.at(ki));
                }
            }
            obj["account_indexs"] = shownAccounts;
            obj["card_account_indices"] = QJsonArray{cardKeys.at(0).toObject().value("account_index"), cardKeys.at(1).toObject().value("account_index")};
        } else {
            QJsonObject cardKey = cardKeys.first().toObject();
            int key_index = cardKey.value("key_index").toInt(-1);
            QJsonValue account_index = cardKey.value("account_index");
            QJsonObject signer = findSigner(key_index);
            if (signer.isEmpty()) {
                obj["key_index"] = key_index;
                obj["has"] = false;
                obj["account_indexs"] = QJsonArray{QString("X")};
            } else {
                obj = signer;
                obj["has"] = true;
                obj["account_indexs"] = QJsonArray{QString::number(qUtils::GetIndexFromPath(signer.value("derivation_path").toString()))};
            }
            obj["hasSecond"] = true;
            obj["single_account"] = true;
            obj["card_account_index"] = account_index.isDouble() ? account_index.toInt() : -1;
            obj["account_index_by_xfp"] = card.value("account_index_by_xfp").toObject();
            obj["key_indices"] = QJsonArray{key_index};
            obj["wallet_type"] = wallet_type;
            obj["group_id"] = groupId();
            obj = createOrUpdateSignerInfo(obj, ci);
            obj["new_account_index"] = obj["card_account_index"].toInt() < 0 ? 0 : obj["card_account_index"].toInt();
        }
        if (cardInheritance) {
            obj["is_inheritance"] = true;
            QJsonArray tags = obj.value("tags").toArray();
            if (!tags.isEmpty() && !tags.contains("INHERITANCE")) {
                tags.append("INHERITANCE");
                obj["tags"] = tags;
            }
        }
        QJsonArray cardKeyIndices = obj.value("key_indices").toArray();
        bool hasError = false;
        for (const auto &e : errors) {
            QJsonObject err = e.toObject();
            if (err.value("field").toString() != "keys" || !matchValidationTarget(err, section, fallback_index)) {
                continue;
            }
            for (const auto &k : err.value("key_indices").toArray()) {
                if (cardKeyIndices.contains(k)) {
                    hasError = true;
                }
            }
        }
        obj["section"] = section;
        obj["primary_customized"] = m_policy.value("primary").toObject().value("is_customized").toBool();
        obj["fallback_index"] = fallback_index;
        obj["card_index"] = ci;
        obj["flat_index"] = array.size();
        obj["has_error"] = hasError;
        array.append(obj);
    }

    QJsonObject primary = m_policy.value("primary").toObject();
    QVariantMap primaryMap = primary.toVariantMap();
    primaryMap["timelock"] = timelockVariant(primary.value("timelock").toObject());
    QStringList primaryMessages;
    bool primaryTimelockError = false;
    QVariantList general;
    for (const auto &e : errors) {
        QJsonObject err = e.toObject();
        QString section = err.value("section").toString();
        if (section == "PRIMARY") {
            primaryMessages.append(err.value("message").toString());
            if (err.value("field").toString() == "timelock") {
                primaryTimelockError = true;
            }
        } else if (section != "FALLBACK") {
            general.append(err.value("message").toString());
        }
    }
    primaryMap["messages"] = primaryMessages;
    primaryMap["timelock_error"] = primaryTimelockError;

    QVariantList fallbackList;
    for (const auto &js : m_policy.value("fallbacks").toArray()) {
        QJsonObject fallback = js.toObject();
        int index = fallback.value("index").toInt(-1);
        QVariantMap item = fallback.toVariantMap();
        item["timelock"] = timelockVariant(fallback.value("timelock").toObject());
        QStringList messages;
        bool timelockError = false;
        for (const auto &e : errors) {
            QJsonObject err = e.toObject();
            if (!matchValidationTarget(err, "FALLBACK", index)) {
                continue;
            }
            messages.append(err.value("message").toString());
            if (err.value("field").toString() == "timelock") {
                timelockError = true;
            }
        }
        item["messages"] = messages;
        item["timelock_error"] = timelockError;
        fallbackList.append(item);
    }

    m_primaryPolicy = primaryMap;
    m_fallbackPolicies = fallbackList;
    m_generalValidationErrors = general;
    m_keys = array;
    emit draftWalletChanged();
    ServiceSetting::instance()->CreateAssignAvailableSigners(wallet_type);
}

bool QGroupDashboard::isConfigurablePolicy() const {
    return m_policy.value("type").toString() == "CONFIGURABLE";
}

QVariantMap QGroupDashboard::primaryPolicy() const {
    return m_primaryPolicy;
}

QVariantList QGroupDashboard::fallbackPolicies() const {
    return m_fallbackPolicies;
}

QVariantList QGroupDashboard::generalValidationErrors() const {
    return m_generalValidationErrors;
}

QVariantMap QGroupDashboard::walletOnchainPolicy() const {
    return m_walletInfo.value("onchain_inheritance_policy").toObject().toVariantMap();
}

bool QGroupDashboard::isConfigurableReplacement() const {
    return m_walletInfo.value("onchain_inheritance_policy").toObject().value("type").toString() == "CONFIGURABLE" &&
           !m_keyReplacementInfo.value("cards").toArray().isEmpty();
}

QVariantMap QGroupDashboard::replacePolicy() const {
    return m_replacePolicy;
}

static QString replacementCardXfp(const QJsonObject &card) {
    if (card.value("replacements").toArray().isEmpty()) {
        return card.value("xfp").toString().toLower();
    }
    return card.value("old_singer").toObject().value("xfp").toString().toLower();
}

QVariantList QGroupDashboard::replacementReusableKeys(int index) const {
    QVariantList ret;
    if (!isConfigurableReplacement() || index < 0 || index >= m_replaceKeys.size()) {
        return ret;
    }
    QJsonObject target = m_replaceKeys.at(index).toObject();
    if (target.value("section").toString() != "FALLBACK" || target.value("single_account").toBool() == false) {
        return ret;
    }
    QString oldXfp = replacementCardXfp(target);
    QStringList excluded{oldXfp};
    for (const auto &js : m_replaceKeys) {
        QJsonObject card = js.toObject();
        QString cardXfp = replacementCardXfp(card);
        if (card.value("section").toString() != "FALLBACK" && cardXfp == oldXfp) {
            return QVariantList();
        }
        if (card.value("section").toString() == "FALLBACK" && card.value("fallback_index").toInt(-1) == target.value("fallback_index").toInt(-2)) {
            excluded.append(cardXfp);
            excluded.append(card.value("xfp").toString().toLower());
        }
    }
    QStringList seen;
    for (const auto &js : m_replaceKeys) {
        QJsonObject card = js.toObject();
        QString xfp = card.value("xfp").toString();
        QString type = card.value("type").toString();
        if (xfp.isEmpty() || type == "SERVER" || type == "NFC" || seen.contains(xfp.toLower()) || excluded.contains(xfp.toLower())) {
            continue;
        }
        seen.append(xfp.toLower());
        QVariantMap item;
        item["xfp"] = xfp;
        item["name"] = card.value("name").toString();
        item["type"] = type;
        item["signer_type"] = (int)qUtils::GetSignerType(type);
        item["tag"] = card.value("tag").toString();
        item["hwType"] = card.value("hwType").toInt(-1);
        ret.append(item);
    }
    return ret;
}

bool QGroupDashboard::replaceSiblingCards(const QString &oldXfp, const QJsonObject &requestBody) {
    QString newXfp = requestBody.value("xfp").toString();
    if (oldXfp.isEmpty() || newXfp.isEmpty()) {
        return false;
    }
    QString verifyToken = servicesTagPtr()->passwordToken();
    bool replaced = false;
    for (const auto &js : m_replaceKeys) {
        QJsonObject card = js.toObject();
        if (!card.value("single_account").toBool() || replacementCardXfp(card) != oldXfp.toLower()) {
            continue;
        }
        if (!card.value("replacements").toArray().isEmpty() && !card.value("replace_partial").toBool()) {
            continue;
        }
        int account = card.value("card_account_index").toInt(-1);
        int key_index = card.value("key_indices").toArray().first().toInt(-1);
        if (account < 0 || key_index < 0) {
            continue;
        }
        QWarningMessage msg;
        nunchuk::SingleSigner signer = bridge::nunchukGetOriginSingleSigner(newXfp, ENUNCHUCK::WalletType::MINISCRIPT, ENUNCHUCK::AddressType::NATIVE_SEGWIT, account, msg);
        if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
            msg.resetWarningMessage();
            signer = bridge::nunchukGetOriginSignerFromMasterSigner(newXfp, ENUNCHUCK::WalletType::MINISCRIPT, ENUNCHUCK::AddressType::NATIVE_SEGWIT, account, msg);
        }
        if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
            continue;
        }
        QJsonObject body = requestBody;
        body["derivation_path"] = QString::fromStdString(signer.get_derivation_path());
        body["xpub"] = QString::fromStdString(signer.get_xpub());
        body["pubkey"] = QString::fromStdString(signer.get_public_key());
        body["key_index"] = key_index;
        QJsonObject output;
        bool ret = isUserWallet() ? Draco::instance()->ReplaceKey(wallet_id(), oldXfp, verifyToken, body, output)
                                  : Byzantine::instance()->ReplaceKey(groupId(), wallet_id(), oldXfp, verifyToken, body, output);
        replaced = replaced || ret;
    }
    return replaced;
}

QJsonObject QGroupDashboard::configurableCardForKeyIndex(int key_index) const {
    if (!isConfigurablePolicy() || key_index < 0) {
        return {};
    }
    for (const auto &js : m_keys) {
        QJsonObject card = js.toObject();
        if (card.value("key_indices").toArray().contains(key_index)) {
            return card;
        }
    }
    return {};
}

void QGroupDashboard::startReplaceReuseAtIndex(int index) {
    startReplaceKeyAtIndex(index);
    if (index < 0 || index >= m_replaceKeys.size()) {
        return;
    }
    int fallback_index = m_replaceKeys.at(index).toObject().value("fallback_index").toInt(-1);
    if (fallback_index < 0) {
        return;
    }
    QJsonObject current = QSignerManagement::instance()->currentSignerJs();
    current["card_account_index"] = fallback_index + 2;
    current["new_account_index"] = fallback_index + 2;
    current.remove("notAllowDisplayKeySameXfp");
    QSignerManagement::instance()->setCurrentSigner(current);
}

bool QGroupDashboard::removeReplacementAtIndex(int index) {
    if (index < 0 || index >= m_replaceKeys.size()) {
        return false;
    }
    QString xfp = m_replaceKeys.at(index).toObject().value("old_singer").toObject().value("xfp").toString();
    if (xfp.isEmpty()) {
        return false;
    }
    QJsonObject result;
    bool ret{false};
    if (isUserWallet()) {
        ret = Draco::instance()->RemoveKeyReplacement(wallet_id(), xfp, servicesTagPtr()->passwordToken(), result);
    } else {
        ret = Byzantine::instance()->RemoveKeyReplacement(groupId(), wallet_id(), xfp, servicesTagPtr()->passwordToken(), result);
    }
    if (ret) {
        GetKeyReplacementStatus();
    } else {
        AppModel::instance()->showToast(-1, result.value("message").toString(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void QGroupDashboard::UpdateConfigurableReplacementKeys() {
    QString wallet_type = walletType();
    QJsonArray walletSigners = m_walletInfo.value("signers").toArray();
    QJsonArray cards = m_keyReplacementInfo.value("cards").toArray();
    QJsonArray errors = m_keyReplacementInfo.value("validation_errors").toArray();
    QJsonObject walletPolicy = m_walletInfo.value("onchain_inheritance_policy").toObject();
    bool hasServer = !CLIENT_INSTANCE->isFinney();

    auto findSigner = [](const QJsonArray &list, int key_index) {
        for (const auto &js : list) {
            QJsonObject signer = js.toObject();
            if (signer.value("key_index").toInt(-1) == key_index && !signer.value("xfp").toString().isEmpty()) {
                return signer;
            }
        }
        return QJsonObject();
    };
    auto replacementsFor = [this](const QString &xfp, const QJsonArray &keyIndices) {
        QJsonArray ret;
        if (xfp.isEmpty()) {
            return ret;
        }
        for (const auto &js : GetSigerReplacement(xfp).value("replacements").toArray()) {
            if (keyIndices.contains(js.toObject().value("key_index"))) {
                ret.append(js);
            }
        }
        return ret;
    };
    auto singleSigner = [&findSigner](const QJsonArray &list, int key_index) {
        QJsonObject signer = findSigner(list, key_index);
        if (signer.isEmpty()) {
            signer["key_index"] = key_index;
            signer["has"] = false;
            signer["account_indexs"] = QJsonArray{QString("X")};
        } else {
            signer["has"] = true;
            signer["account_indexs"] = QJsonArray{QString::number(qUtils::GetIndexFromPath(signer.value("derivation_path").toString()))};
        }
        return signer;
    };

    QJsonArray array;
    for (int ci = 0; ci < cards.size(); ci++) {
        QJsonObject card = cards.at(ci).toObject();
        QJsonArray cardKeys = card.value("keys").toArray();
        if (cardKeys.isEmpty()) {
            continue;
        }
        QString section = card.value("section").toString();
        int fallback_index = card.value("fallback_index").toInt(-1);
        bool cardInheritance = card.value("tags").toArray().contains("INHERITANCE");
        bool isServer = card.value("type").toString() == "SERVER_KEY";
        bool isPair = !isServer && cardKeys.size() >= 2;
        QJsonArray keyIndices;
        QJsonArray cardAccounts;
        for (const auto &k : cardKeys) {
            keyIndices.append(k.toObject().value("key_index").toInt(-1));
            cardAccounts.append(k.toObject().value("account_index"));
        }
        int first = keyIndices.at(0).toInt(-1);
        int second = isPair ? keyIndices.at(1).toInt(-1) : -1;

        auto applyCardFields = [&](QJsonObject &obj) {
            obj["key_indices"] = keyIndices;
            obj["wallet_type"] = wallet_type;
            obj["group_id"] = groupId();
            obj["section"] = section;
            obj["fallback_index"] = fallback_index;
            obj["card_index"] = ci;
            obj["primary_customized"] = walletPolicy.value("primary").toObject().value("is_customized").toBool();
            if (isPair) {
                obj["card_account_indices"] = cardAccounts;
            } else if (!isServer) {
                QJsonValue account_index = cardAccounts.at(0);
                obj["single_account"] = true;
                obj["hasSecond"] = true;
                obj["card_account_index"] = account_index.isDouble() ? account_index.toInt() : -1;
                obj["new_account_index"] = account_index.isDouble() ? account_index.toInt() : 0;
            }
            if (cardInheritance) {
                obj["is_inheritance"] = true;
            }
        };

        QJsonObject oldSigner;
        if (isServer) {
            oldSigner = findSigner(walletSigners, first);
            oldSigner["has"] = !oldSigner.value("xfp").toString().isEmpty();
            if (!oldSigner.value("has").toBool() && hasServer) {
                oldSigner["key_index"] = first;
                oldSigner["type"] = "SERVER";
            }
            oldSigner["account_indexs"] = QJsonArray();
        } else if (isPair) {
            oldSigner = BuildMiniscriptPair(walletSigners, first, second);
        } else {
            oldSigner = singleSigner(walletSigners, first);
        }

        QJsonArray replacements = isServer ? QJsonArray() : replacementsFor(oldSigner.value("xfp").toString(), keyIndices);
        QJsonObject obj;
        if (!replacements.isEmpty()) {
            QJsonObject newSigner = isPair ? BuildMiniscriptPair(replacements, first, second) : singleSigner(replacements, first);
            newSigner["replacements"] = replacements;
            obj = createOrUpdateSignerInfo(newSigner, ci);
            obj["old_singer"] = oldSigner;
            obj["replace_complete"] = isPair ? replacements.size() >= 2 : true;
        } else {
            QJsonArray siblingReplacements = (isServer || isPair) ? QJsonArray() : GetSigerReplacement(oldSigner.value("xfp").toString()).value("replacements").toArray();
            if (!siblingReplacements.isEmpty()) {
                QJsonObject partialSigner = siblingReplacements.first().toObject();
                partialSigner["key_index"] = first;
                partialSigner["replacements"] = siblingReplacements;
                obj = createOrUpdateSignerInfo(partialSigner, ci);
                obj["old_singer"] = oldSigner;
                obj["replace_partial"] = true;
                obj["replace_complete"] = false;
            } else {
                obj = createOrUpdateSignerInfo(oldSigner, ci);
                obj["replacements"] = QJsonArray();
                obj["replace_complete"] = false;
                QJsonObject sub_singer = isPair ? BuildMiniscriptPair(QJsonArray(), first, second) : singleSigner(QJsonArray(), first);
                applyCardFields(sub_singer);
                obj["sub_singer"] = sub_singer;
            }
        }
        applyCardFields(obj);
        if (obj.value("replace_partial").toBool()) {
            int account = obj.value("card_account_index").toInt(-1);
            obj["has"] = true;
            obj["hasSecond"] = false;
            obj["account_indexs"] = QJsonArray{account >= 0 ? QString::number(account) : QString("X")};
            obj["preset_account"] = account >= 0 ? account : 0;
            obj["new_account_index"] = account >= 0 ? account : 0;
        }
        if (isPair) {
            QJsonArray allAccounts = obj.value("account_indexs").toArray();
            QJsonArray shownAccounts;
            for (int ki = 0; ki < 2 && ki < allAccounts.size(); ki++) {
                if (!cardKeys.at(ki).toObject().value("section").isNull()) {
                    shownAccounts.append(allAccounts.at(ki));
                }
            }
            obj["account_indexs"] = shownAccounts;
        }
        bool hasError = false;
        for (const auto &e : errors) {
            QJsonObject err = e.toObject();
            if (err.value("field").toString() != "keys" || !matchValidationTarget(err, section, fallback_index)) {
                continue;
            }
            for (const auto &k : err.value("key_indices").toArray()) {
                if (keyIndices.contains(k)) {
                    hasError = true;
                }
            }
        }
        obj["has_error"] = hasError;
        obj["flat_index"] = array.size();
        array.append(obj);
    }

    auto timelockState = [&errors](const QJsonObject &oldLock, const QJsonObject &newLock, const QString &section, int fallback_index) {
        QVariantMap ret;
        QJsonObject effective = newLock.isEmpty() ? oldLock : newLock;
        ret["timelock"] = timelockVariant(effective);
        ret["old_timelock"] = timelockVariant(oldLock);
        ret["changed"] = !newLock.isEmpty() && newLock.value("value").toVariant().toLongLong() != oldLock.value("value").toVariant().toLongLong();
        QStringList messages;
        QStringList keyMessages;
        bool timelockError = false;
        for (const auto &e : errors) {
            QJsonObject err = e.toObject();
            if (!matchValidationTarget(err, section, fallback_index)) {
                continue;
            }
            if (err.value("field").toString() == "keys") {
                keyMessages.append(err.value("message").toString());
                continue;
            }
            messages.append(err.value("message").toString());
            if (err.value("field").toString() == "timelock") {
                timelockError = true;
            }
        }
        ret["messages"] = messages;
        ret["key_messages"] = keyMessages;
        ret["timelock_error"] = timelockError;
        return ret;
    };

    QJsonObject primary = walletPolicy.value("primary").toObject();
    QVariantMap primaryMap = primary.toVariantMap();
    primaryMap.insert(timelockState(primary.value("timelock").toObject(), m_keyReplacementInfo.value("timelock").toObject(), "PRIMARY", -1));

    QJsonArray newFallbackLocks = m_keyReplacementInfo.value("fallback_timelocks").toArray();
    QVariantList fallbackList;
    QJsonArray fallbacks = walletPolicy.value("fallbacks").toArray();
    for (int i = 0; i < fallbacks.size(); i++) {
        QJsonObject fallback = fallbacks.at(i).toObject();
        int index = fallback.value("index").toInt(i);
        QVariantMap item = fallback.toVariantMap();
        QJsonObject newLock = index >= 0 && index < newFallbackLocks.size() ? newFallbackLocks.at(index).toObject() : QJsonObject();
        item.insert(timelockState(fallback.value("timelock").toObject(), newLock, "FALLBACK", index));
        fallbackList.append(item);
    }

    QVariantList general;
    for (const auto &e : errors) {
        QString section = e.toObject().value("section").toString();
        if (section != "PRIMARY" && section != "FALLBACK") {
            general.append(e.toObject().value("message").toString());
        }
    }

    QVariantMap policy;
    policy["primary"] = primaryMap;
    policy["fallbacks"] = fallbackList;
    policy["general_errors"] = general;
    policy["valid"] = errors.isEmpty();
    m_replacePolicy = policy;
    m_nInfo = m_walletInfo.value("wallet_config").toObject().value("n").toInt(m_nInfo);
    m_mInfo = m_walletInfo.value("wallet_config").toObject().value("m").toInt(m_mInfo);
    m_replaceKeys = array;
    emit replacementKeysChanged();
    ServiceSetting::instance()->CreateAssignAvailableSigners(wallet_type);
}

bool QGroupDashboard::draftReadyToContinue() const {
    return m_walletDraftInfo.value("finalized").toBool() && m_walletDraftInfo.value("validation_errors").toArray().isEmpty();
}

int QGroupDashboard::editingFallbackIndex() const {
    return m_editingFallbackIndex;
}

void QGroupDashboard::setEditingFallbackIndex(int index) {
    if (m_editingFallbackIndex == index)
        return;
    m_editingFallbackIndex = index;
    emit editingFallbackIndexChanged();
}

QJsonObject QGroupDashboard::editingTimelock() const {
    if (m_editingFallbackIndex < 0) {
        return m_walletDraftInfo.value("timelock").toObject();
    }
    for (const auto &js : m_policy.value("fallbacks").toArray()) {
        QJsonObject fallback = js.toObject();
        if (fallback.value("index").toInt(-1) == m_editingFallbackIndex) {
            return fallback.value("timelock").toObject();
        }
    }
    return {};
}

void QGroupDashboard::runDraftPolicyRequest(std::function<bool(const QString &, QJsonObject &, QString &)> request) {
    const QString gid = groupId();
    const bool isGroup = !isUserDraftWallet() && !isUserWallet();
    QPointer<QGroupDashboard> safeThis(this);
    runInThread(
        this,
        [request, gid, isGroup]() -> QJsonObject {
            QJsonObject output;
            QString error_msg;
            bool ok = request(isGroup ? gid : QString(), output, error_msg);
            output["__ok"] = ok;
            output["__message"] = error_msg;
            return output;
        },
        [safeThis](QJsonObject output) {
            if (!safeThis) {
                return;
            }
            bool ok = output.value("__ok").toBool();
            QJsonObject draft_wallet = output.value("draft_wallet").toObject();
            if (ok && !draft_wallet.isEmpty()) {
                safeThis->m_walletDraftInfo = draft_wallet;
                QJsonArray draftSigners = draft_wallet.value("signers").toArray();
                if (!draftSigners.isEmpty()) {
                    safeThis->m_signerInfo = draftSigners;
                }
                safeThis->UpdateKeys(draft_wallet);
            } else {
                safeThis->GetDraftWalletInfo();
            }
            emit safeThis->draftPolicyRequestFinished(ok, output.value("__message").toString());
        });
}

static QString customizeIntroKey(const QJsonObject &draft) {
    return QString("onchain_customize_intro_seen/%1").arg(draft.value("id").toString());
}

QVariantList QGroupDashboard::reusableKeys(int flat_index) const {
    QStringList excluded;
    if (flat_index >= 0 && flat_index < m_keys.size()) {
        QJsonObject target = m_keys.at(flat_index).toObject();
        for (const auto &js : m_keys) {
            QJsonObject key = js.toObject();
            if (key.value("section") == target.value("section") && key.value("fallback_index") == target.value("fallback_index")) {
                QString xfp = key.value("xfp").toString();
                if (!xfp.isEmpty()) {
                    excluded.append(xfp.toLower());
                }
            }
        }
    }
    QVariantList ret;
    QStringList seen;
    for (const auto &js : m_walletDraftInfo.value("signers").toArray()) {
        QJsonObject signer = js.toObject();
        QString xfp = signer.value("xfp").toString();
        QString type = signer.value("type").toString();
        if (xfp.isEmpty() || type == "SERVER" || type == "NFC" || seen.contains(xfp.toLower()) || excluded.contains(xfp.toLower())) {
            continue;
        }
        seen.append(xfp.toLower());
        QVariantMap item;
        item["xfp"] = xfp;
        item["name"] = signer.value("name").toString();
        item["type"] = type;
        item["signer_type"] = (int)qUtils::GetSignerType(type);
        QString tag;
        for (const auto &t : signer.value("tags").toArray()) {
            if (t.toString() != "INHERITANCE") {
                tag = t.toString();
            }
        }
        item["tag"] = tag;
        item["hwType"] = mapTagkeys.value(tag, -1);
        ret.append(item);
    }
    return ret;
}

bool QGroupDashboard::fallbackTimelockMissing(int fallback_index) const {
    if (!isConfigurablePolicy() || fallback_index < 0) {
        return false;
    }
    for (const auto &js : m_policy.value("fallbacks").toArray()) {
        QJsonObject fallback = js.toObject();
        if (fallback.value("index").toInt(-1) == fallback_index) {
            return fallback.value("timelock").toObject().value("value").toVariant().toLongLong() <= 0;
        }
    }
    return false;
}

void QGroupDashboard::markFallbackTimelockPromptIfNeeded() {
    QJsonObject current = QSignerManagement::instance()->currentSignerJs();
    int fallback_index = current.value("fallback_index").toInt(-1);
    if (current.value("section").toString() == "FALLBACK" && fallbackTimelockMissing(fallback_index)) {
        m_pendingFallbackTimelock = fallback_index;
    }
}

int QGroupDashboard::takePendingFallbackTimelock() {
    int ret = m_pendingFallbackTimelock;
    m_pendingFallbackTimelock = -1;
    return ret;
}

static QString timelockGuideKey(const QJsonObject &draft) {
    return QString("onchain_timelock_guide_seen/%1").arg(draft.value("id").toString());
}

bool QGroupDashboard::timelockGuideSeen() const {
    if (m_walletDraftInfo.value("id").toString().isEmpty()) {
        return false;
    }
    return AppSetting::instance()->value(timelockGuideKey(m_walletDraftInfo), false).toBool();
}

void QGroupDashboard::markTimelockGuideSeen() {
    if (m_walletDraftInfo.value("id").toString().isEmpty()) {
        return;
    }
    AppSetting::instance()->setValue(timelockGuideKey(m_walletDraftInfo), true);
}

bool QGroupDashboard::customizeIntroSeen() const {
    if (m_walletDraftInfo.value("id").toString().isEmpty()) {
        return false;
    }
    return AppSetting::instance()->value(customizeIntroKey(m_walletDraftInfo), false).toBool();
}

void QGroupDashboard::markCustomizeIntroSeen() {
    if (m_walletDraftInfo.value("id").toString().isEmpty()) {
        return;
    }
    AppSetting::instance()->setValue(customizeIntroKey(m_walletDraftInfo), true);
}

void QGroupDashboard::customizePrimary(int m, int n) {
    QJsonObject body{{"primary", QJsonObject{{"m", m}, {"n", n}}}};
    runDraftPolicyRequest([body](const QString &gid, QJsonObject &output, QString &error_msg) {
        return gid.isEmpty() ? Draco::instance()->DraftWalletUpdatePrimary(body, output, error_msg)
                             : Byzantine::instance()->DraftWalletUpdatePrimary(gid, body, output, error_msg);
    });
}

void QGroupDashboard::resetPrimary() {
    runDraftPolicyRequest([](const QString &gid, QJsonObject &output, QString &error_msg) {
        return gid.isEmpty() ? Draco::instance()->DraftWalletResetPrimary(output, error_msg)
                             : Byzantine::instance()->DraftWalletResetPrimary(gid, output, error_msg);
    });
}

void QGroupDashboard::addFallback(int m, int n) {
    QJsonObject body{{"m", m}, {"n", n}};
    runDraftPolicyRequest([body](const QString &gid, QJsonObject &output, QString &error_msg) {
        return gid.isEmpty() ? Draco::instance()->DraftWalletAddFallback(body, output, error_msg)
                             : Byzantine::instance()->DraftWalletAddFallback(gid, body, output, error_msg);
    });
}

void QGroupDashboard::editFallback(int fallback_index, int m, int n) {
    QJsonObject body{{"m", m}, {"n", n}};
    runDraftPolicyRequest([fallback_index, body](const QString &gid, QJsonObject &output, QString &error_msg) {
        return gid.isEmpty() ? Draco::instance()->DraftWalletUpdateFallback(fallback_index, body, output, error_msg)
                             : Byzantine::instance()->DraftWalletUpdateFallback(gid, fallback_index, body, output, error_msg);
    });
}

void QGroupDashboard::removeFallback(int fallback_index) {
    runDraftPolicyRequest([fallback_index](const QString &gid, QJsonObject &output, QString &error_msg) {
        return gid.isEmpty() ? Draco::instance()->DraftWalletRemoveFallback(fallback_index, output, error_msg)
                             : Byzantine::instance()->DraftWalletRemoveFallback(gid, fallback_index, output, error_msg);
    });
}

QVariantList QGroupDashboard::keys() const {
    return m_keys.toVariantList();
}

QVariantList QGroupDashboard::replaceKeys() const {
    return m_replaceKeys.toVariantList();
}

QVariantList QGroupDashboard::alerts() const {
    return m_alertInfo["alerts"].toArray().toVariantList();
}

QVariant QGroupDashboard::alert() const {
    return QVariant::fromValue(alertJson());
}

QJsonObject QGroupDashboard::alertJson() const {
    return m_currentAlertInfo;
}

QVariantList QGroupDashboard::editMembers() const {
    return m_editMembers.toVariantList();
}

void QGroupDashboard::initMembers() {
    m_editMembers = groupInfo()["members"].toArray();
    emit editMembersChanged();
}

bool QGroupDashboard::addMember(const QJsonObject &aEditMember) {
    QJsonObject obj = aEditMember;
    obj["isNew"] = true;
    DBG_INFO << obj;
    m_editMembers.append(obj);
    emit editMembersChanged();
    return true;
}

bool QGroupDashboard::removeMember(const QJsonObject &aEditMember) {
    QString email_or_username = aEditMember["email_or_username"].toString();
    for (int i = 0; i < m_editMembers.size(); i++) {
        auto js = m_editMembers.at(i);
        auto email_or_username_tmp = js.toObject()["email_or_username"].toString();
        if (qUtils::strCompare(email_or_username, email_or_username_tmp)) {
            m_editMembers.removeAt(i);
            emit editMembersChanged();
            return true;
        }
    }
    return false;
}

bool QGroupDashboard::editMembers(const QJsonObject &aEditMember, int index) {
    QString email_or_username = aEditMember["email_or_username"].toString();
    auto old = m_editMembers.at(index).toObject();
    QString email_or_username_old = old["email_or_username"].toString();
    DBG_INFO << aEditMember << index;
    QJsonObject replace = old;
    for (auto it = aEditMember.begin(); it != aEditMember.end(); ++it) {
        replace[it.key()] = aEditMember[it.key()];
    }
    if (qUtils::strCompare(email_or_username, email_or_username_old)) {
        m_editMembers.replace(index, replace);
        emit editMembersChanged();
        return true;
    } else {
        if (containEditMeber(replace)) {
            return false;
        } else {
            m_editMembers.replace(index, replace);
            emit editMembersChanged();
            return true;
        }
    }
}

bool QGroupDashboard::containEditMeber(const QJsonObject &aEditMember) {
    QString email_or_username = aEditMember["email_or_username"].toString();
    for (auto js : m_editMembers) {
        auto email_or_username_tmp = js.toObject()["email_or_username"].toString();
        if (qUtils::strCompare(email_or_username, email_or_username_tmp)) {
            return true;
        }
    }
    return false;
}

bool QGroupDashboard::RequestConfirmationCodeEditMembers() {
    QJsonObject data;
    data["nonce"] = Draco::instance()->randomNonce();
    data["body"] = bodyEditMembers();
    servicesTagPtr()->setConfirmCodeNonceBody(data);
    QString errormsg;
    QJsonObject output;
    bool ret = Draco::instance()->RequestConfirmationCode("EDIT_GROUP_MEMBERS", data, output, errormsg);
    if (ret) {
        QString code_id = output["code_id"].toString();
        servicesTagPtr()->setCode_id(code_id);
    }
    return ret;
}

QJsonObject QGroupDashboard::bodyEditMembers() {
    QJsonArray arrays;
    for (auto js : m_editMembers) {
        auto member = js.toObject();
        QJsonObject newMember;
        newMember["email_or_username"] = member["email_or_username"];
        newMember["role"] = member["role"];
        newMember["permissions"] = member["permissions"];
        arrays.append(newMember);
    }
    QJsonObject requestBody;
    requestBody["members"] = arrays;
    return requestBody;
}

QString QGroupDashboard::timeLock() const {
    auto info = m_walletInfo.isEmpty() ? m_walletDraftInfo : m_walletInfo;
    QJsonObject timelock = info.value("timelock").toObject();
    qint64 timestamp = timelock.value("value").toVariant().toULongLong();
    QString timezone = timelock.value("timezone").toString();
    QDateTime dt = qUtils::convertTimestampToDateTime(timestamp, timezone);
    QString formatted = dt.toString("MM/dd/yyyy HH:mm");
    DBG_INFO << formatted << timezone;
    return timestamp == 0 ? "" : formatted;
}

bool QGroupDashboard::enoughKeyAdded(const QString &xfp) {
    QJsonArray signers = m_walletDraftInfo.value("signers").toArray();
    if (isConfigurablePolicy()) {
        QJsonArray key_indices = QSignerManagement::instance()->currentSignerJs().value("key_indices").toArray();
        if (key_indices.isEmpty()) {
            return false;
        }
        for (const auto &k : key_indices) {
            bool found = false;
            for (const auto &js : signers) {
                QJsonObject signer = js.toObject();
                if (signer.value("key_index").toInt(-1) == k.toInt(-2) && qUtils::strCompare(signer.value("xfp").toString(), xfp)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                return false;
            }
        }
        return true;
    }
    int count = 0;
    QString wallet_type = m_walletDraftInfo.value("wallet_type").toString();
    for (QJsonValue js : signers) {
        QJsonObject signer = js.toObject();
        // BUGFIX: xfp here comes from SignerManagement.currentSigner.xfp (libnunchuk, lowercase)
        // compared against this backend draft-signer JSON (uppercase) - raw == undercounted.
        if (qUtils::strCompare(signer.value("xfp").toString(), xfp)) {
            count++;
        }
    }
    if (wallet_type == "MINISCRIPT") {
        return count == 2;
    } else {
        return count == 1;
    }
}

void QGroupDashboard::preparingKeyTobeReplaced() {
    QJsonArray signers = m_walletInfo["signers"].toArray();
    bool allow_inheritance = false;
    bool required_server_key = false;
    for (auto js : signers) {
        QJsonObject signer = js.toObject();
        QJsonArray tags = signer["tags"].toArray();
        if (tags.contains("INHERITANCE")) {
            allow_inheritance = true;
        }
        QString type = signer["type"].toString();
        if (type == "SERVER") {
            required_server_key = true;
        }
    }
    if (auto wallet = walletInfoPtr()) {
        int m = 0;
        int n = 0;
        if (walletInfo()->isHoneyBadger()) {
            m = 2;
            n = 4;
        } else if (walletInfo()->isIronHand()) {
            m = 2;
            n = 3;
        } else if (isGroupWallet()) {
            QJsonObject output;
            QString error_msg = "";
            bool ret = Byzantine::instance()->GetOneGroupWallets(groupId(), output, error_msg);
            if (ret) {
                QJsonObject group_info = output["group"].toObject();
                QJsonObject config = group_info["wallet_config"].toObject();
                m = config["m"].toInt();
                n = config["n"].toInt();
                allow_inheritance = config["allow_inheritance"].toBool();
                required_server_key = config["required_server_key"].toBool();
            }
            m = output["m"].toInt();
        } else {
            return;
        }
        QJsonObject wallet_config;
        wallet_config["m"] = m;
        wallet_config["n"] = n;
        wallet_config["allow_inheritance"] = allow_inheritance;
        wallet_config["required_server_key"] = required_server_key;
        QJsonObject data;
        data["wallet_type"] = m_walletInfo["wallet_type"].toString();
        data["signers"] = signers;
        data["wallet_config"] = wallet_config;
        UpdateReplacementKeys(data);
    }
}
