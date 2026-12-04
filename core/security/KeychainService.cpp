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
#include "KeychainService.h"

#include "QOutlog.h"

namespace core::security {

bool KeychainEntry::ok() const
{
#ifdef USE_KEYCHAIN
    return error == QKeychain::NoError;
#else
    return false;
#endif
}

bool KeychainEntry::absent() const
{
#ifdef USE_KEYCHAIN
    return error == QKeychain::EntryNotFound || (error == QKeychain::NoError && data.isEmpty());
#else
    return false;
#endif
}

KeychainService *KeychainService::instance()
{
    // Intentionally leaked, like Draco::instance(). Tearing it down at static
    // destruction would quit() the thread that owns qtkeychain's JobExecutor
    // while another thread can still be waiting on a job queued there.
    static KeychainService *mInstance = new KeychainService();
    return mInstance;
}

KeychainService::KeychainService()
{
    m_thread = new QThread();
    m_thread->setObjectName("KeychainThread");
    moveToThread(m_thread);
    m_thread->start();
}

KeychainService::~KeychainService() = default;

template <typename Op>
KeychainEntry KeychainService::runBlocking(Op op)
{
    if (QThread::currentThread() == thread()) {
        return op();
    }

    KeychainEntry entry;
    QEventLoop loop;
    QMetaObject::invokeMethod(
        this,
        [op, &entry, &loop]() mutable {
            entry = op();
            // Posted to the caller's thread; it is delivered once that thread
            // reaches loop.exec(), so finishing early cannot lose the wakeup.
            QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
    loop.exec();
    return entry;
}

KeychainEntry KeychainService::read(const QString &service, const QString &key)
{
    return runBlocking([this, service, key]() { return doRead(service, key); });
}

KeychainEntry KeychainService::write(const QString &service, const QString &key, const QByteArray &data)
{
    return runBlocking([this, service, key, data]() { return doWrite(service, key, data); });
}

KeychainEntry KeychainService::remove(const QString &service, const QString &key)
{
    return runBlocking([this, service, key]() { return doRemove(service, key); });
}

KeychainEntry KeychainService::doRead(const QString &service, const QString &key)
{
    KeychainEntry entry;
#ifdef USE_KEYCHAIN
    StartupScope scope(QString("keychain read %1/%2").arg(service, key));
    QKeychain::ReadPasswordJob job(service);
    job.setAutoDelete(false);
    job.setKey(key);
    QEventLoop loop;
    QKeychain::ReadPasswordJob::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    entry.error = job.error();
    entry.errorString = job.errorString();
    if (entry.error == QKeychain::NoError) {
        entry.data = job.binaryData();
    } else {
        DBG_INFO << "Could not read data from the keychain:" << service << key << entry.errorString;
    }
#else
    Q_UNUSED(service)
    Q_UNUSED(key)
    entry.errorString = QStringLiteral("Keychain support is not built into this binary");
#endif
    return entry;
}

KeychainEntry KeychainService::doWrite(const QString &service, const QString &key, const QByteArray &data)
{
    KeychainEntry entry;
#ifdef USE_KEYCHAIN
    QKeychain::WritePasswordJob job(service);
    job.setAutoDelete(false);
    job.setKey(key);
    job.setBinaryData(data);
    QEventLoop loop;
    QKeychain::WritePasswordJob::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    entry.error = job.error();
    entry.errorString = job.errorString();
    if (entry.error != QKeychain::NoError) {
        DBG_INFO << "Could not save data to the keychain:" << service << key << entry.errorString;
    }
#else
    Q_UNUSED(service)
    Q_UNUSED(key)
    Q_UNUSED(data)
    entry.errorString = QStringLiteral("Keychain support is not built into this binary");
#endif
    return entry;
}

KeychainEntry KeychainService::doRemove(const QString &service, const QString &key)
{
    KeychainEntry entry;
#ifdef USE_KEYCHAIN
    QKeychain::DeletePasswordJob job(service);
    job.setAutoDelete(false);
    job.setKey(key);
    QEventLoop loop;
    QKeychain::DeletePasswordJob::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    entry.error = job.error();
    entry.errorString = job.errorString();
    if (entry.error != QKeychain::NoError) {
        DBG_INFO << "Could not delete data from the keychain:" << service << key << entry.errorString;
    }
#else
    Q_UNUSED(service)
    Q_UNUSED(key)
    entry.errorString = QStringLiteral("Keychain support is not built into this binary");
#endif
    return entry;
}

}  // namespace core::security
