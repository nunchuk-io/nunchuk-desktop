#ifndef BIP138RECOVERY_H
#define BIP138RECOVERY_H

#include <QObject>
#include <atomic>
#include <memory>
#include <nunchuk.h>

class Bip138Recovery final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString state         READ state         NOTIFY stateChanged)
    Q_PROPERTY(int     checked       READ checked       NOTIFY progressChanged)
    Q_PROPERTY(int     total         READ total         NOTIFY progressChanged)
    Q_PROPERTY(QString recoveredName READ recoveredName NOTIFY recoveredNameChanged)
public:
    static Bip138Recovery *instance();
    Bip138Recovery(const Bip138Recovery &other) = delete;
    void operator=(const Bip138Recovery &other) = delete;

    QString state() const;
    int checked() const;
    int total() const;
    QString recoveredName() const;

    void start(const QString &backup, const QString &tempName);
    void retry();
    void reset();
    bool resumeAfterKeyAdded();
    bool hasRecoveredWallet() const;
    bool renameRecovered(const QString &name, QString &walletId, QString &finalName);
public slots:
    void cancel();
    void addKey();
    void dismiss();
signals:
    void stateChanged();
    void progressChanged();
    void recoveredNameChanged();
private:
    struct Result {
        nunchuk::Wallet wallet {false};
        int code {0};
        int type {0};
        QString what {};
    };
    Bip138Recovery();
    ~Bip138Recovery() override = default;
    void finish(int run, quint64 token, const Result &result);
    void setState(const QString &state);
    void setProgress(int checked, int total);
    void setRecovered(const QString &walletId, const QString &name);

    QString m_state {};
    int m_checked {0};
    int m_total {0};
    int m_run {0};
    bool m_busy {false};
    bool m_waitingForKey {false};
    std::shared_ptr<std::atomic<bool>> m_cancel {};
    QString m_backup {};
    QString m_tempName {};
    QString m_resumeFlow {};
    QString m_walletId {};
    QString m_recoveredName {};
};

#endif // BIP138RECOVERY_H
