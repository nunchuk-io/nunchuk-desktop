#ifndef QSIGNERMANAGEMENT_H
#define QSIGNERMANAGEMENT_H

#include <QObject>
#include <QVariant>
#include <QJsonObject>
#include "PrimaryKeyAccount.h"

typedef bool (*Execute)();
class QSignerManagement : public PrimaryKeyAccount
{
    Q_OBJECT
    Q_PROPERTY(QVariant currentSigner                 READ currentSigner                               NOTIFY currentSignerChanged)
private:
    QSignerManagement();
    ~QSignerManagement();
public:
    static QSignerManagement *instance();
    QSignerManagement(QSignerManagement &other) = delete;
    QSignerManagement(QSignerManagement const &other) = delete;
    void operator=(const QSignerManagement &other) = delete;

    void registerCreateMasterSigner(Execute func) override;
    bool finishCreateMasterSigner() override;

    void registerCreateRemoteSigner(Execute func) override;
    bool finishCreateRemoteSigner() override;

    void registerCreateSoftwareSigner(Execute func) override;
    bool finishCreateSoftwareSigner() override;

    void registerCreateSoftwareSignerXprv(Execute func) override;
    bool finishCreateSoftwareSignerXprv() override;

    void clearExecute();

    void requestCreateSignerFromBip138Recovery();

    void requestCreateSoftwareSigner(const QString &name,
                                 const QString &mnemonic,
                                 const QString &passphrase,
                                 bool replace = false);
    void requestCreateSoftwareSignerXprv(const QString &name,
                                     const QString &xprv,
                                     bool replace = false);

    void registerCreateTopUpXpub(Execute func);
    bool finishCreateTopUpXpub();
    void clearTopUpXpub();

    QJsonObject currentSignerJs() const;
    QVariant currentSigner() const;
    void setCurrentSigner(const QJsonObject &data);
    void updateXfpOfCurrentSigner(const QString &xfp);
    bool requestStartKeyReplacement(const QString &tag, std::function<void()> progress = nullptr);
    bool requestStartKeyCreate(const QString &tag, std::function<void()> progress = nullptr);
public slots:
    void requestCreateSignerFromHomeScreen();
    void requestCreateSignerFromReplaceScreen();
    void requestCreateSignerFromClaimScreen();
    
    QVariant miniscriptSupportedFirmwares(const QString& tag) const;
    // walletType ("MULTI_SIG"/"MINISCRIPT") filters supported_signers[] entries; empty = unfiltered.
    bool isSupportedInheritance(const QString& tag, const QString& walletType = QString()) const;
    bool isSupportedNotInheritance(const QString& tag, const QString& walletType = QString()) const;
    QVariant claimOptionsForTag(const QString& tag, const QString& walletType = QString()) const;
    QString claimNoteForTag(const QString& tag, const QString& walletType = QString()) const;
    // Forces a fresh setup-config fetch; setupConfigJs() otherwise caches for the whole app session.
    void refreshSetupConfig();
signals:
    void currentSignerChanged();
private:
    Execute m_executeMaster {nullptr};
    Execute m_executeRemote {nullptr};
    Execute m_executeSoftware {nullptr};
    Execute m_executeSoftXprv {nullptr};
    Execute m_executeTopUpXpub {nullptr};
    QJsonObject m_currentSigner {};
};

#endif // QSIGNERMANAGEMENT_H
