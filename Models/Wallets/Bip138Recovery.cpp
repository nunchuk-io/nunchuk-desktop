#include "Bip138Recovery.h"
#include "Models/AppModel.h"
#include "Models/OnBoardingModel.h"
#include "QEventProcessor.h"
#include "QAppEngine/QEventProcessor/Common/WorkerThread.h"
#include "Signers/QSignerManagement.h"
#include "ViewsEnums.h"
#include "bridgeifaces.h"
#include "localization/STR_CPP.h"
#include <QQmlEngine>

Bip138Recovery *Bip138Recovery::instance()
{
    static Bip138Recovery mInstance;
    return &mInstance;
}

Bip138Recovery::Bip138Recovery()
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
}

QString Bip138Recovery::state() const
{
    return m_state;
}

int Bip138Recovery::checked() const
{
    return m_checked;
}

int Bip138Recovery::total() const
{
    return m_total;
}

QString Bip138Recovery::recoveredName() const
{
    return m_recoveredName;
}

void Bip138Recovery::start(const QString &backup, const QString &tempName)
{
    if (m_busy) {
        AppModel::instance()->showToast(0, STR_CPP_145, EWARNING::WarningType::WARNING_MSG);
        return;
    }
    const int run = ++m_run;
    const quint64 token = bridge::nunchukInstanceToken();
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_busy = true;
    m_cancel = cancel;
    m_backup = backup;
    m_tempName = tempName;
    setProgress(0, 0);
    setState("running");

    auto progress = [this, run, token, cancel](int checked, int total) -> bool {
        QMetaObject::invokeMethod(this, [this, run, checked, total]() {
            if (run == m_run) {
                setProgress(checked, total);
            }
        }, Qt::QueuedConnection);
        return !appShuttingDown() && !cancel->load() && token == bridge::nunchukInstanceToken();
    };
    auto work = [backup, tempName, progress]() -> Result {
        Result result;
        QWarningMessage msg;
        result.wallet = bridge::RecoverBip138Wallet(backup, tempName, progress, msg);
        result.code = msg.code();
        result.type = msg.type();
        result.what = msg.what();
        return result;
    };
    runInThread(this, work, [this, run, token](const Result &result) {
        finish(run, token, result);
    });
}

void Bip138Recovery::finish(int run, quint64 token, const Result &result)
{
    m_busy = false;
    const bool current = run == m_run;
    if (token != bridge::nunchukInstanceToken()) {
        if (current) {
            reset();
        }
        return;
    }

    const bool ok = result.type == (int)EWARNING::WarningType::NONE_MSG;
    if (!current) {
        AppModel::instance()->startReloadWallets();
        if (ok) {
            const QString msg = QString("%1 has been successfully recovered").arg(QString::fromStdString(result.wallet.get_name()));
            AppModel::instance()->showToast(0, msg, EWARNING::WarningType::SUCCESS_MSG);
        }
        return;
    }

    if (result.code == nunchuk::NunchukException::DECRYPT_FAIL) {
        setState("needKey");
        return;
    }
    m_backup.clear();
    if (ok) {
        QWalletPtr wallet(new Wallet(result.wallet));
        setRecovered(wallet->walletId(), QString::fromStdString(result.wallet.get_name()));
        AppModel::instance()->setNewWalletInfo(wallet);
        AppModel::instance()->startReloadWallets();
        setState("");
        OnBoardingModel::instance()->setScreenFlow("updateWalletName");
        return;
    }
    if (result.code == nunchuk::NunchukException::ACTION_CANCELED) {
        AppModel::instance()->startReloadWallets();
    } else {
        const bool existed = result.code == nunchuk::StorageException::WALLET_EXISTED;
        AppModel::instance()->showToast(result.code,
                                        existed ? STR_CPP_144 : result.what,
                                        (EWARNING::WarningType)result.type);
    }
    setState("");
}

void Bip138Recovery::cancel()
{
    if (m_state != "running") {
        return;
    }
    m_cancel->store(true);
    setState("canceling");
}

void Bip138Recovery::reset()
{
    if (m_cancel) {
        m_cancel->store(true);
    }
    ++m_run;
    if (m_waitingForKey) {
        m_waitingForKey = false;
        QSignerManagement::instance()->clearExecute();
    }
    m_backup.clear();
    m_tempName.clear();
    setRecovered("", "");
    setState("");
}

void Bip138Recovery::dismiss()
{
    m_backup.clear();
    setState("");
}

void Bip138Recovery::addKey()
{
    m_resumeFlow = OnBoardingModel::instance()->screenFlow();
    m_waitingForKey = true;
    setState("");
    QSignerManagement::instance()->requestCreateSignerFromBip138Recovery();
}

bool Bip138Recovery::resumeAfterKeyAdded()
{
    if (!m_waitingForKey) {
        return false;
    }
    QEventProcessor::instance()->setCurrentFlow((int)ENUNCHUCK::IN_FLOW::FLOW_NONE);
    OnBoardingModel::instance()->setScreenFlow(m_resumeFlow);
    QEventProcessor::instance()->sendEvent(E::EVT_ONBOARDING_REQUEST);
    timeoutHandler(0, []() {
        Bip138Recovery::instance()->retry();
    });
    return true;
}

void Bip138Recovery::retry()
{
    if (!m_waitingForKey) {
        return;
    }
    m_waitingForKey = false;
    QSignerManagement::instance()->clearExecute();
    const QString backup = m_backup;
    const QString tempName = m_tempName;
    start(backup, tempName);
}

bool Bip138Recovery::hasRecoveredWallet() const
{
    const auto wallet = AppModel::instance()->newWalletInfoPtr();
    return !m_walletId.isEmpty() && wallet && wallet->walletId() == m_walletId;
}

bool Bip138Recovery::renameRecovered(const QString &name, QString &walletId, QString &finalName)
{
    walletId = m_walletId;
    finalName = name.trimmed();
    if (finalName.isEmpty() || finalName == m_recoveredName) {
        finalName = m_recoveredName;
        return true;
    }
    QWarningMessage msg;
    nunchuk::Wallet wallet = bridge::nunchukGetOriginWallet(m_walletId, msg);
    if (msg.type() == (int)EWARNING::WarningType::NONE_MSG) {
        wallet.set_name(finalName.toStdString());
        bridge::UpdateWallet(wallet, msg);
    }
    if (msg.type() != (int)EWARNING::WarningType::NONE_MSG) {
        AppModel::instance()->showToast(msg.code(), msg.what(), (EWARNING::WarningType)msg.type());
        return false;
    }
    return true;
}

void Bip138Recovery::setState(const QString &state)
{
    if (m_state == state) {
        return;
    }
    m_state = state;
    emit stateChanged();
}

void Bip138Recovery::setProgress(int checked, int total)
{
    if (m_checked == checked && m_total == total) {
        return;
    }
    m_checked = checked;
    m_total = total;
    emit progressChanged();
}

void Bip138Recovery::setRecovered(const QString &walletId, const QString &name)
{
    m_walletId = walletId;
    if (m_recoveredName == name) {
        return;
    }
    m_recoveredName = name;
    emit recoveredNameChanged();
}
