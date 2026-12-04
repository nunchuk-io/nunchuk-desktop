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

#include "InternalEncryptKeyStore.h"
#include "KeychainService.h"

#include <QByteArray>
#include <QEventLoop>
#include <QMutex>
#include <QRandomGenerator>
#include <cstring>
#ifdef USE_KEYCHAIN
#include <qt6keychain/keychain.h>
#endif
#include "QOutlog.h"

namespace {
const char KEYCHAIN_SERVICE[] = "NunchukInternalEncryptKey";
const char KEYCHAIN_KEY[] = "internal_encrypt_key";

// configureFilesystemPaths() has four call sites (account instance, matrix
// instance, local instance and nunchukUpdateAppSettings), each of which used to
// hit the keychain again for the same value. The key never changes while the
// process runs, so it is read once. The mutex is never held across the keychain
// call itself: that call spins a nested event loop and a re-entrant getOrCreateKey
// would deadlock on a non-recursive mutex. Two racing first-readers would simply
// read the same value twice, which is harmless.
QMutex &cacheMutex()
{
    static QMutex mutex;
    return mutex;
}

QByteArray &cachedKey()
{
    static QByteArray key;
    return key;
}
}  // namespace

namespace core::security {

bool InternalEncryptKeyStore::getOrCreateKey(std::vector<uint8_t> &key)
{
    key.clear();
#ifndef USE_KEYCHAIN
    DBG_ERROR << "Keychain support is not built into this binary, cannot store the internal encrypt key";
    return false;
#else
    {
        QMutexLocker locker(&cacheMutex());
        if (cachedKey().size() >= KEY_SIZE) {
            key.assign(cachedKey().begin(), cachedKey().end());
            return true;
        }
    }

    KeychainService *service = KeychainService::instance();
    const KeychainEntry existingEntry =
        service->read(QLatin1String(KEYCHAIN_SERVICE), QLatin1String(KEYCHAIN_KEY));

    if (existingEntry.ok()) {
        const QByteArray existing = existingEntry.data;
        if (existing.size() >= KEY_SIZE) {
            key.assign(existing.begin(), existing.end());
            QMutexLocker locker(&cacheMutex());
            cachedKey() = existing;
            return true;
        }
        DBG_ERROR << "Internal encrypt key found in the keychain is shorter than" << KEY_SIZE << "bytes";
        return false;
    }
    if (existingEntry.error != QKeychain::EntryNotFound) {
        DBG_ERROR << "Could not read the internal encrypt key from the keychain:" << existingEntry.errorString;
        return false;
    }

    QByteArray generated(KEY_SIZE, Qt::Uninitialized);
    for (int i = 0; i < KEY_SIZE; i += 4) {
        const quint32 word = QRandomGenerator::system()->generate();
        generated[i]     = static_cast<char>(word & 0xFF);
        generated[i + 1] = static_cast<char>((word >> 8) & 0xFF);
        generated[i + 2] = static_cast<char>((word >> 16) & 0xFF);
        generated[i + 3] = static_cast<char>((word >> 24) & 0xFF);
    }

    const KeychainEntry writeEntry =
        service->write(QLatin1String(KEYCHAIN_SERVICE), QLatin1String(KEYCHAIN_KEY), generated);
    if (!writeEntry.ok()) {
        DBG_ERROR << "Could not save the newly generated internal encrypt key to the keychain:" << writeEntry.errorString;
        generated.fill(0);
        return false;
    }

    key.assign(generated.begin(), generated.end());
    {
        QMutexLocker locker(&cacheMutex());
        cachedKey() = generated;
    }
    generated.fill(0);
    return true;
#endif
}

void InternalEncryptKeyStore::wipe(std::vector<uint8_t> &key)
{
    if (!key.empty()) {
        std::memset(key.data(), 0, key.size());
    }
    key.clear();
}

}  // namespace core::security
