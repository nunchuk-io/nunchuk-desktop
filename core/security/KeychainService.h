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
#ifndef KEYCHAINSERVICE_H
#define KEYCHAINSERVICE_H

#include <QByteArray>
#include <QEventLoop>
#include <QObject>
#include <QString>
#include <QThread>
#include <functional>
#include <type_traits>
#include <utility>

#ifdef USE_KEYCHAIN
#include <qt6keychain/keychain.h>
#endif

#include "QAppEngine/QEventProcessor/Common/WorkerThread.h"

namespace core::security {

struct KeychainEntry {
#ifdef USE_KEYCHAIN
    QKeychain::Error error = QKeychain::NoError;
#else
    int error = 0;
#endif
    QString errorString;
    QByteArray data;

    bool ok() const;
    bool absent() const;
};

class KeychainService : public QObject
{
    Q_OBJECT
public:
    static KeychainService *instance();

    KeychainEntry read(const QString &service, const QString &key);
    KeychainEntry write(const QString &service, const QString &key, const QByteArray &data);
    KeychainEntry remove(const QString &service, const QString &key);

private:
    explicit KeychainService();
    ~KeychainService() override;

    KeychainEntry doRead(const QString &service, const QString &key);
    KeychainEntry doWrite(const QString &service, const QString &key, const QByteArray &data);
    KeychainEntry doRemove(const QString &service, const QString &key);

    template <typename Op>
    KeychainEntry runBlocking(Op op);
};

template <typename Work, typename Done>
void keychainRunAsync(QObject *receiver, Work &&work, Done &&done)
{
    using Result = std::invoke_result_t<std::decay_t<Work>>;
    if (!receiver || appShuttingDown()) {
        return;
    }
    KeychainService *service = KeychainService::instance();
    QMetaObject::invokeMethod(
        service,
        [receiver, work = std::forward<Work>(work), done = std::forward<Done>(done)]() mutable {
            Result result = work();
            QMetaObject::invokeMethod(
                receiver,
                [done = std::move(done), result = std::move(result)]() mutable {
                    if (appShuttingDown()) {
                        return;
                    }
                    done(std::move(result));
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

}  // namespace core::security

#endif  // KEYCHAINSERVICE_H
