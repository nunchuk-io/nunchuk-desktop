/**************************************************************************
 * This file is part of the Nunchuk software (https://nunchuk.io/)        *
 * Copyright (C) 2020-2022 Enigmo								          *
 * Copyright (C) 2022 Nunchuk								              *
 *                                                                        *
 * This program is free software; you can redistribute it and/or          *
 * modify it under the terms of the GNU General Public License            *
 * as published by the Free Software Foundation; either version 3         *
 * of the License, or (at your option) any later version.                 *
 *                                                                        *
 * This program is distributed in the hope that it will be useful,        *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of         *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the          *
 * GNU General Public License for more details.                           *
 *                                                                        *
 * You should have received a copy of the GNU General Public License      *
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.  *
 *                                                                        *
 **************************************************************************/
#include "nunchuckiface.h"
#include "nunchucklistener.h"
#include "QOutlog.h"
#include "utils/enumconverter.hpp"
#include <mutex>

// BUGFIX: libnunchuk's HWIService (contrib/libnunchuk, not modifiable here) keeps a single
// in-flight child-process handle shared by every device call on the same nunchuk instance. Two
// overlapping scans (e.g. two "Refresh devices" triggers hitting GetDevices() around the same
// time) can clobber/race each other's wait() on that handle, surfacing as
// "[-4099] Wait error: No child processes". Serialize scans at this layer instead so at most one
// GetDevices() call reaches libnunchuk at a time.
static std::mutex s_getDevicesMutex;
static std::mutex s_updateSettingsMutex;

nunchukiface::nunchukiface(): nunchukMode_(LOCAL_MODE){}

nunchukiface::~nunchukiface(){
    stopOneInstance();
}

void nunchukiface::registerCallback()
{
//    AddBalanceListener(balance_listener);
    AddBalancesListener(balances_listener);
    AddDeviceListener(devices_listener);
    AddTransactionListener(transaction_listener);
    AddBlockListener(block_listener);
    AddBlockchainConnectionListener(blockchain_connection_listener);
    AddGroupUpdateListener(GroupUpdateListener);
    AddGroupMessageListener(GroupMessageListener);
    AddGroupDeleteListener(GroupDeleteListener);
    AddGroupOnlineListener(GroupOnlineListener);
    AddReplaceRequestListener(ReplaceRequestListener);
    AddGroupWalletDashboardListener(GroupWalletDashboardListener);
    AddInvalidTransactionListener(InvalidTransactionListener);
}

nunchukiface *nunchukiface::instance() {
    static nunchukiface mInstance;
    return &mInstance;
}

void nunchukiface::setNunchukMode(int mode)
{
    nunchukMode_ = mode;
}

int nunchukiface::nunchukMode() const
{
    return nunchukMode_;
}

std::uint64_t nunchukiface::instanceToken() const
{
    const int mode = nunchukMode();
    if (mode < LOCAL_MODE || mode > ONLINE_MODE) {
        return 0;
    }
    return instance_generation_[mode].load() * 2 + mode;
}

void nunchukiface::invalidateInstanceToken(int mode)
{
    ++instance_generation_[mode];
}

void nunchukiface::makeNunchukInstance(const nunchuk::AppSettings& appsettings,
                                       const std::string& passphrase,
                                       QWarningMessage& msg)
{
    invalidateInstanceToken(LOCAL_MODE);
    nunchuk_instance_[LOCAL_MODE].reset();
    nunchuk_instance_[LOCAL_MODE] = NULL;
    try {
        nunchuk_instance_[LOCAL_MODE] = nunchuk::MakeNunchuk(appsettings, passphrase);
        invalidateInstanceToken(LOCAL_MODE);
        if(nunchuk_instance_[LOCAL_MODE]){
            this->registerCallback();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        nunchuk_instance_[LOCAL_MODE] = NULL;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION " << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        nunchuk_instance_[LOCAL_MODE] = NULL;
    }
}

void nunchukiface::makeNunchukInstanceForAccount(const nunchuk::AppSettings &appsettings,
                                                 const std::string &passphrase,
                                                 const std::string &account,
                                                 QWarningMessage &msg)
{
    QFunctionTime f(__PRETTY_FUNCTION__);
    invalidateInstanceToken(ONLINE_MODE);
    nunchuk_instance_[ONLINE_MODE].reset();
    nunchuk_instance_[ONLINE_MODE] = NULL;
    try {
        nunchuk_instance_[ONLINE_MODE] = nunchuk::MakeNunchukForAccount(appsettings, passphrase, account);
        invalidateInstanceToken(ONLINE_MODE);
        if(nunchuk_instance_[ONLINE_MODE]){
            this->registerCallback();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        nunchuk_instance_[ONLINE_MODE] = NULL;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION " << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        nunchuk_instance_[ONLINE_MODE] = NULL;
    }
}

const std::unique_ptr<nunchuk::Nunchuk>& nunchukiface::nunchukinstance() const
{
    return nunchuk_instance_[nunchukMode()];
}

bool nunchukiface::SetPassphrase(const std::string &passphrase, QWarningMessage& msg){
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SetPassphrase(passphrase);
            ret = true;
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

nunchuk::Wallet nunchukiface::CreateWallet(const std::string &name,
                                           int m,
                                           int n,
                                           const std::vector<nunchuk::SingleSigner> &signers,
                                           nunchuk::AddressType address_type,
                                           bool is_escrow,
                                           const std::string &desc,
                                           QWarningMessage& msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateWallet(name, m, n, signers, address_type, is_escrow, desc);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::CreateWallet(const nunchuk::Wallet &wallet, bool allow_used_signer, const std::string &decoy_pin, QWarningMessage &msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateWallet(wallet, allow_used_signer, decoy_pin);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::CreateWallet(const std::string &name,
                                           int m,
                                           int n,
                                           const std::vector<nunchuk::SingleSigner> &signers,
                                           nunchuk::AddressType address_type,
                                           nunchuk::WalletType wallet_type,
                                           const std::string &description,
                                           bool allow_used_signer,
                                           const std::string &decoy_pin,
                                           nunchuk::WalletTemplate wallet_template,
                                           QWarningMessage &msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateWallet(name, m, n, signers, address_type, wallet_type, description, allow_used_signer, decoy_pin, wallet_template);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::DraftWallet(const std::string &name,
                                      int m,
                                      int n,
                                      const std::vector<nunchuk::SingleSigner> &signers,
                                      nunchuk::AddressType address_type,
                                      bool is_escrow,
                                      const std::string &desc,
                                      QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DraftWallet(name, m, n, signers, address_type, is_escrow, desc);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        ret = "";
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        ret = "";
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::Wallet> nunchukiface::GetWallets(QWarningMessage& msg){

    std::vector<nunchuk::Wallet> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetWallets();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::GetWallet(const std::string &wallet_id, QWarningMessage& msg){
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::HasWallet(const std::string &wallet_id, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->HasWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::DeleteWallet(const std::string &wallet_id, QWarningMessage &msg){
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DeleteWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::UpdateWallet(const nunchuk::Wallet &wallet, QWarningMessage &msg){
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateWallet(wallet);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::ExportWallet(const std::string &wallet_id, const std::string &file_path, nunchuk::ExportFormat format, QWarningMessage &msg){
    DBG_INFO << wallet_id << file_path << (int)format;
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportWallet(wallet_id, file_path, format);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

std::string nunchukiface::ExportBip138Wallet(const std::string &wallet_id, QWarningMessage &msg){
    std::string ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportBip138Wallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::RecoverBip138Wallet(const std::string &backup,
                                                  const std::string &name,
                                                  std::function<bool(int, int)> progress,
                                                  QWarningMessage &msg){
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->RecoverBip138Wallet(backup, name, {}, std::move(progress));
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::ImportWalletDb(const std::string &file_path, QWarningMessage& msg){
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportWalletDb(file_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::ImportWalletDescriptor(const std::string& file_path,
                                                     const std::string& name,
                                                     const std::string& description,
                                                     QWarningMessage& msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportWalletDescriptor(file_path, name, description);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::Device> nunchukiface::GetDevices(QWarningMessage& msg){
    std::vector<nunchuk::Device> ret;
    std::lock_guard<std::mutex> lock(s_getDevicesMutex);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetDevices();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::CreateMasterSigner(const std::string &name, const nunchuk::Device &device, QWarningMessage& msg){
    nunchuk::MasterSigner ret("", nunchuk::Device(""), 0);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateMasterSigner(name, device, create_master_signer_listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetSignerFromMasterSigner(const std::string &mastersigner_id,
                                                              const nunchuk::WalletType &wallet_type,
                                                              const nunchuk::AddressType &address_type,
                                                              const int index,
                                                              QWarningMessage& msg)
{
    nunchuk::SingleSigner ret("","","","", {},"",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSignerFromMasterSigner(mastersigner_id, wallet_type, address_type, index);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetSignerFromMasterSigner(const std::string &mastersigner_id,
                                                              const std::string &derivation_path,
                                                              QWarningMessage& msg)
{
    nunchuk::SingleSigner ret("","","","",{},"",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSignerFromMasterSigner(mastersigner_id, derivation_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::CreateSigner(const std::string &name,
                                                 const std::string &xpub,
                                                 const std::string &public_key,
                                                 const std::string &derivation_path,
                                                 const std::string &master_fingerprint,
                                                 const nunchuk::SignerType &type,
                                                 std::vector<nunchuk::SignerTag> tags,
                                                 const bool replace,
                                                 QWarningMessage& msg)
{
    nunchuk::SingleSigner ret("","","","",{}, "",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateSigner(name,
                                                                 xpub,
                                                                 public_key,
                                                                 derivation_path,
                                                                 master_fingerprint,
                                                                 type,
                                                                 tags,
                                                                 replace);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

int nunchukiface::GetLastUsedSignerIndex(const std::string &xfp,
                                         const nunchuk::WalletType &wallet_type,
                                         const nunchuk::AddressType &address_type,
                                         QWarningMessage &msg)
{
    int ret = -1;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetLastUsedSignerIndex(xfp, wallet_type, address_type);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = -1;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = -1;
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetUnusedSignerFromMasterSigner(const std::string &mastersigner_id,
                                                                    const nunchuk::WalletType &wallet_type,
                                                                    const nunchuk::AddressType &address_type,
                                                                    QWarningMessage& msg)
{
    nunchuk::SingleSigner ret("","","","", {},"",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetUnusedSignerFromMasterSigner(mastersigner_id, wallet_type, address_type);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::SingleSigner> nunchukiface::GetSignersFromMasterSigner(const std::string &mastersigner_id, QWarningMessage& msg)
{
    std::vector<nunchuk::SingleSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSignersFromMasterSigner(mastersigner_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::HasSigner(const nunchuk::SingleSigner &signer,QWarningMessage& msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            if (!signer.get_master_fingerprint().empty()) {
                ret = nunchuk_instance_[nunchukMode()]->HasSigner(signer);
            }
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

void nunchukiface::AddTapsigner(const std::string &card_ident, const std::string &xfp, const std::string &name, const std::string &version, int birth_height, bool is_testnet, bool replace, QWarningMessage& msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddTapsigner(card_ident,xfp,name,version,birth_height,is_testnet, replace);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

int nunchukiface::GetNumberOfSignersFromMasterSigner(const std::string &mastersigner_id, QWarningMessage &msg)
{
    int ret = -1;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetNumberOfSignersFromMasterSigner(mastersigner_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = -1;
    }
    return ret;
}

std::vector<nunchuk::MasterSigner> nunchukiface::GetMasterSigners(QWarningMessage& msg)
{
    std::vector<nunchuk::MasterSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            std::vector<nunchuk::MasterSigner> signers = nunchuk_instance_[nunchukMode()]->GetMasterSigners();
            for (nunchuk::MasterSigner signer : signers) {
                if(signer.is_visible()){
                    ret.push_back(signer);
                }
                else{
                    DBG_INFO << "FIXME" << signer.get_name() << signer.is_visible();
                }
            }
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::GetMasterSigner(const std::string &mastersigner_id, QWarningMessage& msg)
{
    nunchuk::MasterSigner ret("", nunchuk::Device(""), 0);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetMasterSigner(mastersigner_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::GetMasterSignerFingerprint(const std::string &fingerprint, QWarningMessage &msg)
{
    nunchuk::MasterSigner ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            std::vector<nunchuk::MasterSigner> signers = nunchuk_instance_[nunchukMode()]->GetMasterSigners();
            auto it = std::find_if(signers.begin(), signers.end(), [fingerprint](const nunchuk::MasterSigner &s) {
                return s.get_device().get_master_fingerprint() == fingerprint || s.get_id() == fingerprint;
            });
            if (it != signers.end()) {
                ret = *it;
            } else {
                msg.setWarningMessage(-1, "Not found key", EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::DeleteMasterSigner(const std::string &mastersigner_id, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DeleteMasterSigner(mastersigner_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::DeleteRemoteSigner(const std::string &master_fingerprint, const std::string &derivation_path, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DeleteRemoteSigner(master_fingerprint, derivation_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::UpdateRemoteSigner(const nunchuk::SingleSigner &remotesigner, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateRemoteSigner(remotesigner);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::UpdateMasterSigner(const nunchuk::MasterSigner &mastersigner, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateMasterSigner(mastersigner);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

std::vector<nunchuk::SingleSigner> nunchukiface::GetRemoteSigners(QWarningMessage &msg)
{
    std::vector<nunchuk::SingleSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            std::vector<nunchuk::SingleSigner> signers = nunchuk_instance_[nunchukMode()]->GetRemoteSigners();
            for (nunchuk::SingleSigner signer : signers) {
                if(signer.is_visible()){
                    ret.push_back(signer);
                }
                else{
                    DBG_INFO << "FIXME" << signer.get_name() << signer.is_visible();
                }
            }
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetRemoteSigner(const std::string &master_fingerprint, QWarningMessage &msg)
{
    nunchuk::SingleSigner ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            std::vector<nunchuk::SingleSigner> signers = nunchuk_instance_[nunchukMode()]->GetRemoteSigners();
            auto it = std::find_if(signers.begin(), signers.end(), [master_fingerprint](const nunchuk::SingleSigner &s) {
                return s.get_master_fingerprint() == master_fingerprint;
            });
            if (it != signers.end()) {
                ret = *it;
            } else {
                msg.setWarningMessage(-1, "Not found key", EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetHealthCheckPath()
{
    std::string ret = "N/A";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetHealthCheckPath();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        ret = "N/A";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        ret = "N/A";
    }
    return ret;
}

nunchuk::HealthStatus nunchukiface::HealthCheckMasterSigner(const std::string &fingerprint,
                                                            std::string &message,
                                                            std::string &signature,
                                                            std::string &path,
                                                            QWarningMessage &msg)
{
    nunchuk::HealthStatus ret = nunchuk::HealthStatus::FINGERPRINT_NOT_MATCHED;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->HealthCheckMasterSigner(fingerprint, message, signature, path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = nunchuk::HealthStatus::FINGERPRINT_NOT_MATCHED;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = nunchuk::HealthStatus::FINGERPRINT_NOT_MATCHED;
    }
    return ret;
}

nunchuk::HealthStatus nunchukiface::HealthCheckSingleSigner(const nunchuk::SingleSigner &signer,
                                                            const std::string &message,
                                                            const std::string &signature, QWarningMessage &msg)
{
    nunchuk::HealthStatus ret = nunchuk::HealthStatus::SIGNATURE_INVALID;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->HealthCheckSingleSigner(signer, message, signature);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = nunchuk::HealthStatus::FINGERPRINT_NOT_MATCHED;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTIONS";
        ret = nunchuk::HealthStatus::FINGERPRINT_NOT_MATCHED;
    }
    return ret;
}

std::vector<nunchuk::Transaction> nunchukiface::GetTransactionHistory(const std::string &wallet_id,
                                                                      int count,
                                                                      int skip,
                                                                      QWarningMessage& msg)
{
    std::vector<nunchuk::Transaction> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetTransactionHistory(wallet_id, count, skip);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::AppSettings nunchukiface::GetAppSettings(QWarningMessage& msg)
{
    nunchuk::AppSettings ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetAppSettings();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::AppSettings nunchukiface::UpdateAppSettings(nunchuk::AppSettings &appSettings, QWarningMessage& msg)
{
    std::lock_guard<std::mutex> lock(s_updateSettingsMutex);
    return applyAppSettings(appSettings, msg);
}

nunchuk::AppSettings nunchukiface::applyAppSettings(const nunchuk::AppSettings &appSettings, QWarningMessage& msg)
{
    nunchuk::AppSettings ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateAppSettings(appSettings);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::future_error &e) {
        DBG_INFO << "THROW EXCEPTION, COULD NOT UPDATE SETTING" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::UpdateHwiPath(const std::string &hwiPath, std::uint64_t token, QWarningMessage& msg)
{
    std::lock_guard<std::mutex> devicesLock(s_getDevicesMutex);
    std::lock_guard<std::mutex> settingsLock(s_updateSettingsMutex);
    if (token != instanceToken() || !hasInstance(nunchukMode())) {
        return;
    }
    nunchuk::AppSettings settings = GetAppSettings(msg);
    if ((int)EWARNING::WarningType::NONE_MSG != msg.type()) {
        return;
    }
    settings.set_hwi_path(hwiPath);
    applyAppSettings(settings, msg);
}

std::vector<std::string> nunchukiface::GetAddresses(const std::string &wallet_id, bool used, bool internal, QWarningMessage& msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetAddresses(wallet_id, used, internal);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::NewAddress(const std::string &wallet_id, bool internal, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->NewAddress(wallet_id, internal);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    return ret;
}

std::vector<nunchuk::UnspentOutput> nunchukiface::GetUnspentOutputs(const std::string &wallet_id, QWarningMessage& msg)
{
    std::vector<nunchuk::UnspentOutput> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetUnspentOutputs(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::map<std::string, std::pair<std::vector<nunchuk::UnspentOutput>, bool>> nunchukiface::GetReusedAddresses(const std::string &wallet_id, bool include_empty, QWarningMessage& msg)
{
    std::map<std::string, std::pair<std::vector<nunchuk::UnspentOutput>, bool>> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetReusedAddresses(wallet_id, include_empty);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::pair<nunchuk::SigningPath, nunchuk::Amount>> nunchukiface::EstimateConsolidateFeeForSigningPaths(const std::string &wallet_id, nunchuk::Amount fee_rate, bool seperate_address, QWarningMessage& msg)
{
    std::vector<std::pair<nunchuk::SigningPath, nunchuk::Amount>> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->EstimateConsolidateFeeForSigningPaths(wallet_id, fee_rate, seperate_address);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::Transaction> nunchukiface::DraftConsolidateTransactions(const std::string &wallet_id, nunchuk::Amount fee_rate, bool seperate_address, bool use_script_path, const nunchuk::SigningPath& signing_path, QWarningMessage& msg)
{
    std::vector<nunchuk::Transaction> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DraftConsolidateTransactions(wallet_id, fee_rate, seperate_address, use_script_path, signing_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::Transaction> nunchukiface::CreateConsolidateTransactions(const std::string &wallet_id, nunchuk::Amount fee_rate, bool seperate_address, bool use_script_path, const nunchuk::SigningPath& signing_path, QWarningMessage& msg)
{
    std::vector<nunchuk::Transaction> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateConsolidateTransactions(wallet_id, fee_rate, seperate_address, use_script_path, signing_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::CreateTransaction(const std::string& wallet_id,
                                                     const std::map<std::string, nunchuk::Amount> outputs,
                                                     const std::string& memo,
                                                     const std::vector<nunchuk::UnspentOutput> inputs,
                                                     nunchuk::Amount fee_rate,
                                                     bool subtract_fee_from_amount,
                                                     const std::string& replace_txid,
                                                     bool anti_fee_sniping,
                                                     bool use_script_path,
                                                     const nunchuk::SigningPath& signing_path,
                                                     QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateTransaction(wallet_id, outputs, memo, inputs, fee_rate, subtract_fee_from_amount, replace_txid, anti_fee_sniping, use_script_path, signing_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::DraftTransaction(const std::string &wallet_id,
                                                    const std::map<std::string, nunchuk::Amount> outputs,
                                                    const std::vector<nunchuk::UnspentOutput> inputs,
                                                    nunchuk::Amount fee_rate,
                                                    const bool subtract_fee_from_amount,
                                                    const std::string &replace_txid,
                                                    bool use_script_path,
                                                    const nunchuk::SigningPath& signing_path,
                                                    QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DraftTransaction(wallet_id,
                                                                     outputs,
                                                                     inputs,
                                                                     fee_rate,
                                                                     subtract_fee_from_amount,
                                                                     replace_txid,
                                                                     use_script_path,
                                                                     signing_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::ReplaceTransaction(const std::string& wallet_id,
                                                      const std::string &tx_id,
                                                      nunchuk::Amount new_fee_rate,
                                                      bool anti_fee_sniping,
                                                      bool use_script_path,
                                                      QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ReplaceTransaction(wallet_id, tx_id, new_fee_rate, use_script_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::UpdateTransactionMemo(const std::string &wallet_id,
                                         const std::string &tx_id,
                                         const std::string &new_memo,
                                         QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateTransactionMemo(wallet_id, tx_id, new_memo);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::ExportTransaction(const std::string &wallet_id,
                                     const std::string &tx_id,
                                     const std::string &file_path,
                                     QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportTransaction(wallet_id, tx_id, file_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

nunchuk::Transaction nunchukiface::ImportTransaction(const std::string &wallet_id,
                                                     const std::string &file_path,
                                                     QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportTransaction(wallet_id, file_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::UpdateTransaction(const std::string &wallet_id, const std::string &tx_id, const std::string &new_txid, const std::string &raw_tx, const std::string &reject_msg, QWarningMessage &msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateTransaction(wallet_id, tx_id, new_txid, raw_tx, reject_msg);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::ImportPsbt(const std::string &wallet_id, const std::string &psbt, QWarningMessage &msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportPsbt(wallet_id, psbt);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::ReplaceTransactionId(const std::string &wallet_id, const std::string &transaction_id, const std::string &replace_txid, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ReplaceTransactionId(wallet_id, transaction_id, replace_txid);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::SignTransaction(const std::string &wallet_id,
                                                   const std::string &tx_id,
                                                   const nunchuk::Device &device,
                                                   QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SignTransaction(wallet_id, tx_id, device);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::SignTransaction(const nunchuk::Wallet &wallet, const nunchuk::Transaction &tx, const nunchuk::Device &device, QWarningMessage &msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SignTransaction(wallet, tx, device);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::BroadcastTransaction(const std::string &wallet_id,
                                                        const std::string &tx_id,
                                                        QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->BroadcastTransaction(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::GetTransaction(const std::string &wallet_id,
                                                  const std::string &tx_id,
                                                  QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetTransaction(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::TapsignerStatus nunchukiface::GetTapsignerStatusFromMasterSigner(const std::string &master_signer_id, QWarningMessage &msg)
{
    nunchuk::TapsignerStatus ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetTapsignerStatusFromMasterSigner(master_signer_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::DeleteTransaction(const std::string &wallet_id,
                                     const std::string &tx_id,
                                     QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DeleteTransaction(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

void nunchukiface::CacheMasterSignerXPub(const std::string &mastersigner_id, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            DBG_INFO << "CacheMasterSignerXPub for " << mastersigner_id;
            nunchuk_instance_[nunchukMode()]->CacheMasterSignerXPub(mastersigner_id, cache_master_signer_XPub);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::RecoveryMode(bool value, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->RecoveryMode(value);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

int nunchukiface::GetChainTip(QWarningMessage &msg)
{
    int ret = 0;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetChainTip();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = 0;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = 0;
    }
    return ret;
}

bool nunchukiface::ExportHealthCheckMessage(const std::string &message, const std::string &file_path, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportHealthCheckMessage(message, file_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

std::string nunchukiface::ImportHealthCheckSignature(const std::string &file_path, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportHealthCheckSignature(file_path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    return ret;
}

nunchuk::Amount nunchukiface::EstimateFee(int conf_target, QWarningMessage &msg)
{
    nunchuk::Amount ret = 0;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->EstimateFee(conf_target);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = 0;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = 0;
    }
    return ret;
}

bool nunchukiface::ExportUnspentOutputs(const std::string &wallet_id, const std::string &file_path, nunchuk::ExportFormat format, QWarningMessage& msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportUnspentOutputs(wallet_id, file_path, format);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::ExportTransactionHistory(const std::string &wallet_id, const std::string &file_path, nunchuk::ExportFormat format, QWarningMessage& msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportTransactionHistory(wallet_id, file_path, format);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

void nunchukiface::DisplayAddressOnDevice(const std::string &wallet_id, const std::string &address, const std::string &device_fingerprint, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->DisplayAddressOnDevice(wallet_id, address/*, device_fingerprint*/);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

nunchuk::Amount nunchukiface::GetAddressBalance(const std::string &wallet_id, const std::string &address, QWarningMessage &msg)
{
    nunchuk::Amount ret = 0;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetAddressBalance(wallet_id, address);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = 0;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = 0;
    }
    return ret;
}

std::string nunchukiface::GetSelectedWallet(QWarningMessage& msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSelectedWallet();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    return ret;
}

std::string nunchukiface::GetWalletExportData(const nunchuk::Wallet &wallet, nunchuk::ExportFormat format, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetWalletExportData(wallet, format);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    return ret;
}

void nunchukiface::PromtPinOnDevice(const nunchuk::Device &device, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->PromtPinOnDevice(device);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::SendPinToDevice(const nunchuk::Device &device, const std::string &pin, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SendPinToDevice(device, pin);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::SendPassphraseToDevice(const nunchuk::Device &device, const std::string &passphrase, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SendPassphraseToDevice(device, passphrase);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::VerifySingleSigner(const nunchuk::Device& device, const nunchuk::SingleSigner& signer, QWarningMessage& msg) {
    try {
        if (nunchuk_instance_[nunchukMode()]) {
            nunchuk_instance_[nunchukMode()]->VerifySingleSigner(device, signer);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

bool nunchukiface::SetSelectedWallet(const std::string &wallet_id, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SetSelectedWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::CreateCoboSigner(const std::string &name, const std::string &json_info, QWarningMessage &msg)
{
    nunchuk::SingleSigner ret("","","","",{}, "",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateCoboSigner(name, json_info);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportCoboTransaction(const std::string &wallet_id, const std::string &tx_id, QWarningMessage &msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportCoboTransaction(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::ImportCoboTransaction(const std::string &wallet_id, const std::vector<std::string> &qr_data, QWarningMessage &msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportCoboTransaction(wallet_id, qr_data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportCoboWallet(const std::string &wallet_id, QWarningMessage &msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportCoboWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::ImportCoboWallet(const std::vector<std::string> &qr_data, const std::string &description, QWarningMessage &msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportCoboWallet(qr_data, description);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::ImportWalletConfigFile(const std::string &file_path, const std::string &description, QWarningMessage &msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportWalletConfigFile(file_path, description);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::CreateSoftwareSigner(const std::string &name,
                                                         const std::string &mnemonic,
                                                         const std::string &passphrase,
                                                         bool isPrimaryKey,
                                                         bool replace,
                                                         QWarningMessage& msg)
{
    nunchuk::MasterSigner ret("", nunchuk::Device(""), 0);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateSoftwareSigner(name, mnemonic, passphrase, create_software_signer_listener,isPrimaryKey, replace);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::CreateSoftwareSignerFromMasterXprv(const std::string &name,
                                                                       const std::string &master_xprv,
                                                                       bool is_primary,
                                                                       bool replace,
                                                                       QWarningMessage &msg)
{
    nunchuk::MasterSigner ret("", nunchuk::Device(""), 0);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateSoftwareSignerFromMasterXprv(name, master_xprv, create_software_signer_listener, is_primary, replace);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::DeletePrimaryKey()
{
    if(nunchuk_instance_[nunchukMode()]){
        return nunchuk_instance_[nunchukMode()]->DeletePrimaryKey();
    }
    return false;
}

std::string nunchukiface::SignLoginMessage(const std::string& mastersigner_id, const std::string& message, QWarningMessage& msg)
{
    std::string signature;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            signature = nunchuk_instance_[nunchukMode()]->SignLoginMessage(mastersigner_id, message);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return signature;
}

void nunchukiface::SendSignerPassphrase(const std::string &mastersigner_id, const std::string &passphrase, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SendSignerPassphrase(mastersigner_id, passphrase);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::ClearSignerPassphrase(const std::string &mastersigner_id, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->ClearSignerPassphrase(mastersigner_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::RescanBlockchain(int start_height, int stop_height, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->RescanBlockchain(start_height, stop_height);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::AddBalanceListener(std::function<void (std::string, nunchuk::Amount)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddBalanceListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddBalancesListener(std::function<void (std::string, nunchuk::Amount, nunchuk::Amount)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddBalancesListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddTransactionListener( std::function<void(std::string, nunchuk::TransactionStatus, std::string)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddTransactionListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddDeviceListener(std::function<void (std::string, bool)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddDeviceListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddBlockListener(std::function<void (int, std::string)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddBlockListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddBlockchainConnectionListener(std::function<void(nunchuk::ConnectionStatus, int)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddBlockchainConnectionListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddGroupUpdateListener(std::function<void (const nunchuk::GroupSandbox &)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddGroupUpdateListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddGroupMessageListener(std::function<void (const nunchuk::GroupMessage &)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddGroupMessageListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddGroupOnlineListener(std::function<void (const std::string &, int)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddGroupOnlineListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddGroupDeleteListener(std::function<void (const std::string &)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddGroupDeleteListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddReplaceRequestListener(std::function<void (const std::string &, const std::string &)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddReplaceRequestListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddGroupWalletDashboardListener(std::function<void (const std::string &)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddGroupWalletDashboardListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

void nunchukiface::AddInvalidTransactionListener(std::function<void (std::string, std::string)> listener)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->AddInvalidTransactionListener(listener);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION";
    }
}

nunchuk::SingleSigner nunchukiface::ParseKeystoneSigner(const std::string &qr_data,
                                                        QWarningMessage& msg)
{
    nunchuk::SingleSigner ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ParseKeystoneSigner(qr_data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportKeystoneWallet(const std::string &wallet_id,
                                                            QWarningMessage& msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportKeystoneWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportKeystoneTransaction(const std::string &wallet_id,
                                                                 const std::string &tx_id,
                                                                 QWarningMessage& msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportKeystoneTransaction(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportBCR2020010Wallet(const std::string &wallet_id, QWarningMessage &msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportBCR2020010Wallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::ImportKeystoneTransaction(const std::string &wallet_id,
                                                             const std::vector<std::string> &qr_data,
                                                             QWarningMessage& msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportKeystoneTransaction(wallet_id, qr_data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::ImportKeystoneWallet(const std::vector<std::string> &qr_data,
                                                   const std::string &description,
                                                   QWarningMessage &msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportKeystoneWallet(qr_data, description);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::SingleSigner> nunchukiface::ParsePassportSigners(const std::vector<std::string> &qr_data,
                                                                      QWarningMessage &msg)
{
    std::vector<nunchuk::SingleSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ParsePassportSigners(qr_data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::SingleSigner> nunchukiface::ParseQRSigners(const std::vector<std::string> &qr_data, QWarningMessage &msg)
{
    std::vector<nunchuk::SingleSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ParseQRSigners(qr_data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::SingleSigner> nunchukiface::ParseJSONSigners(const std::string &json_str, nunchuk::SignerType signer_type, QWarningMessage &msg)
{
    std::vector<nunchuk::SingleSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ParseJSONSigners(json_str, signer_type);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportPassportWallet(const std::string &wallet_id,
                                                            QWarningMessage &msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportPassportWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::string> nunchukiface::ExportPassportTransaction(const std::string &wallet_id,
                                                                 const std::string &tx_id,
                                                                 QWarningMessage &msg)
{
    std::vector<std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportPassportTransaction(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Transaction nunchukiface::ImportPassportTransaction(const std::string &wallet_id,
                                                             const std::vector<std::string> &qr_data,
                                                             QWarningMessage &msg)
{
    nunchuk::Transaction ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportPassportTransaction(wallet_id, qr_data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::killHwiProcessAllInstance()
{
    // Same hazard as stopInstance() below: must not destroy/kill while GetDevices() is in flight.
    std::lock_guard<std::mutex> lock(s_getDevicesMutex);
    for (int i = 0; i < 2; ++i) {
        if (nunchuk_instance_[i]) {
            try {
                nunchuk_instance_[i]->KillHwiProcess();
            } catch (...) {
                // Shutdown is best-effort and must not throw.
            }
        }
    }
}

void nunchukiface::MigrateGuestToAccount(const std::string &storage_path,
                                         const std::string &account,
                                         bool keep,
                                         QWarningMessage &msg)
{
    try {
        nunchuk::Utils::MigrateGuestToAccount(storage_path, account, "", keep);
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::SetStoragePassphrase(const std::string &storage_path,
                                        const std::string &account,
                                        nunchuk::Chain chain,
                                        const std::string &old_passphrase,
                                        const std::string &new_passphrase,
                                        QWarningMessage &msg)
{
    try {
        nunchuk::Utils::SetPassPhrase(storage_path, account, chain, old_passphrase, new_passphrase);
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::stopOneInstance()
{
    stopInstance(nunchukMode());
}

bool nunchukiface::hasInstance(int mode) const
{
    if (mode < LOCAL_MODE || mode > ONLINE_MODE) {
        return false;
    }
    return nunchuk_instance_[mode] != nullptr;
}

void nunchukiface::stopInstance(int mode)
{
    if (mode < LOCAL_MODE || mode > ONLINE_MODE) {
        DBG_ERROR << "Invalid Nunchuk instance mode:" << mode;
        return;
    }
    // BUGFIX: take the same lock as GetDevices() before killing/resetting the instance,
    // otherwise this can destroy the HWIService (and its boost::process child) while a
    // background GetDevices() call is still waiting on it (e.g. during sign-out), crashing
    // in boost::process::child::wait().
    std::lock_guard<std::mutex> lock(s_getDevicesMutex);
    invalidateInstanceToken(mode);
    if(nunchuk_instance_[mode]){
        try {
            nunchuk_instance_[mode]->KillHwiProcess();
        } catch (...) {
            // Shutdown is best-effort and must not throw.
        }
        nunchuk_instance_[mode].reset();
        nunchuk_instance_[mode] = NULL;
    }
}

void nunchukiface::stopAllInstance()
{
    killHwiProcessAllInstance();
    // Same lock as stopInstance(): don't reset while GetDevices() may still be running.
    std::lock_guard<std::mutex> lock(s_getDevicesMutex);
    invalidateInstanceToken(LOCAL_MODE);
    invalidateInstanceToken(ONLINE_MODE);
    nunchuk_instance_[LOCAL_MODE].reset();
    nunchuk_instance_[LOCAL_MODE] = NULL;
    nunchuk_instance_[ONLINE_MODE].reset();
    nunchuk_instance_[ONLINE_MODE] = NULL;
}

bool nunchukiface::UpdateTransactionSchedule(const std::string &wallet_id, const std::string &tx_id, time_t ts, QWarningMessage& msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateTransactionSchedule(wallet_id, tx_id, ts);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::ForceRefreshWallet(const std::string &wallet_id, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->ForceRefreshWallet(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

nunchuk::MasterSigner nunchukiface::ImportTapsignerMasterSigner(const std::vector<unsigned char> &data,
                                                                const std::string &backup_key,
                                                                const std::string &name,
                                                                bool is_primary,
                                                                QWarningMessage &msg)
{
    nunchuk::MasterSigner ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportTapsignerMasterSigner(data,
                                                                          backup_key,
                                                                          name,
                                                                          ImportTapsignerMasterSignerProgress,
                                                                          is_primary);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::VerifyTapsignerBackup(const std::vector<unsigned char> &data,
                                         const std::string &backup_key,
                                         const std::string &master_signer_id,
                                         QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->VerifyTapsignerBackup(data,
                                                                    backup_key,
                                                                    master_signer_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

nunchuk::TapsignerStatus nunchukiface::BackupTapsigner(tap_protocol::Tapsigner *tapsigner,
                                                       const std::string &cvc,
                                                       const std::string &master_signer_id,
                                                       QWarningMessage &msg)
{
    nunchuk::TapsignerStatus ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->BackupTapsigner(tapsigner,
                                                                    cvc,
                                                                    master_signer_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::HealthStatus nunchukiface::HealthCheckTapsignerMasterSigner(tap_protocol::Tapsigner *tapsigner,
                                                                     const std::string &cvc,
                                                                     const std::string &master_signer_id,
                                                                     std::string &message,
                                                                     std::string &signature,
                                                                     std::string &path,
                                                                     QWarningMessage &msg)
{
    nunchuk::HealthStatus ret = nunchuk::HealthStatus::SIGNATURE_INVALID;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->HealthCheckTapsignerMasterSigner(tapsigner,
                                                                                     cvc,
                                                                                     master_signer_id,
                                                                                     message,
                                                                                     signature,
                                                                                     path);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::TapsignerStatus nunchukiface::WaitTapsigner(tap_protocol::Tapsigner *tapsigner,
                                                     std::function<bool (int)> progress,
                                                     QWarningMessage &msg)
{
    nunchuk::TapsignerStatus ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->WaitTapsigner(tapsigner,
                                                                  progress);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::CacheTapsignerMasterSignerXPub(tap_protocol::Tapsigner *tapsigner,
                                                  const std::string &cvc,
                                                  const std::string &master_signer_id,
                                                  QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->CacheTapsignerMasterSignerXPub(tapsigner,
                                                                             cvc,
                                                                             master_signer_id,
                                                                             CacheTapsignerMasterSignerXPubProgress);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::CacheDefaultTapsignerMasterSignerXPub(tap_protocol::Tapsigner *tapsigner,
                                                         const std::string &cvc,
                                                         const std::string &master_signer_id,
                                                         QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->CacheDefaultTapsignerMasterSignerXPub(tapsigner,
                                                                                    cvc,
                                                                                    master_signer_id,
                                                                                    CacheDefaultTapsignerMasterSignerXPubProgress);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

std::string nunchukiface::SignHealthCheckMessage(const nunchuk::SingleSigner &signer,
                                                 const std::string &message,
                                                 QWarningMessage& msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SignHealthCheckMessage(signer,message);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::SignHealthCheckMessage(const nunchuk::Wallet &wallet, const nunchuk::Device& device, const nunchuk::SingleSigner &signer, const std::string &message, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SignHealthCheckMessage(wallet, device, signer, message);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetDefaultSignerFromMasterSigner(const std::string &mastersigner_id, const nunchuk::WalletType &wallet_type, const nunchuk::AddressType &address_type, QWarningMessage &msg)
{
    nunchuk::SingleSigner ret("","","","", {},"",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetDefaultSignerFromMasterSigner(mastersigner_id, wallet_type, address_type);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << mastersigner_id << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetDefaultSignerFromMasterSigner(const std::string &mastersigner_id, QWarningMessage& msg)
{
    return GetDefaultSignerFromMasterSigner(mastersigner_id, nunchuk::WalletType::MULTI_SIG, nunchuk::AddressType::ANY, msg);
}

nunchuk::SingleSigner nunchukiface::GetSigner(const std::string &xfp, const nunchuk::WalletType &wallet_type, const nunchuk::AddressType &address_type, const int index, QWarningMessage &msg)
{
    nunchuk::SingleSigner ret("","","","",{}, "",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSigner(xfp, wallet_type, address_type, index);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::SingleSigner nunchukiface::GetSigner(const nunchuk::SingleSigner &signer, QWarningMessage &msg)
{
    nunchuk::SingleSigner ret("","","","", {},"",0,"");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            if (!signer.get_master_fingerprint().empty()) {
                ret = nunchuk_instance_[nunchukMode()]->GetSigner(signer);
            }
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::IsCPFP(const std::string &wallet_id, const nunchuk::Transaction &tx, nunchuk::Amount &package_fee_rate, QWarningMessage& msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->IsCPFP(wallet_id, tx, package_fee_rate);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::IsMyAddress(const std::string &wallet_id, const std::string &address, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->IsMyAddress(wallet_id, address);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::UnspentOutput> nunchukiface::GetUnspentOutputsFromTxInputs(const std::string& wallet_id,
                                                                                const std::vector<nunchuk::TxInput>& inputs,
                                                                                QWarningMessage &msg)
{
    std::vector<nunchuk::UnspentOutput> ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetUnspentOutputsFromTxInputs(wallet_id, inputs);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::SignMessage(const nunchuk::SingleSigner& signer,
                                      const std::string& message,
                                      QWarningMessage& msg)
{
    std::string ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SignMessage(signer, message);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetSignerAddress(const nunchuk::SingleSigner& signer,
                                      const nunchuk::AddressType& address_type,
                                      QWarningMessage& msg)
{
    std::string ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSignerAddress(signer, address_type);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetHotWalletMnemonic(const std::string &wallet_id, const std::string &passphrase, QWarningMessage &msg)
{
    std::string ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetHotWalletMnemonic(wallet_id, passphrase);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::CreateHotWallet(const std::string& mnemonic, const std::string& passphraser,  bool need_backup, bool replace, QWarningMessage &msg)
{
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateHotWallet(mnemonic, passphraser, need_backup, replace);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::UpdateCoinMemo(const std::string &wallet_id, const std::string &tx_id, int vout, const std::string &memo, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateCoinMemo(wallet_id, tx_id, vout, memo);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::VerifyColdcardBackup(const std::vector<unsigned char> &data, const std::string &backup_key, const std::string &xfp, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->VerifyColdcardBackup(data, backup_key, xfp);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

bool nunchukiface::LockCoin(const std::string &wallet_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->LockCoin(wallet_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::UnlockCoin(const std::string &wallet_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UnlockCoin(wallet_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::CoinTag nunchukiface::CreateCoinTag(const std::string &wallet_id, const std::string &name, const std::string &color, QWarningMessage &msg)
{
    nunchuk::CoinTag ret(-1, "", "");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateCoinTag(wallet_id, name, color);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::CoinTag> nunchukiface::GetCoinTags(const std::string &wallet_id, QWarningMessage &msg)
{
    std::vector<nunchuk::CoinTag> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoinTags(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::UpdateCoinTag(const std::string &wallet_id, const nunchuk::CoinTag &tag, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateCoinTag(wallet_id, tag);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::DeleteCoinTag(const std::string &wallet_id, int tag_id, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DeleteCoinTag(wallet_id, tag_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::AddToCoinTag(const std::string &wallet_id, int tag_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->AddToCoinTag(wallet_id, tag_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::RemoveFromCoinTag(const std::string &wallet_id, int tag_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->RemoveFromCoinTag(wallet_id, tag_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::UnspentOutput> nunchukiface::GetCoinByTag(const std::string &wallet_id, int tag_id, QWarningMessage &msg)
{
    std::vector<nunchuk::UnspentOutput> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoinByTag(wallet_id, tag_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::CoinCollection nunchukiface::CreateCoinCollection(const std::string &wallet_id, const std::string &name, QWarningMessage &msg)
{
    nunchuk::CoinCollection ret(-1, "");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateCoinCollection(wallet_id, name);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::CoinCollection> nunchukiface::GetCoinCollections(const std::string &wallet_id, QWarningMessage &msg)
{
    std::vector<nunchuk::CoinCollection> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoinCollections(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::UpdateCoinCollection(const std::string &wallet_id, const nunchuk::CoinCollection &collection, bool apply_to_existing_coins, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateCoinCollection(wallet_id, collection, apply_to_existing_coins);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::DeleteCoinCollection(const std::string &wallet_id, int collection_id, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DeleteCoinCollection(wallet_id, collection_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::AddToCoinCollection(const std::string &wallet_id, int collection_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->AddToCoinCollection(wallet_id, collection_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::RemoveFromCoinCollection(const std::string &wallet_id, int collection_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->RemoveFromCoinCollection(wallet_id, collection_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::UnspentOutput> nunchukiface::GetCoinInCollection(const std::string &wallet_id, int collection_id, QWarningMessage &msg)
{
    std::vector<nunchuk::UnspentOutput> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoinInCollection(wallet_id, collection_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::ExportCoinControlData(const std::string &wallet_id, QWarningMessage &msg)
{
    std::string ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportCoinControlData(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::ImportCoinControlData(const std::string &wallet_id, const std::string &data, bool force, QWarningMessage &msg)
{
    bool ret {false};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportCoinControlData(wallet_id, data, force);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::vector<nunchuk::UnspentOutput> > nunchukiface::GetCoinAncestry(const std::string &wallet_id, const std::string &tx_id, int vout, QWarningMessage &msg)
{
    std::vector<std::vector<nunchuk::UnspentOutput>> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoinAncestry(wallet_id, tx_id, vout);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}


void nunchukiface::ImportBIP329(const std::string &wallet_id, const std::string &data, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->ImportBIP329(wallet_id, data);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) { DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG); }
}

std::string nunchukiface::GetAddressPath(const std::string &wallet_id, const std::string &address, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetAddressPath(wallet_id, address);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) { DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG); }
    return ret;
}

int nunchukiface::GetAddressIndex(const std::string &wallet_id, const std::string &address, QWarningMessage &msg)
{
    int ret = -1;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetAddressIndex(wallet_id, address);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) { DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG); }
    return ret;
}

bool nunchukiface::MarkAddressAsUsed(const std::string &wallet_id, const std::string &address, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->MarkAddressAsUsed(wallet_id, address);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) { DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG); }
    return ret;
}

std::vector<nunchuk::UnspentOutput> nunchukiface::GetCoinsFromTxInputs(const std::string &wallet_id, const std::vector<nunchuk::TxInput> &inputs, QWarningMessage &msg)
{
    std::vector<nunchuk::UnspentOutput> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoinsFromTxInputs(wallet_id, inputs);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) { DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG); }
    return ret;
}

std::vector<nunchuk::UnspentOutput> nunchukiface::GetCoins(const std::string &wallet_id, QWarningMessage &msg)
{
    std::vector<nunchuk::UnspentOutput> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetCoins(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) { DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG); }
    return ret;
}

nunchuk::MasterSigner nunchukiface::ImportColdcardBackup(const std::vector<unsigned char> &data, const std::string &backup_key, const std::string &name, std::function<bool (int)> progress, bool is_primary, QWarningMessage &msg)
{
    nunchuk::MasterSigner ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportColdcardBackup(data, backup_key, name, progress, is_primary);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::ExportBIP329(const std::string &wallet_id, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ExportBIP329(wallet_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::ImportBackupKey(const std::vector<unsigned char>& data, const std::string& backup_key, const std::string& name, bool is_primary, QWarningMessage &msg)
{
    nunchuk::MasterSigner ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ImportBackupKey(data, backup_key, name, ImportTapsignerMasterSignerProgress, is_primary);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::EnableGroupWallet(const std::string &osName,
                                     const std::string &osVersion,
                                     const std::string &appVersion,
                                     const std::string &deviceClass,
                                     const std::string &deviceId,
                                     const std::string &accessToken,
                                     QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->EnableGroupWallet(osName,
                                                                osVersion,
                                                                appVersion,
                                                                deviceClass,
                                                                deviceId,
                                                                accessToken);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::StartConsumeGroupEvent(QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->StartConsumeGroupEvent();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::StopConsumeGroupEvent(QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->StopConsumeGroupEvent();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::SendGroupMessage(const std::string &walletId, const std::string &message, const nunchuk::SingleSigner &signer, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SendGroupMessage(walletId, message, signer);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

std::vector<nunchuk::GroupMessage> nunchukiface::GetGroupMessages(const std::string &walletId, int page, int pageSize, bool latest, QWarningMessage &msg)
{
    std::vector<nunchuk::GroupMessage> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupMessages(walletId, page, pageSize, latest);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupWalletConfig nunchukiface::GetGroupWalletConfig(const std::string &walletId, QWarningMessage &msg)
{
    nunchuk::GroupWalletConfig ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupWalletConfig(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::SetGroupWalletConfig(const std::string &walletId, const nunchuk::GroupWalletConfig &config, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SetGroupWalletConfig(walletId, config);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

std::pair<std::string, std::string> nunchukiface::ParseGroupUrl(const std::string &url, QWarningMessage &msg)
{
    DBG_INFO << url;
    std::pair<std::string, std::string> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->ParseGroupUrl(url);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupConfig nunchukiface::GetGroupConfig(QWarningMessage &msg)
{
    nunchuk::GroupConfig ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupConfig();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::CreateGroup(const std::string &name, int m, int n, nunchuk::AddressType addressType, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateGroup(name, m, n, addressType);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::CreateGroup(const std::string &name, const std::string& script_tmpl, nunchuk::AddressType addressType, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateGroup(name, script_tmpl, addressType);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

int nunchukiface::GetGroupOnline(const std::string &groupId, QWarningMessage &msg)
{
    int ret = 0;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupOnline(groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::GetGroup(const std::string &groupId, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroup(groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::GroupSandbox> nunchukiface::GetGroups(QWarningMessage &msg)
{
    std::vector<nunchuk::GroupSandbox> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroups();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }

    DBG_INFO << ret.size();
    return ret;
}

nunchuk::GroupSandbox nunchukiface::JoinGroup(const std::string &groupId, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->JoinGroup(groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::DeleteGroup(const std::string &groupId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->DeleteGroup(groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

nunchuk::GroupSandbox nunchukiface::SetSlotOccupied(const std::string &groupId, int index, bool value, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SetSlotOccupied(groupId, index, value);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::SetSlotOccupied(const std::string &groupId, const std::string& name, bool value, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SetSlotOccupied(groupId, name, value);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::AddSignerToGroup(const std::string &groupId, const nunchuk::SingleSigner &signer, int index, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->AddSignerToGroup(groupId, signer, index);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::AddSignerToGroup(const std::string &groupId, const nunchuk::SingleSigner &signer, const std::string& name, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->AddSignerToGroup(groupId, signer, name);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::RemoveSignerFromGroup(const std::string &groupId, int index, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->RemoveSignerFromGroup(groupId, index);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::RemoveSignerFromGroup(const std::string &groupId, const std::string& name, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->RemoveSignerFromGroup(groupId, name);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::UpdateGroup(const std::string &groupId, const std::string &name, int m, int n, nunchuk::AddressType addressType, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateGroup(groupId,
                                                                name,
                                                                m,
                                                                n,
                                                                addressType);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::UpdateGroup(const std::string& groupId, const std::string& name, const std::string& script_tmpl, nunchuk::AddressType addressType, QWarningMessage &msg) {
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->UpdateGroup(groupId,
                                                                name,
                                                                script_tmpl,
                                                                addressType);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::FinalizeGroup(const std::string &groupId, const std::set<size_t> &valueKeyset, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->FinalizeGroup(groupId, valueKeyset);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::Wallet> nunchukiface::GetGroupWallets(QWarningMessage &msg)
{
    std::vector<nunchuk::Wallet> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupWallets();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    DBG_INFO << ret.size();
    return ret;
}

bool nunchukiface::CheckGroupWalletExists(const nunchuk::Wallet &wallet, QWarningMessage &msg)
{
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CheckGroupWalletExists(wallet);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::RecoverGroupWallet(const std::string &walletId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->RecoverGroupWallet(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::SetLastReadMessage(const std::string &walletId, const std::string &messageId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->SetLastReadMessage(walletId, messageId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

int nunchukiface::GetUnreadMessagesCount(const std::string &walletId, QWarningMessage &msg)
{
    int ret = 0;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetUnreadMessagesCount(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetGroupDeviceUID(QWarningMessage &msg)
{
    std::string ret {""};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupDeviceUID();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Amount nunchukiface::GetScriptPathFeeRate(const std::string &wallet_id, const nunchuk::Transaction &tx, QWarningMessage &msg)
{
    nunchuk::Amount ret {0};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetScriptPathFeeRate(wallet_id, tx);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::CreateReplaceGroup(const std::string &walletId, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret {""};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateReplaceGroup(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::map<std::string, bool> nunchukiface::GetReplaceGroups(const std::string &walletId, QWarningMessage &msg)
{
    std::map<std::string, bool> ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetReplaceGroups(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupSandbox nunchukiface::AcceptReplaceGroup(const std::string& walletId, const std::string& groupId, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret {""};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->AcceptReplaceGroup(walletId, groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::DeclineReplaceGroup(const std::string &walletId, const std::string &groupId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->DeclineReplaceGroup(walletId, groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

std::vector<std::string> nunchukiface::GetDeprecatedGroupWallets(QWarningMessage &msg) const
{
    std::vector<std::string> ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetDeprecatedGroupWallets();
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetHotKeyMnemonic(const std::string &signer_id, const std::string &passphrase, QWarningMessage &msg) {
    std::string ret {""};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetHotKeyMnemonic(signer_id, passphrase);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::Wallet nunchukiface::CreateMiniscriptWallet(
        const std::string& name, const std::string& script_template,
        const std::map<std::string, nunchuk::SingleSigner>& signers,
        nunchuk::AddressType address_type, const std::string& description,
        bool allow_used_signer, const std::string& decoy_pin, QWarningMessage &msg) {
    
    nunchuk::Wallet ret(false);
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->CreateMiniscriptWallet(
                name, script_template, signers, address_type, description,
                allow_used_signer, decoy_pin);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<std::pair<nunchuk::SigningPath, nunchuk::Amount> > nunchukiface::EstimateFeeForSigningPaths(const std::string &wallet_id,
                                                                                                       const std::map<std::string, nunchuk::Amount> &outputs,
                                                                                                       const std::vector<nunchuk::UnspentOutput> &inputs,
                                                                                                       nunchuk::Amount fee_rate, bool subtract_fee_from_amount,
                                                                                                       const std::string &replace_txid,
                                                                                                       QWarningMessage &msg)
{
    std::vector<std::pair<nunchuk::SigningPath, nunchuk::Amount>> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->EstimateFeeForSigningPaths(wallet_id, outputs, inputs, fee_rate, subtract_fee_from_amount, replace_txid);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::pair<int64_t, nunchuk::Timelock::Based> nunchukiface::GetTimelockedUntil(const std::string& wallet_id, const std::string& tx_id, QWarningMessage &msg) {
    std::pair<int64_t, nunchuk::Timelock::Based> ret {0, nunchuk::Timelock::Based::NONE};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetTimelockedUntil(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::SingleSigner> nunchukiface::GetTransactionSigners(const std::string &wallet_id, const std::string &tx_id, QWarningMessage &msg)
{
    std::vector<nunchuk::SingleSigner> ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetTransactionSigners(wallet_id, tx_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what(); msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what(); msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

bool nunchukiface::RevealPreimage(const std::string &wallet_id, const std::string &tx_id, const std::vector<uint8_t> &hash,
                                  const std::vector<uint8_t> &preimage, QWarningMessage &msg) {
    bool ret = false;
    try {
        if (nunchuk_instance_[nunchukMode()]) {
            ret = nunchuk_instance_[nunchukMode()]->RevealPreimage(wallet_id, tx_id, hash, preimage);
        }
    } catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    } catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetWalletExportData(const std::string &wallet_id, nunchuk::ExportFormat format, QWarningMessage &msg)
{
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetWalletExportData(wallet_id, format);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::string nunchukiface::GetSignerMasterXprv(const std::string &signer_id, QWarningMessage &msg){
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSignerMasterXprv(signer_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    return ret;
}

bool nunchukiface::HasSignerMasterXprv(const std::string &signer_id, QWarningMessage &msg) {
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->HasSignerMasterXprv(signer_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::HasSignerMnemonic(const std::string& signer_id, QWarningMessage &msg) {
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->HasSignerMnemonic(signer_id);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

bool nunchukiface::IsValidSignerPassphrase(const std::string& mastersigner_id, const std::string& passphrase, QWarningMessage &msg) {
    bool ret = false;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->IsValidSignerPassphrase(mastersigner_id, passphrase);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = false;
    }
    return ret;
}

std::string nunchukiface::GetSignerMnemonic(const std::string& signer_id, const std::string& passphrase, QWarningMessage &msg) {
    std::string ret = "";
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetSignerMnemonic(signer_id, passphrase);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
        ret = "";
    }
    return ret;
}

nunchuk::MasterSigner nunchukiface::CreateMasterSigner(const std::string &name,
                                                       const nunchuk::Device &device,
                                                       std::function<bool (int)> progress,
                                                       QWarningMessage &msg)
{
    nunchuk::MasterSigner ret("", nunchuk::Device(""), 0);
    try {
        if (nunchuk_instance_[nunchukMode()]) {
            ret = nunchuk_instance_[nunchukMode()]->CreateMasterSigner(name, device, progress);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

// names empty for multisig, slot key name for miniscript
// call first when user add platform key
nunchuk::GroupSandbox nunchukiface::EnableGroupPlatformKey(const std::string &groupId, const std::vector<std::string> &names, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->EnableGroupPlatformKey(groupId, names);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

// call to remove platform key
nunchuk::GroupSandbox nunchukiface::DisableGroupPlatformKey(const std::string &groupId, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->DisableGroupPlatformKey(groupId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

// call to setup policies
nunchuk::GroupSandbox nunchukiface::SetGroupPlatformKeyPolicies(const std::string &groupId, const nunchuk::GroupPlatformKeyPolicies &policies, QWarningMessage &msg)
{
    nunchuk::GroupSandbox ret("");
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SetGroupPlatformKeyPolicies(groupId, policies);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

// call before update to see if it requires dummy tx
nunchuk::GroupPlatformKeyPolicyUpdateRequirement nunchukiface::PreviewGroupPlatformKeyPolicyUpdate(const std::string &walletId, const nunchuk::GroupPlatformKeyPolicies &policies, QWarningMessage &msg)
{
    nunchuk::GroupPlatformKeyPolicyUpdateRequirement ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->PreviewGroupPlatformKeyPolicyUpdate(walletId, policies);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

// call  to update
nunchuk::GroupPlatformKeyPolicyUpdateRequirement nunchukiface::RequestGroupPlatformKeyPolicyUpdate(const std::string &walletId, const nunchuk::GroupPlatformKeyPolicies &policies, QWarningMessage &msg)
{
    nunchuk::GroupPlatformKeyPolicyUpdateRequirement ret;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->RequestGroupPlatformKeyPolicyUpdate(walletId, policies);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::GroupDummyTransaction> nunchukiface::GetGroupDummyTransactions(const std::string &walletId, QWarningMessage &msg)
{
    std::vector<nunchuk::GroupDummyTransaction> ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupDummyTransactions(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

nunchuk::GroupDummyTransaction nunchukiface::GetGroupDummyTransaction(const std::string &walletId, const std::string &dummyTransactionId, QWarningMessage &msg)
{
    nunchuk::GroupDummyTransaction ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupDummyTransaction(walletId, dummyTransactionId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

// signature = Utils::CreateRequestToken(...)
nunchuk::GroupDummyTransaction nunchukiface::SignGroupDummyTransaction(const std::string &walletId, const std::string &dummyTransactionId, const std::vector<std::string>& signatures, QWarningMessage &msg)
{
    nunchuk::GroupDummyTransaction ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->SignGroupDummyTransaction(walletId, dummyTransactionId, signatures);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::CancelGroupDummyTransaction(const std::string &walletId, const std::string &dummyTransactionId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->CancelGroupDummyTransaction(walletId, dummyTransactionId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

int nunchukiface::GetGroupWalletAlertCount(const std::string &walletId, QWarningMessage &msg)
{
    int ret = 0;
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupWalletAlertCount(walletId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

std::vector<nunchuk::GroupWalletAlert> nunchukiface::GetGroupWalletAlerts(const std::string &walletId, int page, int pageSize, QWarningMessage &msg)
{
    std::vector<nunchuk::GroupWalletAlert> ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupWalletAlerts(walletId, page, pageSize);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}

void nunchukiface::MarkGroupWalletAlertViewed(const std::string &walletId, const std::string &alertId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->MarkGroupWalletAlertViewed(walletId, alertId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

void nunchukiface::DismissGroupWalletAlert(const std::string &walletId, const std::string &alertId, QWarningMessage &msg)
{
    try {
        if(nunchuk_instance_[nunchukMode()]){
            nunchuk_instance_[nunchukMode()]->DismissGroupWalletAlert(walletId, alertId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
}

nunchuk::GroupTransactionState nunchukiface::GetGroupTransactionState(const std::string &walletId, const std::string &txId, QWarningMessage &msg)
{
    nunchuk::GroupTransactionState ret {};
    try {
        if(nunchuk_instance_[nunchukMode()]){
            ret = nunchuk_instance_[nunchukMode()]->GetGroupTransactionState(walletId, txId);
        }
    }
    catch (const nunchuk::BaseException &ex) {
        DBG_INFO << "exception nunchuk::BaseException" << walletId << txId << ex.code() << ex.what();
        msg.setWarningMessage(ex.code(), ex.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    catch (std::exception &e) {
        DBG_INFO << "THROW EXCEPTION" << e.what();
        msg.setWarningMessage(-1, e.what(), EWARNING::WarningType::EXCEPTION_MSG);
    }
    return ret;
}
