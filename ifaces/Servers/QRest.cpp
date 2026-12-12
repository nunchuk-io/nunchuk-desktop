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

#include "QRest.h"
#include "QAppEngine/QEventProcessor/Common/WorkerThread.h"
#include "AppModel.h"
#include "QOutlog.h"
#include "ifaces/qUtils.h"
#include <QFile>
#include <QFileInfo>
#include <QHttpPart>
#include <QHttpMultiPart>

#define DRAGON_URL            "https://api.nunchuk.io/v1.1"
#define DRAGON_TESTNET_URL    "https://api-testnet.nunchuk.io/v1.1"

// Transfer timeout for all requests (Qt >= 5.15). The timer is restarted
// whenever bytes are transferred, so slow-but-alive uploads/downloads are
// not aborted; only stalled connections are. Without this, the QEventLoop
// in the *Sync functions can block forever on a stalled connection.
static constexpr int REST_TRANSFER_TIMEOUT_MS = 120 * 1000;

namespace {

bool appendLocalFilePart(QHttpMultiPart *multiPart, const QVariant &input,
                         QString &errorMessage)
{
    const QString localPath = qUtils::QGetFilePath(input.toString());
    const QFileInfo fileInfo(localPath);
    if (localPath.isEmpty() || !fileInfo.exists() || !fileInfo.isFile() ||
        !fileInfo.isReadable()) {
        errorMessage = QStringLiteral("Invalid or unreadable upload file");
        return false;
    }

    auto *file = new QFile(localPath);
    if (!file->open(QIODevice::ReadOnly)) {
        errorMessage = QStringLiteral("Cannot open upload file: %1")
                           .arg(file->errorString());
        delete file;
        return false;
    }

    // A multipart filename is metadata, not a local path. Sending only the
    // basename avoids leaking the user's directory; replacing header control
    // characters prevents a POSIX filename from altering Content-Disposition.
    QString uploadName = fileInfo.fileName();
    uploadName.replace(QLatin1Char('\\'), QLatin1Char('_'));
    uploadName.replace(QLatin1Char('"'), QLatin1Char('_'));
    uploadName.replace(QLatin1Char('\r'), QLatin1Char('_'));
    uploadName.replace(QLatin1Char('\n'), QLatin1Char('_'));

    QHttpPart filePart;
    filePart.setHeader(
        QNetworkRequest::ContentDispositionHeader,
        QStringLiteral("form-data; name=\"file\"; filename=\"%1\"")
            .arg(uploadName));
    filePart.setBodyDevice(file);
    file->setParent(multiPart);
    multiPart->append(filePart);
    return true;
}

void applyAuthorizationHeader(QNetworkRequest &request, const QString &token)
{
    if (!token.isEmpty()) {
        request.setRawHeader("Authorization", QString("Bearer %1").arg(token).toLocal8Bit());
    }
}

} // namespace

QString    QRest::m_dracoToken      = "";
QMutex     QRest::m_dracoTokenMutex;
QByteArray QRest::m_machineUniqueId = QSysInfo::machineUniqueId();

QRest::QRest()
{
    m_workerThread = new QThread();
    m_workerThread->setObjectName("QRestWorkerThread");
    moveToThread(m_workerThread);
    m_workerThread->start();
}

QRest::~QRest()
{
    if (m_workerThread) {
        m_workerThread->quit();
        m_workerThread->wait();
        delete m_workerThread;
        m_workerThread = nullptr;
    }
}

QString QRest::dracoToken()
{
    QMutexLocker locker(&m_dracoTokenMutex);
    return m_dracoToken;
}

void QRest::setDracoToken(const QString token)
{
    QMutexLocker locker(&m_dracoTokenMutex);
    m_dracoToken = token;
}

QByteArray QRest::machineUniqueId()
{
    return m_machineUniqueId;
}

void QRest::setVerificationToken(const QString &token)
{
    {
        QMutexLocker locker(&m_verificationMutex);
        m_verificationToken = token;
    }
    // Never write the one-shot credential itself to application logs.
    DBG_INFO << "Verification token set";
}

QString QRest::takeVerificationToken()
{
    QMutexLocker locker(&m_verificationMutex);
    QString token = m_verificationToken;
    m_verificationToken.clear();
    return token;
}

QString QRest::url() const
{
    if ((int)AppSetting::Chain::TESTNET == AppSetting::instance()->primaryServer()) {
        return DRAGON_TESTNET_URL;
    } else {
        return DRAGON_URL;
    }
}

OurSharedPointer<QNetworkAccessManager> QRest::networkManager()
{
    if (!m_networkManager.hasLocalData()) {
        OurSharedPointer<QNetworkAccessManager> ptr(new QNetworkAccessManager);
        ptr->setTransferTimeout(REST_TRANSFER_TIMEOUT_MS);
        m_networkManager.setLocalData(ptr);
    }
    return m_networkManager.localData();
}

QJsonObject QRest::postSync(const QString &cmd, QJsonObject data, int& reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QNetworkRequest requester_(QUrl::fromUserInput(command));
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, QJsonDocument(data).toJson()));
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::postSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QJsonObject data, int &reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QString value           = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value);
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QNetworkRequest requester_(url);
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }
    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, QJsonDocument(data).toJson()));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::postMultiPartSync(const QString &cmd, QMap<QString, QVariant> data, int &reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QNetworkRequest requester_(QUrl::fromUserInput(command));
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);

    QHttpMultiPart *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    for (auto key : data.keys()) {
        if (key == "file") {
            if (!appendLocalFilePart(multiPart, data[key], reply_msg)) {
                reply_code = -1;
                DBG_ERROR << reply_msg;
                delete multiPart;
                return {};
            }
        } else {
            QHttpPart textPart;
            textPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant("form-data; name=\"" + key + "\""));
            textPart.setBody(data[key].toByteArray());
            multiPart->append(textPart);
        }
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, multiPart));

    multiPart->setParent(reply.get());
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::postMultiPartSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QMap<QString, QVariant> data, int &reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QString value           = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value);
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QNetworkRequest requester_(url);
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }
    QHttpMultiPart *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    for (auto key : data.keys()) {
        if (key == "file") {
            if (!appendLocalFilePart(multiPart, data[key], reply_msg)) {
                reply_code = -1;
                DBG_ERROR << reply_msg;
                delete multiPart;
                return {};
            }
        } else {
            QHttpPart textPart;
            textPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant("form-data; name=\"" + key + "\""));
            textPart.setBody(data[key].toByteArray());
            multiPart->append(textPart);
        }
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, multiPart));

    multiPart->setParent(reply.get());
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::getSync(const QString &cmd, QJsonObject paramsQuery, int &reply_code, QString &reply_msg, GetRequestOptions options)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    if (QThread::currentThread() == this->thread()) {
        return doGetSync(cmd, paramsQuery, reply_code, reply_msg, options);
    }
    else {
        QJsonObject ret;
        QMetaObject::invokeMethod(this, [=, this, &ret, &reply_code, &reply_msg]() mutable {
            ret = doGetSync(cmd, paramsQuery, reply_code, reply_msg, options);
        }, Qt::BlockingQueuedConnection);
        return ret;
    }
}

QJsonObject QRest::getSync(const QString &cmd, QMap<QString, QString> paramsHeader, QJsonObject paramsQuery, int &reply_code, QString &reply_msg,
                           GetRequestOptions options)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    if (QThread::currentThread() == this->thread()) {
        return doGetSync(cmd, paramsHeader, paramsQuery, reply_code, reply_msg, options);
    }
    else {
        QJsonObject ret;
        QMetaObject::invokeMethod(this, [=, this, &ret, &reply_code, &reply_msg]() mutable {
            ret = doGetSync(cmd, paramsHeader, paramsQuery, reply_code, reply_msg, options);
        }, Qt::BlockingQueuedConnection);
        return ret;
    }
}

QJsonObject QRest::putSync(const QString &cmd, QJsonObject data, int &reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    if (QThread::currentThread() == this->thread()) {
        return doPutSync(cmd, data, reply_code, reply_msg);
    }
    else {
        QJsonObject ret;
        QMetaObject::invokeMethod(this, [=, this, &ret, &reply_code, &reply_msg]() mutable {
            ret = doPutSync(cmd, data, reply_code, reply_msg);
        }, Qt::BlockingQueuedConnection);
        return ret;
    }
}

QJsonObject QRest::putSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QJsonObject data, int &reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    if (QThread::currentThread() == this->thread()) {
        return doPutSync(cmd, paramsQuery, paramsHeader, data, reply_code, reply_msg);
    }
    else {
        QJsonObject ret;
        QMetaObject::invokeMethod(this, [=, this, &ret, &reply_code, &reply_msg]() mutable {
            ret = doPutSync(cmd, paramsQuery, paramsHeader, data, reply_code, reply_msg);
        }, Qt::BlockingQueuedConnection);
        return ret;
    }
}

QJsonObject QRest::deleteSync(const QString &cmd, QJsonObject data, int &reply_code, QString &reply_msg, bool notifyError)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    if (QThread::currentThread() == this->thread()) {
        return doDeleteSync(cmd, data, reply_code, reply_msg, notifyError);
    }
    else {
        QJsonObject ret;
        QMetaObject::invokeMethod(this, [=, this, &ret, &reply_code, &reply_msg]() mutable {
            ret = doDeleteSync(cmd, data, reply_code, reply_msg, notifyError);
        }, Qt::BlockingQueuedConnection);
        return ret;
    }
}

QJsonObject QRest::deleteSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QJsonObject data, int &reply_code, QString &reply_msg)
{
    if (appShuttingDown()) {
        reply_code = -1;
        reply_msg = QStringLiteral("Application is shutting down");
        return QJsonObject();
    }
    if (QThread::currentThread() == this->thread()) {
        return doDeleteSync(cmd, paramsQuery, paramsHeader, data, reply_code, reply_msg);
    }
    else {
        QJsonObject ret;
        QMetaObject::invokeMethod(this, [=, this, &ret, &reply_code, &reply_msg]() mutable {
            ret = doDeleteSync(cmd, paramsQuery, paramsHeader, data, reply_code, reply_msg);
        }, Qt::BlockingQueuedConnection);
        return ret;
    }
}

QJsonObject QRest::doPostSync(const QString &cmd, QJsonObject data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QNetworkRequest requester_(QUrl::fromUserInput(command));
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, QJsonDocument(data).toJson()));
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doPostSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QJsonObject data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QString value           = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value);
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QNetworkRequest requester_(url);
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }
    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, QJsonDocument(data).toJson()));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doPostMultiPartSync(const QString &cmd, QMap<QString, QVariant> data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QNetworkRequest requester_(QUrl::fromUserInput(command));
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);

    QHttpMultiPart *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    for (auto key : data.keys()) {
        if (key == "file") {
            if (!appendLocalFilePart(multiPart, data[key], reply_msg)) {
                reply_code = -1;
                DBG_ERROR << reply_msg;
                delete multiPart;
                return {};
            }
        } else {
            QHttpPart textPart;
            textPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant("form-data; name=\"" + key + "\""));
            textPart.setBody(data[key].toByteArray());
            multiPart->append(textPart);
        }
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, multiPart));

    multiPart->setParent(reply.get());
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doPostMultiPartSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QMap<QString, QVariant> data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("POST %1").arg(command));
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QString value           = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value);
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QNetworkRequest requester_(url);
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }
    QHttpMultiPart *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    for (auto key : data.keys()) {
        if (key == "file") {
            if (!appendLocalFilePart(multiPart, data[key], reply_msg)) {
                reply_code = -1;
                DBG_ERROR << reply_msg;
                delete multiPart;
                return {};
            }
        } else {
            QHttpPart textPart;
            textPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant("form-data; name=\"" + key + "\""));
            textPart.setBody(data[key].toByteArray());
            multiPart->append(textPart);
        }
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->post(requester_, multiPart));

    multiPart->setParent(reply.get());
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doGetSync(const QString &cmd, QJsonObject paramsQuery, int &reply_code, QString &reply_msg, GetRequestOptions options)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("GET %1").arg(command));
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QJsonValue value        = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value.toString());
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QNetworkRequest requester_(url);
    const QString authToken = options.authenticationPolicy == AuthenticationPolicy::Anonymous ? QString() : dracoToken();
    applyAuthorizationHeader(requester_, authToken);
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    if (options.verificationTokenPolicy == VerificationTokenPolicy::Include) {
        QString token = takeVerificationToken();
        if (token != "") {
            requester_.setRawHeader("X-Verification-Token", token.toUtf8());
        }
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    if (options.transferTimeoutMs > 0) {
        requester_.setTransferTimeout(options.transferTimeoutMs);
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        if (options.networkErrorPolicy == NetworkErrorPolicy::ShowToast) {
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->get(requester_));
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    DBG_INFO << requester_.url().toString();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            if (options.networkErrorPolicy == NetworkErrorPolicy::ShowToast) {
                AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doGetSync(const QString &cmd, QMap<QString, QString> paramsHeader, QJsonObject paramsQuery, int &reply_code, QString &reply_msg,
                             GetRequestOptions options)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("GET %1").arg(command));
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QJsonValue value        = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value.toString());
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QNetworkRequest requester_(url);
    const QString authToken = options.authenticationPolicy == AuthenticationPolicy::Anonymous ? QString() : dracoToken();
    applyAuthorizationHeader(requester_, authToken);
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    if (options.verificationTokenPolicy == VerificationTokenPolicy::Include) {
        QString token = takeVerificationToken();
        if (token != "") {
            requester_.setRawHeader("X-Verification-Token", token.toUtf8());
        }
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    if (options.transferTimeoutMs > 0) {
        requester_.setTransferTimeout(options.transferTimeoutMs);
    }
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }


    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        if (options.networkErrorPolicy == NetworkErrorPolicy::ShowToast) {
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->get(requester_));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    DBG_INFO << requester_.url().toString();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            if (options.networkErrorPolicy == NetworkErrorPolicy::ShowToast) {
                AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doPutSync(const QString &cmd, QJsonObject data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("PUT %1").arg(command));
    QJsonObject ret;
    QNetworkRequest requester_(QUrl::fromUserInput(command));
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->put(requester_, QJsonDocument(data).toJson()));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doPutSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QJsonObject data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QJsonObject ret;
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QString value           = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value);
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QFunctionTime f(QString("PUT %1").arg(url.toString()));
    QNetworkRequest requester_(url);
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->put(requester_, QJsonDocument(data).toJson()));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    DBG_INFO << requester_.url().toString();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doDeleteSync(const QString &cmd, QJsonObject data, int &reply_code, QString &reply_msg, bool notifyError)
{
    QString command = commandByNetwork(cmd);
    QFunctionTime f(QString("DELETE %1").arg(command));
    QJsonObject ret;
    QNetworkRequest requester_(QUrl::fromUserInput(command));
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->sendCustomRequest(requester_, "DELETE", QJsonDocument(data).toJson()));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    DBG_INFO << requester_.url().toString();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            if (notifyError) {
                AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    return ret;
}

QJsonObject QRest::doDeleteSync(const QString &cmd, QMap<QString, QString> paramsQuery, QMap<QString, QString> paramsHeader, QJsonObject data, int &reply_code, QString &reply_msg)
{
    QString command = commandByNetwork(cmd);
    QUrl url = QUrl::fromUserInput(command);
    if(!paramsQuery.isEmpty()){
        QUrlQuery params;
        foreach(const QString& key, paramsQuery.keys()) {
            QString value           = paramsQuery.value(key);
            QString encodedValue    = QUrl::toPercentEncoding(value);
            params.addQueryItem(key, encodedValue);
        }
        url.setQuery(params);
    }
    QFunctionTime f(QString("DELETE %1").arg(url.toString()));
    QJsonObject ret;
    QNetworkRequest requester_(url);
    applyAuthorizationHeader(requester_, dracoToken());
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    requester_.setRawHeader("Connection", "keep-alive");
    requester_.setRawHeader("x-nc-device-id", machineUniqueId());
    requester_.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    requester_.setRawHeader("x-nc-device-class", "Desktop");
    requester_.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());
    QString token = takeVerificationToken();
    if (token != "") {
        requester_.setRawHeader("X-Verification-Token", token.toUtf8());
    }
    qint64 maximumBufferSize = 1024 * 1024;
    requester_.setAttribute(QNetworkRequest::MaximumDownloadBufferSizeAttribute, maximumBufferSize);
    // Add addional params
    for(QString param : paramsHeader.keys()) {
        requester_.setRawHeader(QByteArray::fromStdString(param.toStdString()), QByteArray::fromStdString(paramsHeader.value(param).toStdString()));
    }

    OurSharedPointer<QNetworkAccessManager> manager = networkManager();
    if (manager.isNull()) {
        reply_code = -1;
        reply_msg = "Network manager is not available.";
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        return QJsonObject();
    }
    QNetworkReplyPtr reply(manager->sendCustomRequest(requester_, "DELETE", QJsonDocument(data).toJson()));

    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    DBG_INFO << requester_.url().toString();
    if (reply->error() == QNetworkReply::NoError) {
        reply_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply_msg  = reply->errorString();
    }
    else{
        reply_code = reply->error();
        reply_msg  = reply->errorString();
        if(reply_code == QNetworkReply::UnknownContentError){
            DBG_INFO << "Error:" << reply_code << reply_msg;
        }
        else {
            if(reply_code >= QNetworkReply::ConnectionRefusedError && reply_code <= QNetworkReply::UnknownNetworkError){
                reply_msg = STR_CPP_111;
            }
            AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    QByteArray response_data = reply->readAll();
    QJsonDocument json = QJsonDocument::fromJson(response_data);
    if (json.isNull() || !json.isObject()) {
        DBG_ERROR << "Invalid JSON response:" << response_data;
    }
    else {
        ret = json.object();
    }
    reply->deleteLater();
    return ret;
}
