#include "ReusedAddressViewModel.h"
#include "Models/AppModel.h"
#include "Models/AppSetting.h"
#include "Models/WalletModel.h"
#include "Models/UTXOModel.h"
#include <QSet>
#include <map>
#include <set>
#include <QtConcurrent>
#include "ifaces/bridgeifaces.h"
#include "ifaces/nunchuckiface.h"
#include "ifaces/Servers/Byzantine.h"
#include "ifaces/Servers/Draco.h"
#include "features/transactions/usecases/CreateTransactionUseCase.h"
#include <algorithm>
#include "core/utils/StringUtils.h"
#include "qUtils.h"
#include <QLocale>
#include <QVariantMap>

namespace features::wallets::viewmodels {
using namespace features::wallets::usecases;

ReusedAddressViewModel::ReusedAddressViewModel(QObject *parent) : QObject(parent) {}

QString ReusedAddressViewModel::walletId() const {
    return m_walletId;
}

QVariantList ReusedAddressViewModel::groups() const {
    QVariantList list;
    for (const auto &group : m_groups) {
        QVariantList coins;
        QStringList outpoints;
        for (const auto &coin : group.coins) {
            QVariantMap item;
            const QString outpoint = QString("%1:%2").arg(QString::fromStdString(coin.get_txid())).arg(coin.get_vout());
            item["outpoint"] = outpoint;
            item["txid"] = QString::fromStdString(coin.get_txid());
            item["vout"] = coin.get_vout();
            item["amountSats"] = static_cast<qint64>(coin.get_amount());
            item["isChange"] = coin.is_change();
            item["isLocked"] = coin.is_locked();
            coins.append(item);
            outpoints.append(outpoint);
        }
        QVariantMap map;
        map["address"] = group.address;
        map["hasSpent"] = group.hasSpent;
        map["totalSats"] = group.totalSats;
        map["totalDisplay"] = displayAmount(group.totalSats);
        map["coins"] = coins;
        map["outpoints"] = outpoints;
        list.append(map);
    }
    return list;
}

int ReusedAddressViewModel::addressCount() const {
    return m_groups.size();
}

qint64 ReusedAddressViewModel::totalSats() const {
    qint64 total = 0;
    for (const auto &group : m_groups) {
        total += group.totalSats;
    }
    return total;
}

QString ReusedAddressViewModel::totalDisplay() const {
    return displayAmount(totalSats());
}

bool ReusedAddressViewModel::loading() const {
    return m_loading;
}

bool ReusedAddressViewModel::bannerVisible() const {
    return !m_dismissed && !m_groups.isEmpty();
}

bool ReusedAddressViewModel::hasLockedCoins() const {
    for (const auto &group : m_groups) {
        for (const auto &coin : group.coins) {
            if (coin.is_locked()) {
                return true;
            }
        }
    }
    return false;
}

bool ReusedAddressViewModel::moveActive() const {
    return m_moveActive;
}

void ReusedAddressViewModel::setMoveActive(bool active) {
    if (m_moveActive == active) {
        return;
    }
    m_moveActive = active;
    emit moveActiveChanged();
}

void ReusedAddressViewModel::selectAllReusedCoins() {
    auto wallet = AppModel::instance()->walletInfoPtr();
    if (!wallet || !wallet->utxoList()) {
        return;
    }
    QStringList outpoints;
    for (const auto &group : m_groups) {
        for (const auto &coin : group.coins) {
            outpoints.append(QString("%1:%2").arg(QString::fromStdString(coin.get_txid())).arg(coin.get_vout()));
        }
    }
    auto list = wallet->utxoList();
    list->selectAll(false);
    list->setSelectedAmong(outpoints, true);
}

QString ReusedAddressViewModel::dismissKey(const QString &walletId) {
    return QString("reused_address_dismissed_%1").arg(walletId);
}

bool ReusedAddressViewModel::isDismissed(const QString &walletId) const {
    return AppSetting::instance()->value(dismissKey(walletId), false).toBool();
}

QString ReusedAddressViewModel::displayAmount(qint64 sats) const {
    if (static_cast<int>(AppSetting::Unit::SATOSHI) == AppSetting::instance()->unit()) {
        return QLocale(QLocale::English).toString(sats);
    }
    return qUtils::QValueFromAmount(sats);
}

void ReusedAddressViewModel::dismiss(const QString &walletId) {
    if (walletId.isEmpty()) {
        return;
    }
    AppSetting::instance()->setValue(dismissKey(walletId), true);
    if (walletId == m_walletId) {
        m_dismissed = true;
        emit changed();
    }
}

void ReusedAddressViewModel::openScreen(const QString &walletId) {
    if (walletId.isEmpty()) {
        return;
    }
    refresh(walletId);
    auto appModel = AppModel::instance();
    QWalletPtr wallet = appModel->walletInfoPtr();
    if (!wallet || wallet->walletId() != walletId) {
        wallet = appModel->walletListPtr() ? appModel->walletListPtr()->getWalletById(walletId) : QWalletPtr();
    }
    DBG_INFO << "open reused screen" << walletId << (wallet ? "wallet found" : "wallet missing");
    if (wallet) {
        wallet->setIsViewReusedShow(true);
    }
}

void ReusedAddressViewModel::refresh(const QString &walletId) {
    if (walletId.isEmpty()) {
        return;
    }
    if (walletId != m_walletId) {
        m_walletId = walletId;
        m_groups.clear();
    }
    m_dismissed = isDismissed(walletId);
    if (m_refreshRunning) {
        m_refreshQueued = true;
        return;
    }

    bool escrow = false;
    auto appModel = AppModel::instance();
    if (appModel && appModel->walletListPtr()) {
        auto wallet = appModel->walletListPtr()->getWalletById(walletId);
        if (wallet) {
            escrow = wallet->walletEscrow();
        }
    }

    GetReusedAddressesInput input;
    input.walletId = walletId;
    input.includeEmpty = false;
    input.isEscrow = escrow;

    m_refreshRunning = true;
    m_loading = true;
    emit changed();
    m_useCase.executeAsync(input, [this, walletId](const core::usecase::Result<GetReusedAddressesOutput> &result) {
        m_refreshRunning = false;
        if (walletId == m_walletId) {
            m_loading = false;
            QSet<QString> badgeAddresses;
            if (result.isSuccess()) {
                m_groups = result.value().groups;
                for (const auto &address : result.value().addresses) {
                    badgeAddresses.insert(address);
                }
                bridge::setReusedAddressCache(walletId, badgeAddresses);
                auto wallet = AppModel::instance()->walletInfoPtr();
                if (wallet && wallet->walletId() == walletId && wallet->utxoList()) {
                    wallet->utxoList()->applyReusedAddresses(badgeAddresses);
                }
            }
            emit changed();
        }
        if (m_refreshQueued) {
            m_refreshQueued = false;
            refresh(m_walletId);
        }
    });
}

std::vector<std::vector<nunchuk::UnspentOutput>> ReusedAddressViewModel::separateInputs() const {
    std::vector<std::vector<nunchuk::UnspentOutput>> inputs;
    for (const auto &group : m_groups) {
        std::vector<nunchuk::UnspentOutput> coins;
        for (const auto &coin : group.coins) {
            coins.push_back(coin);
        }
        if (!coins.empty()) {
            inputs.push_back(std::move(coins));
        }
    }
    return inputs;
}

int ReusedAddressViewModel::separateTxCount() const {
    return static_cast<int>(m_separateDrafts.size());
}

QString ReusedAddressViewModel::separateTotalFeeDisplay() const {
    qint64 fee = 0;
    for (const auto &tx : m_separateDrafts) {
        fee += tx.get_fee();
    }
    return displayAmount(fee);
}

QVariantList ReusedAddressViewModel::separateDrafts() const {
    QVariantList list;
    for (const auto &tx : m_separateDrafts) {
        QVariantMap map;
        const auto &outputs = tx.get_outputs();
        qint64 amount = 0;
        QString address;
        for (const auto &out : outputs) {
            address = QString::fromStdString(out.first);
            amount += out.second;
        }
        map["address"] = address;
        map["amountDisplay"] = displayAmount(amount);
        map["feeDisplay"] = displayAmount(tx.get_fee());
        map["totalDisplay"] = displayAmount(amount + tx.get_fee());
        map["amountSats"] = amount;
        map["feeSats"] = static_cast<qint64>(tx.get_fee());
        list.append(map);
    }
    return list;
}

bool ReusedAddressViewModel::separateBusy() const {
    return m_separateBusy;
}

qint64 ReusedAddressViewModel::currentFeeRate() {
    qint64 feerate = AppModel::instance()->hourFeeOrigin();
    if (AppSetting::instance()->feeSetting() == static_cast<int>(ENUNCHUCK::Fee_Setting::PRIORITY)) {
        feerate = AppModel::instance()->fastestFeeOrigin();
    } else if (AppSetting::instance()->feeSetting() == static_cast<int>(ENUNCHUCK::Fee_Setting::STANDARD)) {
        feerate = AppModel::instance()->halfHourFeeOrigin();
    }
    return feerate;
}

void ReusedAddressViewModel::unlockLockedCoins() {
    auto wallet = AppModel::instance()->walletInfoPtr();
    if (!wallet) {
        return;
    }
    std::vector<nunchuk::UnspentOutput> locked;
    for (const auto &group : m_groups) {
        for (const auto &coin : group.coins) {
            if (coin.is_locked()) {
                locked.push_back(coin);
            }
        }
    }
    wallet->UnlockCoins(locked);
}

namespace {
struct SeparateParams {
    QString walletId;
    qint64 feeRate{0};
    bool miniscript{false};
    std::vector<std::vector<nunchuk::UnspentOutput>> inputs;
    std::vector<ReusedAddressViewModel::SeparatePlanItem> plan;
};

std::vector<std::string> nextNewAddresses(const std::string &walletId, size_t count) {
    QWarningMessage usedMsg;
    QWarningMessage unusedMsg;
    QWarningMessage walletMsg;
    const auto used = nunchukiface::instance()->GetAddresses(walletId, true, false, usedMsg);
    const auto unused = nunchukiface::instance()->GetAddresses(walletId, false, false, unusedMsg);
    const auto wallet = nunchukiface::instance()->GetWallet(walletId, walletMsg);
    if (!usedMsg.isSuccess() || !unusedMsg.isSuccess() || !walletMsg.isSuccess() || count == 0) {
        return {};
    }
    int first = 0;
    for (const auto *addresses : {&used, &unused}) {
        if (addresses->empty()) {
            continue;
        }
        QWarningMessage indexMsg;
        const int index = nunchukiface::instance()->GetAddressIndex(walletId, addresses->back(), indexMsg);
        if (!indexMsg.isSuccess() || index < 0) {
            return {};
        }
        first = std::max(first, index + 1);
    }
    try {
        return nunchuk::Utils::DeriveAddresses(wallet, first, first + static_cast<int>(count) - 1);
    } catch (const std::exception &e) {
        DBG_ERROR << "Could not derive new addresses:" << e.what();
        return {};
    }
}

bool registerPlanAddresses(const std::string &walletId, const std::vector<ReusedAddressViewModel::SeparatePlanItem> &plan) {
    for (const auto &item : plan) {
        QWarningMessage msg;
        const std::string address = nunchukiface::instance()->NewAddress(walletId, false, msg);
        if (!msg.isSuccess() || address != item.address) {
            DBG_ERROR << "Separate address is no longer the next new address";
            return false;
        }
    }
    return true;
}

bool isPendingStatus(nunchuk::CoinStatus status) {
    return status == nunchuk::CoinStatus::OUTGOING_PENDING_SIGNATURES || status == nunchuk::CoinStatus::OUTGOING_PENDING_BROADCAST ||
           status == nunchuk::CoinStatus::OUTGOING_PENDING_CONFIRMATION;
}

bool availableOutpoints(const std::string &walletId, std::set<std::pair<std::string, int>> &available) {
    QWarningMessage msg;
    const auto current = nunchukiface::instance()->GetUnspentOutputs(walletId, msg);
    if (!msg.isSuccess()) {
        return false;
    }
    for (const auto &coin : current) {
        if (!isPendingStatus(coin.get_status()) && !coin.is_locked()) {
            available.insert({coin.get_txid(), coin.get_vout()});
        }
    }
    return true;
}

bool freshInputs(const std::string &walletId, const std::vector<std::vector<nunchuk::UnspentOutput>> &source,
                 std::vector<std::vector<nunchuk::UnspentOutput>> &result) {
    std::set<std::pair<std::string, int>> available;
    if (!availableOutpoints(walletId, available)) {
        return false;
    }
    for (const auto &group : source) {
        std::vector<nunchuk::UnspentOutput> kept;
        for (const auto &coin : group) {
            if (available.count({coin.get_txid(), coin.get_vout()}) > 0) {
                kept.push_back(coin);
            }
        }
        if (!kept.empty()) {
            result.push_back(std::move(kept));
        }
    }
    return true;
}

bool planStillValid(const std::string &walletId, const std::vector<ReusedAddressViewModel::SeparatePlanItem> &plan) {
    std::set<std::pair<std::string, int>> available;
    if (!availableOutpoints(walletId, available)) {
        return false;
    }
    for (const auto &item : plan) {
        for (const auto &coin : item.coins) {
            if (available.count({coin.get_txid(), coin.get_vout()}) == 0) {
                return false;
            }
        }
    }
    return true;
}

bool buildSeparateTransactions(const SeparateParams &params, bool create, bool useScriptPath, const nunchuk::SigningPath &path,
                               std::vector<nunchuk::Transaction> &txs, std::vector<ReusedAddressViewModel::SeparatePlanItem> &plan) {
    const std::string walletId = params.walletId.toStdString();
    std::vector<ReusedAddressViewModel::SeparatePlanItem> items;
    std::vector<std::string> addresses;
    if (create) {
        if (params.plan.empty() || !planStillValid(walletId, params.plan) || !registerPlanAddresses(walletId, params.plan)) {
            return false;
        }
        items = params.plan;
    } else {
        std::vector<std::vector<nunchuk::UnspentOutput>> inputs;
        if (!freshInputs(walletId, params.inputs, inputs) || inputs.empty()) {
            return false;
        }
        addresses = nextNewAddresses(walletId, inputs.size());
        if (addresses.size() < inputs.size()) {
            return false;
        }
        for (const auto &coins : inputs) {
            items.push_back({coins, std::string()});
        }
    }
    for (auto &item : items) {
        if (!create) {
            item.address = addresses[plan.size()];
        }
        nunchuk::Amount total = 0;
        for (const auto &coin : item.coins) {
            total += coin.get_amount();
        }
        std::map<std::string, nunchuk::Amount> outputs;
        outputs[item.address] = total;
        QWarningMessage msg;
        nunchuk::Transaction tx;
        if (create) {
            tx = nunchukiface::instance()->CreateTransaction(walletId, outputs, std::string(), item.coins, params.feeRate, true, std::string(), false, useScriptPath, path, msg);
        } else {
            tx = nunchukiface::instance()->DraftTransaction(walletId, outputs, item.coins, params.feeRate, true, std::string(), useScriptPath, path, msg);
        }
        if (!msg.isSuccess()) {
            continue;
        }
        txs.push_back(tx);
        if (!create) {
            plan.push_back(item);
        }
    }
    return !txs.empty();
}

bool cheapestSigningPath(const QString &walletId, qint64 feeRate, nunchuk::SigningPath &path) {
    QWarningMessage msg;
    auto estimates = nunchukiface::instance()->EstimateConsolidateFeeForSigningPaths(walletId.toStdString(), feeRate, true, msg);
    if (!msg.isSuccess()) {
        return false;
    }
    estimates.erase(std::remove_if(estimates.begin(), estimates.end(), [](const auto &e) {
        return e.second <= 0;
    }), estimates.end());
    if (estimates.empty()) {
        return false;
    }
    auto best = std::min_element(estimates.begin(), estimates.end(), [](const auto &a, const auto &b) {
        return a.second < b.second;
    });
    path = best->first;
    return true;
}
} // namespace

void ReusedAddressViewModel::prepareSeparate(const QString &walletId) {
    if (m_separateBusy || walletId.isEmpty()) {
        return;
    }
    if (walletId != m_walletId) {
        emit separateFailed(QString());
        return;
    }
    auto wallet = AppModel::instance()->walletListPtr() ? AppModel::instance()->walletListPtr()->getWalletById(walletId) : QWalletPtr();
    if (!wallet) {
        emit separateFailed(QString());
        return;
    }
    m_separateBusy = true;
    m_separateDrafts.clear();
    m_separatePlan.clear();
    AppModel::instance()->startGetEstimatedFee();
    emit separateChanged();
    m_separateFeeRate = currentFeeRate();
    SeparateParams params;
    params.walletId = walletId;
    params.feeRate = m_separateFeeRate;
    params.miniscript = wallet->walletType() == static_cast<int>(nunchuk::WalletType::MINISCRIPT);
    params.inputs = separateInputs();
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(&m_separateWatcher, &QFutureWatcher<SeparateResult>::finished, this, [this, connection]() {
        disconnect(*connection);
        const SeparateResult result = m_separateWatcher.result();
        m_separateBusy = false;
        if (result.ok && !result.txs.empty()) {
            m_separateDrafts = result.txs;
            m_separatePlan = result.plan;
            emit separateChanged();
            emit separateReady();
        } else {
            m_separateDrafts.clear();
            m_separatePlan.clear();
            emit separateChanged();
            emit separateFailed(result.message);
        }
    });
    m_separateWatcher.setFuture(QtConcurrent::run([params]() {
        SeparateResult result;
        nunchuk::SigningPath path;
        bool useScriptPath = false;
        if (params.miniscript) {
            useScriptPath = cheapestSigningPath(params.walletId, params.feeRate, path);
        }
        result.ok = buildSeparateTransactions(params, false, useScriptPath, path, result.txs, result.plan);
        return result;
    }));
}

void ReusedAddressViewModel::createSeparate(const QString &walletId, bool randomize, int days) {
    if (m_separateBusy || walletId.isEmpty()) {
        return;
    }
    if (walletId != m_walletId) {
        emit separateFailed(QString());
        return;
    }
    auto wallet = AppModel::instance()->walletListPtr() ? AppModel::instance()->walletListPtr()->getWalletById(walletId) : QWalletPtr();
    if (!wallet) {
        emit separateFailed(QString());
        return;
    }
    m_separateBusy = true;
    emit separateChanged();
    SeparateParams params;
    params.walletId = walletId;
    params.feeRate = m_separateFeeRate > 0 ? m_separateFeeRate : currentFeeRate();
    params.miniscript = wallet->walletType() == static_cast<int>(nunchuk::WalletType::MINISCRIPT);
    params.inputs = separateInputs();
    params.plan = m_separatePlan;
    const QString groupId = wallet->groupId();
    const bool isGroup = qUtils::isValidGroup(groupId);
    const bool isAssisted = wallet->isAssistedWallet();
    const bool doRandomize = randomize && isAssisted;
    const bool syncServer = wallet->canSyncWithServer();
    features::transactions::usecases::CreateTransactionInput baseInput;
    baseInput.wallet_id = walletId;
    baseInput.group_id = groupId;
    baseInput.isClaimed = wallet->isClaimed();
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(&m_separateWatcher, &QFutureWatcher<SeparateResult>::finished, this, [this, connection, walletId, wallet]() {
        disconnect(*connection);
        const SeparateResult result = m_separateWatcher.result();
        m_separateBusy = false;
        m_separateDrafts.clear();
        m_separatePlan.clear();
        emit separateChanged();
        if (!result.ok || result.txids.isEmpty()) {
            emit separateFailed(result.message);
            return;
        }
        AppModel::instance()->requestSyncWalletDb(walletId);
        wallet->RequestGetCoins();
        if (result.syncFailed > 0) {
            emit separateSyncFailed(result.syncFailed);
        }
        if (!result.randomizeError.isNull()) {
            emit separateRandomizeFailed(result.randomizeError);
        }
        emit separateCreated(result.txids);
    });
    m_separateWatcher.setFuture(QtConcurrent::run([params, baseInput, isGroup, doRandomize, syncServer, groupId, days]() {
        SeparateResult result;
        nunchuk::SigningPath path;
        bool useScriptPath = false;
        if (params.miniscript) {
            useScriptPath = cheapestSigningPath(params.walletId, params.feeRate, path);
        }
        result.ok = buildSeparateTransactions(params, true, useScriptPath, path, result.txs, result.plan);
        if (!result.ok) {
            return result;
        }
        for (const auto &tx : result.txs) {
            const QString txid = QString::fromStdString(tx.get_txid());
            result.txids.append(txid);
            if (!syncServer) {
                continue;
            }
            const QString psbt = QString::fromStdString(tx.get_psbt());
            const QString note = QString::fromStdString(tx.get_memo());
            QJsonObject data;
            QString syncError;
            bool synced = false;
            if (isGroup) {
                synced = Byzantine::instance()->CreateTransaction(baseInput.group_id, baseInput.wallet_id, psbt, note, data, syncError);
            } else if (baseInput.isClaimed) {
                synced = Draco::instance()->ClaimingWalletTransactionSync(baseInput.wallet_id, psbt, data, syncError);
            } else {
                synced = Draco::instance()->assistedWalletCreateTx(baseInput.wallet_id, psbt, note);
            }
            if (synced) {
                result.syncedTxids.append(txid);
            } else {
                result.syncFailed++;
            }
        }
        if (doRandomize && !result.syncedTxids.isEmpty()) {
            QString errormsg;
            bool ok = false;
            if (isGroup) {
                QJsonObject output;
                ok = Byzantine::instance()->RandomizeBroadcastTransactions(groupId, params.walletId, result.syncedTxids, days, output, errormsg);
            } else {
                ok = Draco::instance()->assistedWalletBatchRandomizeBroadcast(params.walletId, result.syncedTxids, days, errormsg);
            }
            if (!ok) {
                result.randomizeError = errormsg.isNull() ? QString("") : errormsg;
            }
        }
        return result;
    }));
}

} // namespace features::wallets::viewmodels
