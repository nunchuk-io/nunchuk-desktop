#include "SandboxWallet.h"
#include "qUtils.h"
#include "AppSetting.h"
#include "ViewsEnums.h"
#include "AppModel.h"
#include "bridgeifaces.h"
#include "QThreadForwarder.h"
#include "Premiums/QSharedWallets.h"
#include "core/common/resources/AppStrings.h"

SandboxWallet::SandboxWallet(const nunchuk::Wallet &w) :
    AssistedWallet{w},
    m_sandbox(QGroupSandboxPtr(new QGroupSandbox())),
    m_conversations(QGroupMessageModelPtr(new QGroupMessageModel()))
{}

void SandboxWallet::convert(const nunchuk::Wallet w) {
    AssistedWallet::convert(w); 
    QMetaObject::invokeMethod(this, [this]{
        m_isSandboxWallet = AppModel::instance()->groupWalletList()->containsId(walletId());
        if (m_configPreloaded) {
            m_configPreloaded = false;
        } else {
            GetGroupWalletConfig();
        }
        startGetNumberOnline();
    }, Qt::DirectConnection);
}

bool SandboxWallet::isReplaced() const
{
    bool isGlobalReplaced = QSharedWallets::instance()->deprecatedWallets().contains(walletId());
    return isGlobalReplaced || AssistedWallet::isReplaced();
}

bool SandboxWallet::isSandboxWallet() const
{
    return m_isSandboxWallet;
}

void SandboxWallet::setIsSandboxWallet(bool value)
{
    if (m_isSandboxWallet != value) {
        m_isSandboxWallet = value;
        emit isSandboxWalletChanged();
    }
}

bool SandboxWallet::isReplaceGroupWallet() const
{
    if (m_sandbox) {
        return !m_sandbox->sandbox().get_replace_wallet_id().empty();
    }
    return false;
}

QGroupSandboxPtr SandboxWallet::groupSandboxPtr()
{
    return m_sandbox;
}

void SandboxWallet::updateGroupSandbox(const nunchuk::GroupSandbox &value)
{
    if(m_sandbox){
        m_sandbox.data()->setSandbox(value);
        emit groupSandboxChanged();
    }
}

void SandboxWallet::setGroupSandbox(QGroupSandboxPtr sandbox)
{
    m_sandbox = sandbox;
    emit groupSandboxChanged();
}

QGroupSandbox *SandboxWallet::groupSandbox()
{
    return groupSandboxPtr().data();
}

void SandboxWallet::startGetUnreadMessage()
{
    const QString walletIdSnap = walletId();
    QPointer<SandboxWallet> safeThis(this);

    runInThread(
        this,
        [walletIdSnap]() -> int {
            return bridge::GetUnreadMessagesCount(walletIdSnap);
        },
        [safeThis](int number) {
            if (!safeThis) {
                return;
            }

            safeThis->setUnreadMessage(number);

            if (auto list = AppModel::instance()->groupWalletList()) {
                list->unReadMessageCountChanged();
                list->requestSortLastTimestamp();
            }
        }
        );
}

void SandboxWallet::startDownloadConversation()
{
    if(conversations() && isSandboxWallet()){
        QString wallet_id = walletId();
        conversations()->startDownloadConversation(wallet_id);
        startGetUnreadMessage();
    }
}

void SandboxWallet::startSendGroupMessage(const QString &message)
{
    QString wallet_id = walletId();
    QWarningMessage msg;
    bridge::SendGroupMessage(wallet_id.toStdString(), message.toStdString(), {}, msg);
    if((int)EWARNING::WarningType::NONE_MSG == msg.type()){
        DBG_INFO << "SENT>" << wallet_id << message ;
    }
    else {
        AppModel::instance()->showToast(msg.code(), msg.what(), (EWARNING::WarningType)msg.type());
    }
}


void SandboxWallet::GetGroupWalletConfig()
{
    QWarningMessage msg;
    auto config = bridge::GetGroupWalletConfig(walletId().toStdString(), msg);
    if((int)EWARNING::WarningType::NONE_MSG == msg.type()){
        m_nunchukConfig = config;
        emit walletConfigChanged();
    }
}

void SandboxWallet::preloadGroupWalletConfig(const nunchuk::GroupWalletConfig &config)
{
    m_nunchukConfig = config;
    m_configPreloaded = true;
}

nunchuk::GroupWalletConfig SandboxWallet::nunchukConfig() const {
    return m_nunchukConfig;
}

int SandboxWallet::numberOnline()
{
    // BUGFIX: used to launch QtConcurrent::run([this]...) on every call - this getter is
    // evaluated for every row on every WalletListModel::get() (e.g. QHomeManagerWallets.qml's
    // _selectedWalletModelIndex binding), spawning a new background task per read. If a wallet
    // list reload (WalletListModel::replaceWallet()) destroys this object before that task's
    // captured raw `this` is used, it crashes incrementing m_sandbox's refcount on freed memory.
    // Now a pure cached read - see startGetNumberOnline() for the (safe) refresh path.
    return m_numberOnline;
}

void SandboxWallet::startGetNumberOnline()
{
    if (!groupSandbox()) {
        return;
    }
    // Snapshot on the GUI thread; the worker captures only this, never `this`.
    const QString groupIdSnap = groupSandbox()->groupId();
    QPointer<SandboxWallet> safeThis(this);

    runInThread(
        this,
        [groupIdSnap]() -> int {
            return bridge::GetGroupOnline(groupIdSnap);
        },
        [safeThis](int number) {
            if (!safeThis) {
                return;
            }
            safeThis->setNumberOnline(number);
        }
        );
}

void SandboxWallet::setNumberOnline(int number)
{
    if((number >= 0) && (m_numberOnline != number)){
        m_numberOnline = number;
        emit numberOnlineChanged();
    }
}

int SandboxWallet::unreadMessage()
{
    return m_unreadMessage;
}

void SandboxWallet::setUnreadMessage(int number)
{
    if((number >= 0) && (m_unreadMessage != number)){
        m_unreadMessage = number;
        emit unreadMessageChanged();
    }
}

int SandboxWallet::retentionDays()
{
    return m_nunchukConfig.get_chat_retention_days();
}

void SandboxWallet::setRetentionDays(const int days)
{
    m_nunchukConfig.set_chat_retention_days(days);
    QWarningMessage msg;
    bridge::SetGroupWalletConfig(walletId().toStdString(), m_nunchukConfig, msg);
    if((int)EWARNING::WarningType::NONE_MSG == msg.type()){
        bridge::GetGroupWalletConfig(walletId().toStdString(), msg);
        emit walletConfigChanged();
    }
    else {
        AppModel::instance()->showToast(msg.code(), msg.what(), (EWARNING::WarningType)msg.type());
    }
}

QGroupMessageModel *SandboxWallet::conversations()
{
    if(!m_conversations){
        m_conversations = QGroupMessageModelPtr(new QGroupMessageModel());
    }
    return m_conversations.data();
}

time_t SandboxWallet::lastTime()
{
    if(conversations() && conversations()->rowCount() > 0){
        return conversations()->lastGroupMessage().get_ts();
    }
    return time_t(0);
}

bool SandboxWallet::showbubbleChat() const
{
    return m_showbubbleChat;
}

void SandboxWallet::setShowbubbleChat(bool data)
{
    if (m_showbubbleChat == data)
        return;
    m_showbubbleChat = data;
    emit showbubbleChatChanged();
}

void SandboxWallet::markAsReadMessage(const QString &msg_id)
{
    bridge::SetLastReadMessage(walletId(), msg_id);
}

void SandboxWallet::markFiveMessagesAsRead()
{
    if(conversations()){
        conversations()->markFiveMessagesAsRead();
        int number = bridge::GetUnreadMessagesCount(walletId());
        if (auto list = AppModel::instance()->walletListPtr()) {
            list->updateUnreadMessage(walletId(),number);
        }
        if (auto list = AppModel::instance()->groupWalletListPtr()) {
            list->updateUnreadMessage(walletId(),number);
        }
    }
}

void SandboxWallet::markAllMessagesAsRead()
{
    if(conversations()){
        conversations()->markAllMessagesAsRead();
        if (auto list = AppModel::instance()->walletListPtr()) {
            list->updateUnreadMessage(walletId(),0);
        }
        if (auto list = AppModel::instance()->groupWalletListPtr()) {
            list->updateUnreadMessage(walletId(),0);
        }
    }
}

void SandboxWallet::GetReplaceGroups()
{
    const QString walletIdSnap = walletId();
    QPointer<SandboxWallet> safeThis(this);

    runInThread(
        this,
        [walletIdSnap]() -> QMap<QString, bool> {
            QWarningMessage msg;
            return bridge::GetReplaceGroups(walletIdSnap, msg);
        },
        [safeThis](QMap<QString, bool> groups) {
            if (!safeThis) {
                return;
            }

            QJsonArray array;
            for (auto it = groups.begin(); it != groups.end(); ++it) {
                QJsonObject js;
                js["group_id"] = it.key();
                js["accepted"] = it.value();
                array.append(js);
            }

            safeThis->m_replaceGroups = array;
            DBG_INFO << array;
            emit safeThis->replaceGroupsChanged();
        }
        );
}

QVariantList SandboxWallet::replaceGroups()
{
    return m_replaceGroups.toVariantList();
}

QString SandboxWallet::platformkeyPolicyType()
{
    if (m_nunchukConfig.get_platform_key().has_value()) {
        auto policies = m_nunchukConfig.get_platform_key().value().get_policies();
        bool has_global_policies = policies.get_global().has_value();
        if (has_global_policies) {
            auto global_policy = policies.get_global().value();
            if(global_policy.get_spending_limit().has_value()) {
                DBG_INFO;
                auto spending_limit = global_policy.get_spending_limit();
                QString amount = QString::fromStdString(spending_limit.value().get_amount());
                QString interval = qUtils::GroupSpendingLimitIntervalToString(spending_limit.value().get_interval());
                QString currency = QString::fromStdString(spending_limit.value().get_currency());
                QString displayInterval;
                if (interval == "DAILY") displayInterval = "Day";
                else if (interval == "WEEKLY") displayInterval = "Week";
                else if (interval == "MONTHLY") displayInterval = "Month";
                else if (interval == "YEARLY") displayInterval = "Year";
                else displayInterval = interval; // fallback

                QString policy_string = QString("%1 %2 / %3").arg(currency, amount, displayInterval);
                return policy_string;
            }
            else {
                return Strings.STR_QML_2148();
            }
        }
        else {
            return Strings.STR_QML_2150();
        }
    }
    return "";
}

int SandboxWallet::alertCount() const
{
    return isSandboxWallet() ? m_alertCount : 0;
}

bool SandboxWallet::setAlertCount(int count)
{
    if (m_alertCount == count) {
        return false;
    }
    m_alertCount = count;
    emit alertCountChanged();
    return true;
}

void SandboxWallet::requestAcceptReplaceGroup(const QString &sandbox_id)
{
    if (m_sandbox) {
        if (m_sandbox->AcceptReplaceGroup(walletId(), sandbox_id)) {
            GetReplaceGroups();
            m_sandbox->setScreenFlow("setup-group-wallet");
            AppModel::instance()->setNewWalletInfo(QWalletPtr(dynamic_cast<Wallet*>(this)));
            QSharedWallets::instance()->GetAllGroups();
            timeoutHandler(500,[=]{
                QEventProcessor::instance()->sendEvent(E::EVT_SETUP_GROUP_WALLET_REQUEST);
            });
        }
    }
}

void SandboxWallet::requestDeclineReplaceGroup(const QString &sandbox_id)
{
    if (m_sandbox) {
        if (m_sandbox->DeclineReplaceGroup(walletId(), sandbox_id)) {
            GetReplaceGroups();
        }
    }
}
