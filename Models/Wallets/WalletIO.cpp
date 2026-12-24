#include "WalletIO.h"
#include "ViewsEnums.h"
#include "Bip138File.h"
#include "bridgeifaces.h"
#include "localization/STR_CPP.h"
#include "QThreadForwarder.h"


WalletIO::WalletIO(const nunchuk::Wallet &w) :
    BaseWallet{w}
{}

bool WalletIO::requestExportWalletViaBSMS(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    const bool exported = bridge::nunchukExportWallet(
        walletId(), file_path, nunchuk::ExportFormat::BSMS);
    if (exported) {
        dynamic_cast<CreatingWallet *>(this)->setNeedBackup(false);
    } else {
        AppModel::instance()->showToast(
            nunchuk::NunchukException::INVALID_PARAMETER,
            "Unable to write the wallet backup file.",
            EWARNING::WarningType::EXCEPTION_MSG);
    }
    return exported;
}

bool WalletIO::requestExportWalletViaBIP138(const QString &file)
{
    QWarningMessage msg;
    const QString backup = bridge::ExportBip138Wallet(walletId(), msg);
    if (msg.type() != (int)EWARNING::WarningType::NONE_MSG) {
        AppModel::instance()->showToast(msg.code(), msg.what(), (EWARNING::WarningType)msg.type());
        return false;
    }
    if (!Bip138File::write(qUtils::QGetFilePath(file), backup)) {
        AppModel::instance()->showToast(nunchuk::NunchukException::INVALID_PARAMETER,
                                        STR_CPP_142,
                                        EWARNING::WarningType::EXCEPTION_MSG);
        return false;
    }
    dynamic_cast<CreatingWallet *>(this)->setNeedBackup(false);
    return true;
}

void WalletIO::requestExportWalletViaQRBCUR2Legacy()
{
    QWarningMessage msgwarning;
    QStringList qrtags = bridge::nunchukExportKeystoneWallet(walletId(), msgwarning);
    if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type() && !qrtags.isEmpty()){
        AppModel::instance()->setQrExported(qrtags);
        dynamic_cast<CreatingWallet *>(this)->setNeedRegistered(false);
    }
    else{
        AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
    }
}

void WalletIO::requestExportWalletViaQRBCUR2()
{
    QWarningMessage msgwarning;
    QStringList qrtags = bridge::nunchukExportBCR2020010Wallet(walletId(), msgwarning);
    if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type() && !qrtags.isEmpty()){
        AppModel::instance()->setQrExported(qrtags);
        dynamic_cast<CreatingWallet *>(this)->setNeedRegistered(false);
    }
    else{
        AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
    }
}

void WalletIO::requestExportWalletViaQRBBQRColdcard() {
    QWarningMessage msgwarning;
    QStringList qrtags = qUtils::ExportBBQRWallet(nunchukWallet(), msgwarning);
    if((int)EWARNING::WarningType::NONE_MSG == msgwarning.type() && !qrtags.isEmpty()){
        AppModel::instance()->setQrExported(qrtags);
        dynamic_cast<CreatingWallet *>(this)->setNeedRegistered(false);
    }
    else{
        AppModel::instance()->showToast(msgwarning.code(), msgwarning.what(), (EWARNING::WarningType)msgwarning.type() );
    }
}

void WalletIO::requestExportWalletBBRQDescriptor()
{
    nunchuk::WalletType type = nunchukWallet().get_wallet_type();
    QString descriptor = QString::fromStdString(nunchukWallet().get_descriptor(nunchuk::WalletType::MINISCRIPT == type ? nunchuk::DescriptorPath::EXTERNAL_INTERNAL : nunchuk::DescriptorPath::EXTERNAL_ALL));
    QStringList qrtags;
    if(!descriptor.isEmpty()){
        qrtags.append(descriptor);
        AppModel::instance()->setQrExported(qrtags);
    }
    else{
        AppModel::instance()->showToast(0, "Unable to retrieve descriptor. Please check your wallet.", EWARNING::WarningType::ERROR_MSG );
    }
}

void WalletIO::requestExportWalletViaDB(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    bridge::nunchukExportWallet(walletId(), file_path, nunchuk::ExportFormat::DB);
}

void WalletIO::requestExportWalletViaDESCRIPTOR(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    bridge::nunchukExportWallet(walletId(), file_path, nunchuk::ExportFormat::DESCRIPTOR);
}

bool WalletIO::requestExportWalletViaCOLDCARD(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    nunchuk::WalletType type = nunchukWallet().get_wallet_type();
    // nunchuk::ExportFormat format = nunchuk::WalletType::MINISCRIPT == type ? nunchuk::ExportFormat::DESCRIPTOR_EXTERNAL_INTERNAL : nunchuk::ExportFormat::COLDCARD;

    // 6.Dec.25: Always export descriptor external/internal for Coldcard as per new spec
    nunchuk::ExportFormat format = nunchuk::ExportFormat::DESCRIPTOR_EXTERNAL_INTERNAL;
    bool ret = bridge::nunchukExportWallet(walletId(), file_path, format);
    if (ret) {
        dynamic_cast<CreatingWallet *>(this)->setNeedRegistered(false);
    }
    return ret;
}

void WalletIO::requestExportTransactionViaCSV(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    bridge::nunchukExportTransactionHistory(walletId(), file_path, nunchuk::ExportFormat::CSV);
}

void WalletIO::requestExportTransactionViaPDF(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    bridge::nunchukExportTransactionHistory(walletId(), file_path, nunchuk::ExportFormat::CSV);
}

void WalletIO::requestExportUtxoCSV(const QString &file)
{
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    bridge::nunchukExportUnspentOutputs(walletId(), file_path, nunchuk::ExportFormat::CSV);
}

void WalletIO::requestViaDescriptor(const QString &file) {
    DBG_INFO << walletId();
    QString file_path = qUtils::QGetFilePath(file);
    nunchuk::WalletType type = nunchukWallet().get_wallet_type();
    auto descriptor = nunchukWallet().get_descriptor(nunchuk::WalletType::MINISCRIPT == type ? nunchuk::DescriptorPath::EXTERNAL_INTERNAL : nunchuk::DescriptorPath::EXTERNAL_ALL);
    if (descriptor.empty()) {
        DBG_ERROR << "Descriptor is empty for wallet" << walletId();
        return;
    }
    qUtils::ExportDataViaFile(file_path, QString::fromStdString(descriptor));
}

bool WalletIO::hasHardwareOrAirgap()
{
    set<nunchuk::SignerType> hardware_signers = {
        nunchuk::SignerType::HARDWARE,
        nunchuk::SignerType::AIRGAP,
        nunchuk::SignerType::NFC,
        nunchuk::SignerType::COLDCARD_NFC,
        nunchuk::SignerType::PORTAL_NFC,
    };

    auto signers = singleSignersAssigned()->fullList();
    for (const auto &signer : signers) {
        auto signerType = static_cast<nunchuk::SignerType>(signer->signerType());
        if (hardware_signers.find(signerType) != hardware_signers.end()) {
            return true;
        }
    }
    return false;
}

bool WalletIO::hasNativeSegwitDerivationPath()
{
    auto signers = singleSignersAssigned()->fullList();
    for (const auto &signer : signers) {
        if (signer->derivationPath().startsWith("m/84h/0h/0h")) {
            return true;
        }
    }
    return false;
}
