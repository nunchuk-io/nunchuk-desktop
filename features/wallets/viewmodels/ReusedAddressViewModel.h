#pragma once

#include "features/wallets/usecases/GetReusedAddressesUseCase.h"
#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <nunchuk.h>
#include <vector>

namespace features::wallets::viewmodels {

class ReusedAddressViewModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString walletId READ walletId NOTIFY changed)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(int addressCount READ addressCount NOTIFY changed)
    Q_PROPERTY(qint64 totalSats READ totalSats NOTIFY changed)
    Q_PROPERTY(QString totalDisplay READ totalDisplay NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool bannerVisible READ bannerVisible NOTIFY changed)
    Q_PROPERTY(bool hasLockedCoins READ hasLockedCoins NOTIFY changed)
    Q_PROPERTY(bool moveActive READ moveActive WRITE setMoveActive NOTIFY moveActiveChanged)
    Q_PROPERTY(int separateTxCount READ separateTxCount NOTIFY separateChanged)
    Q_PROPERTY(QString separateTotalFeeDisplay READ separateTotalFeeDisplay NOTIFY separateChanged)
    Q_PROPERTY(QVariantList separateDrafts READ separateDrafts NOTIFY separateChanged)
    Q_PROPERTY(bool separateBusy READ separateBusy NOTIFY separateChanged)

  public:
    struct SeparatePlanItem {
        std::vector<nunchuk::UnspentOutput> coins;
        std::string address;
    };

    explicit ReusedAddressViewModel(QObject *parent = nullptr);

    QString walletId() const;
    QVariantList groups() const;
    int addressCount() const;
    qint64 totalSats() const;
    QString totalDisplay() const;
    bool loading() const;
    bool bannerVisible() const;
    bool hasLockedCoins() const;
    bool moveActive() const;
    int separateTxCount() const;
    QString separateTotalFeeDisplay() const;
    QVariantList separateDrafts() const;
    bool separateBusy() const;
    void setMoveActive(bool active);

  public slots:
    void refresh(const QString &walletId);
    void openScreen(const QString &walletId);
    void dismiss(const QString &walletId);
    bool isDismissed(const QString &walletId) const;
    QString displayAmount(qint64 sats) const;
    void selectAllReusedCoins();
    void unlockLockedCoins();
    void prepareSeparate(const QString &walletId);
    void createSeparate(const QString &walletId, bool randomize, int days);

  signals:
    void changed();
    void moveActiveChanged();
    void separateChanged();
    void separateReady();
    void separateFailed(const QString &message);
    void separateRandomizeFailed(const QString &message);
    void separateSyncFailed(int count);
    void separateCreated(const QStringList &txids);

  private:
    static QString dismissKey(const QString &walletId);
    std::vector<std::vector<nunchuk::UnspentOutput>> separateInputs() const;

    features::wallets::usecases::GetReusedAddressesUseCase m_useCase;
    QString m_walletId;
    QList<features::wallets::usecases::ReusedAddressGroup> m_groups;
    bool m_refreshRunning{false};
    bool m_refreshQueued{false};
    bool m_loading{false};
    bool m_dismissed{false};
    bool m_moveActive{false};

    struct SeparateResult {
        std::vector<nunchuk::Transaction> txs;
        bool ok{false};
        QString message;
        std::vector<SeparatePlanItem> plan;
        QStringList txids;
        QStringList syncedTxids;
        int syncFailed{0};
        QString randomizeError;
    };
    static qint64 currentFeeRate();
    QFutureWatcher<SeparateResult> m_separateWatcher;
    std::vector<nunchuk::Transaction> m_separateDrafts;
    std::vector<SeparatePlanItem> m_separatePlan;
    bool m_separateBusy{false};
    qint64 m_separateFeeRate{0};
};

} // namespace features::wallets::viewmodels
