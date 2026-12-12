#include "QGuestMigration.h"
#include <algorithm>
#include <QApplication>
#include <QCryptographicHash>
#include <QCursor>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QFutureWatcher>
#include <QtConcurrent>
#include "AppModel.h"
#include "AppSetting.h"
#include "bridgeifaces.h"
#include "nunchuckiface.h"
#include "QWarningMessage.h"
#include "Servers/Draco.h"
#include "Chats/ClientController.h"
#include "Chats/matrixifaces.h"
#include "QEventProcessor.h"
#include "QOutlog.h"

namespace {
const char *kPendingPromptKey = "guestMigration/pendingPromptAccount";
const char *kDecryptingChainsKey = "guestMigration/decryptingChains";

QString chainDirName(nunchuk::Chain chain)
{
    switch (chain) {
    case nunchuk::Chain::MAIN: return "mainnet";
    case nunchuk::Chain::TESTNET: return "testnet";
    case nunchuk::Chain::SIGNET: return "signet";
    case nunchuk::Chain::REGTEST: return "regtest";
    }
    return "mainnet";
}

const QList<nunchuk::Chain> &allChains()
{
    static const QList<nunchuk::Chain> chains {nunchuk::Chain::MAIN, nunchuk::Chain::TESTNET,
                                               nunchuk::Chain::SIGNET, nunchuk::Chain::REGTEST};
    return chains;
}

int countStorageIds(const QString &path)
{
    QDir dir(path);
    if (!dir.exists()) return 0;
    int count = 0;
    const QStringList names = dir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString &name : names) {
        if (name.size() == 8) count++;
    }
    return count;
}

int guestChainEncryptionState(const QString &chainPath)
{
    static const QByteArray kPlainHeader("SQLite format 3");
    const QStringList folders {QStringLiteral("wallets"), QStringLiteral("signers")};
    for (const QString &folder : folders) {
        QDir dir(QDir(chainPath).filePath(folder));
        if (!dir.exists()) continue;
        const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const QFileInfo &info : entries) {
            if (info.fileName().size() != 8) continue;
            QFile file(info.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly)) continue;
            const QByteArray header = file.read(kPlainHeader.size());
            if (header.size() < kPlainHeader.size()) continue;
            return header == kPlainHeader ? 1 : 0;
        }
    }
    return -1;
}

bool hasAnyFile(const QString &path)
{
    QFileInfo info(path);
    if (!info.exists()) return false;
    if (!info.isDir()) return true;
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    return it.hasNext();
}

QSettings *rootSettings()
{
    return static_cast<QSettings *>(AppSetting::instance());
}
}

QGuestMigration::QGuestMigration(QObject *parent) : QObject(parent)
{
    connect(CLIENT_INSTANCE, &ClientController::isNunchukLoggedInChanged, this, &QGuestMigration::refresh);
    connect(AppModel::instance(), &AppModel::walletListChanged, this, &QGuestMigration::refresh);
    connect(AppModel::instance(), &AppModel::masterSignerListChanged, this, &QGuestMigration::refresh);
    connect(AppModel::instance(), &AppModel::remoteSignerListChanged, this, &QGuestMigration::refresh);
}

QGuestMigration *QGuestMigration::instance()
{
    static QGuestMigration mInstance;
    return &mInstance;
}

int QGuestMigration::walletCount() const { return m_walletCount; }

int QGuestMigration::keyCount() const { return m_keyCount; }

bool QGuestMigration::canMigrate() const { return m_canMigrate; }

bool QGuestMigration::busy() const { return m_busy; }

void QGuestMigration::setBusy(bool busy)
{
    if (m_busy == busy) return;
    m_busy = busy;
    emit busyChanged();
}

bool QGuestMigration::isAccountReady() const
{
    return CLIENT_INSTANCE->isNunchukLoggedIn()
           && bridge::nunchukCurrentMode() == ONLINE_MODE
           && !Draco::instance()->Uid().isEmpty();
}

bool QGuestMigration::guestEncrypted() const
{
    bool anyEncrypted = false;
    bool anyPlain = false;
    const QString base = guestBasePath();
    for (nunchuk::Chain chain : guestChainsWithData()) {
        const int state = guestChainEncryptionState(QDir(base).filePath(chainDirName(chain)));
        if (state == 0) anyEncrypted = true;
        else if (state == 1) anyPlain = true;
    }
    if (anyEncrypted) return true;
    if (anyPlain) return false;
    return rootSettings()->value("enableDBEncryption", false).toBool();
}

QString QGuestMigration::guestBasePath() const
{
    return AppSetting::instance()->storagePath();
}

QString QGuestMigration::accountDirName(const QString &account) const
{
    QByteArray digest = QCryptographicHash::hash(account.toLower().toUtf8(), QCryptographicHash::Sha256);
    std::reverse(digest.begin(), digest.end());
    return QString::fromLatin1(digest.toHex());
}

QList<nunchuk::Chain> QGuestMigration::guestChainsWithData() const
{
    QList<nunchuk::Chain> chains;
    const QString base = guestBasePath();
    for (nunchuk::Chain chain : allChains()) {
        const QString chainPath = QDir(base).filePath(chainDirName(chain));
        if (hasAnyFile(QDir(chainPath).filePath("wallets"))
            || hasAnyFile(QDir(chainPath).filePath("signers"))
            || QFileInfo::exists(QDir(chainPath).filePath("room"))) {
            chains.append(chain);
        }
    }
    return chains;
}

void QGuestMigration::refresh()
{
    if (m_busy) return;
    int wallets = 0;
    int keys = 0;
    bool can = false;
    const QString base = guestBasePath();
    if (!base.isEmpty() && isAccountReady()) {
        for (nunchuk::Chain c : allChains()) {
            const QString chainPath = QDir(base).filePath(chainDirName(c));
            wallets += countStorageIds(QDir(chainPath).filePath("wallets"));
            keys += countStorageIds(QDir(chainPath).filePath("signers"));
        }
        bool accountHasData = false;
        const QString accountPath = QDir(base).filePath(accountDirName(Draco::instance()->Uid()));
        if (QFileInfo::exists(QDir(accountPath).filePath("decoy"))) {
            accountHasData = true;
        }
        for (nunchuk::Chain c : allChains()) {
            if (accountHasData) break;
            const QString accChain = QDir(accountPath).filePath(chainDirName(c));
            accountHasData = hasAnyFile(QDir(accChain).filePath("wallets"))
                             || hasAnyFile(QDir(accChain).filePath("signers"));
        }
        can = (wallets + keys) > 0 && !accountHasData;
    }
    if (m_walletCount != wallets || m_keyCount != keys || m_canMigrate != can) {
        m_walletCount = wallets;
        m_keyCount = keys;
        m_canMigrate = can;
        emit statusChanged();
    }
}

void QGuestMigration::markNewAccount(const QString &email)
{
    if (email.isEmpty()) return;
    rootSettings()->setValue(kPendingPromptKey, email.toLower());
}

void QGuestMigration::prepareAccountInstance(const QString &account)
{
    m_instanceAccount = account.toLower();
}

bool QGuestMigration::readInterruptedJournal(bool &keep, QString &hash) const
{
    const QString base = guestBasePath();
    if (base.isEmpty()) return false;
    QFile file(QDir(base).filePath("migrate.json"));
    if (!file.exists()) return false;
    keep = false;
    hash.clear();
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
        keep = obj.value("keep").toBool(false);
        hash = obj.value("hash").toString();
    }
    return true;
}

bool QGuestMigration::blockForInterruptedMigration()
{
    if (m_interruptedConfirmed) return false;
    bool keep = false;
    QString hash;
    if (!readInterruptedJournal(keep, hash)) return false;
    QMetaObject::invokeMethod(this, [this, keep]() { emit interruptedMigrationFound(keep); }, Qt::QueuedConnection);
    return true;
}

void QGuestMigration::resolveInterrupted(bool proceed)
{
    if (proceed) {
        m_interruptedConfirmed = true;
        return;
    }
    bool keep = false;
    QString hash;
    if (!readInterruptedJournal(keep, hash) || !keep) return;
    const QString base = guestBasePath();
    if (QRegularExpression("^[0-9a-f]{64}$").match(hash).hasMatch()) {
        QDir(QDir(base).filePath(hash + ".migrating")).removeRecursively();
    }
    QFile::remove(QDir(base).filePath("migrate.json"));
}

void QGuestMigration::onAccountInstanceReady()
{
    refresh();
    const QString pending = rootSettings()->value(kPendingPromptKey).toString();
    if (pending.isEmpty() || m_busy) return;
    const QString email = Draco::instance()->emailRequested().toLower();
    const QString uid = Draco::instance()->Uid().toLower();
    if (pending != email && pending != uid && pending != m_instanceAccount) return;
    rootSettings()->remove(kPendingPromptKey);
    m_promptActive = true;
    timeoutHandler(1000, [this]() {
        refresh();
        if (m_canMigrate) {
            emit promptRequested(m_walletCount, m_keyCount);
        } else {
            releasePrompt(false);
        }
    });
}

bool QGuestMigration::accountEncrypted() const
{
    return AppSetting::instance()->enableDBEncryption();
}

void QGuestMigration::recoverInterruptedDecryption()
{
    const QStringList chains = rootSettings()->value(kDecryptingChainsKey).toStringList();
    if (chains.isEmpty()) return;
    const QString base = guestBasePath();
    if (base.isEmpty()) return;
    int plain = 0;
    int encrypted = 0;
    for (const QString &name : chains) {
        const int state = guestChainEncryptionState(QDir(base).filePath(name));
        if (state == 1) plain++;
        else if (state == 0) encrypted++;
    }
    if (plain > 0 && encrypted > 0) {
        DBG_ERROR << "Guest databases are partially decrypted after an interrupted migration";
        return;
    }
    if (plain > 0) {
        DBG_WARN << "Guest databases were left decrypted after an interrupted migration, disabling Guest encryption flag";
        rootSettings()->setValue("enableDBEncryption", false);
    }
    rootSettings()->remove(kDecryptingChainsKey);
    rootSettings()->sync();
}

bool QGuestMigration::deferOnboarding()
{
    if (m_promptActive || m_busy) {
        m_onboardingDeferred = true;
        return true;
    }
    return false;
}

void QGuestMigration::releasePrompt(bool migrated)
{
    m_promptActive = false;
    if (migrated) {
        AppSetting::instance()->setIsFirstTimeOnboarding(true);
    }
    if (m_onboardingDeferred) {
        m_onboardingDeferred = false;
        AppModel::instance()->requestOnboarding();
    }
}

void QGuestMigration::requestPrompt()
{
    if (m_busy) return;
    refresh();
    if (m_canMigrate && accountEncrypted()) {
        emit migrateFinished(false, false, 0, 0, QStringLiteral("ACCOUNT_ENCRYPTED"), QString());
        return;
    }
    if (m_canMigrate) {
        m_promptActive = true;
        emit promptRequested(m_walletCount, m_keyCount);
    }
}

void QGuestMigration::dismissPrompt()
{
    if (m_busy) return;
    releasePrompt(false);
}

bool QGuestMigration::restoreGuestPassphrase(const std::string &storage, const QList<nunchuk::Chain> &chains, const std::string &passphrase)
{
    bool ok = true;
    for (nunchuk::Chain chain : chains) {
        QWarningMessage msg;
        nunchukiface::instance()->SetStoragePassphrase(storage, "", chain, "", passphrase, msg);
        if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
            DBG_ERROR << "Restore guest passphrase failed" << chainDirName(chain) << msg.code();
            ok = false;
        }
    }
    return ok;
}

QGuestMigration::Result QGuestMigration::runMigration(const std::string &storage, const std::string &account, bool keep,
                                                      bool encrypted, const std::string &passphrase, const QList<nunchuk::Chain> &chains)
{
    Result result;
    QList<nunchuk::Chain> decrypted;
    if (encrypted) {
        for (nunchuk::Chain chain : chains) {
            QWarningMessage msg;
            nunchukiface::instance()->SetStoragePassphrase(storage, "", chain, passphrase, "", msg);
            if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
                if (!restoreGuestPassphrase(storage, decrypted, passphrase)) {
                    result.restoreFailed = true;
                }
                result.code = msg.code();
                result.message = msg.what();
                result.invalidPassphrase = msg.code() == nunchuk::NunchukException::INVALID_PASSPHRASE;
                return result;
            }
            decrypted.append(chain);
        }
    }

    QWarningMessage migrateMsg;
    nunchukiface::instance()->MigrateGuestToAccount(storage, account, keep, migrateMsg);
    result.success = (int)EWARNING::WarningType::NONE_MSG == migrateMsg.type();
    if (!result.success) {
        result.code = migrateMsg.code();
        result.message = migrateMsg.what();
    }
    if (encrypted && (keep || !result.success)) {
        if (!restoreGuestPassphrase(storage, decrypted, passphrase)) {
            result.restoreFailed = true;
        }
    }
    return result;
}

QString QGuestMigration::failReason(const Result &result)
{
    if (result.success) return QString();
    if (result.code == nunchuk::NunchukException::INVALID_STATE
        && result.message.contains("already has data", Qt::CaseInsensitive)) {
        return QStringLiteral("ACCOUNT_HAS_DATA");
    }
    if (result.code == nunchuk::NunchukException::INVALID_PARAMETER) {
        return QStringLiteral("INVALID_ACCOUNT");
    }
    return QStringLiteral("GENERIC");
}

void QGuestMigration::migrate(bool keep, const QString &passphrase)
{
    if (m_busy) return;
    if (blockForInterruptedMigration()) {
        releasePrompt(false);
        return;
    }
    m_promptActive = true;
    refresh();
    if (!m_canMigrate) {
        emit migrateFinished(false, keep, 0, 0, QStringLiteral("UNAVAILABLE"), QString());
        releasePrompt(false);
        return;
    }
    if (accountEncrypted()) {
        emit migrateFinished(false, keep, 0, 0, QStringLiteral("ACCOUNT_ENCRYPTED"), QString());
        releasePrompt(false);
        return;
    }
    const bool encrypted = guestEncrypted();
    if (encrypted && passphrase.isEmpty()) {
        emit passphraseRequired(keep);
        return;
    }

    QWarningMessage pathMsg;
    nunchuk::AppSettings settings;
    if (!bridge::configureFilesystemPaths(settings, pathMsg)) {
        emit migrateFinished(false, keep, 0, 0, QStringLiteral("GENERIC"), pathMsg.what());
        releasePrompt(false);
        return;
    }
    const std::string storage = settings.get_storage_path();
    const std::string account = Draco::instance()->Uid().toStdString();
    const std::string guestPass = passphrase.toStdString();
    const int wallets = m_walletCount;
    const int keys = m_keyCount;
    const QList<nunchuk::Chain> chains = guestChainsWithData();
    QList<nunchuk::Chain> decryptChains;
    if (encrypted) {
        const QString guestBase = guestBasePath();
        for (nunchuk::Chain chain : chains) {
            if (guestChainEncryptionState(QDir(guestBase).filePath(chainDirName(chain))) != 1) {
                decryptChains.append(chain);
            }
        }
    }

    setBusy(true);
    if (encrypted) {
        QStringList names;
        for (nunchuk::Chain chain : decryptChains) {
            names.append(chainDirName(chain));
        }
        rootSettings()->setValue(kDecryptingChainsKey, names);
        rootSettings()->sync();
    }
    matrixifaces::instance()->resetMatrixInstance();
    nunchukiface::instance()->stopInstance(LOCAL_MODE);
    nunchukiface::instance()->stopInstance(ONLINE_MODE);

    auto watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher, keep, wallets, keys, encrypted, account]() {
        const Result result = watcher->result();
        watcher->deleteLater();
        if (encrypted && !result.restoreFailed) {
            rootSettings()->remove(kDecryptingChainsKey);
            rootSettings()->sync();
        }
        if (Draco::instance()->Uid().toStdString() != account) {
            setBusy(false);
            refresh();
            emit migrateFinished(result.success, keep, wallets, keys, failReason(result), result.message);
            releasePrompt(false);
            return;
        }
        const bool instanceReady = AppModel::instance()->makeInstanceForAccount(QVariant(), "");
        setBusy(false);
        refresh();
        if (!instanceReady) {
            const QString reason = result.success ? QStringLiteral("RELOAD_FAILED") : failReason(result);
            emit migrateFinished(result.success, keep, wallets, keys, reason, result.message);
            releasePrompt(false);
            return;
        }
        if (result.invalidPassphrase) {
            emit passphraseInvalid(keep);
            return;
        }
        if (result.success && m_canMigrate) {
            emit migrateFinished(false, keep, wallets, keys, QStringLiteral("GENERIC"), QStringLiteral("Nothing was migrated."));
            releasePrompt(false);
            return;
        }
        emit migrateFinished(result.success, keep, wallets, keys, failReason(result), result.message);
        releasePrompt(result.success);
    });
    watcher->setFuture(QtConcurrent::run([storage, account, keep, encrypted, guestPass, decryptChains]() {
        return runMigration(storage, account, keep, encrypted, guestPass, decryptChains);
    }));
}
