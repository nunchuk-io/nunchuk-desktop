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
#include "Draco.h"
#include "QOutlog.h"
#include <QQmlEngine>
#include <QAuthenticator>
#include <QNetworkCookieJar>
#include <QEventLoop>
#include <QtConcurrent>
#include <QUrlQuery>
#include <QSysInfo>
#include "Servers/QCaptchaVerification.h"
#include "ViewsEnums.h"
#include "localization/STR_CPP.h"
#include <QSysInfo>
#include <QtWidgets/qwidget.h>
#include "ServiceSetting.h"
#include "QThreadForwarder.h"
#include "GuestMigration/QGuestMigration.h"

using namespace Command;

namespace {

bool isValidHttpsUrl(const QString &value)
{
    const QUrl url(value, QUrl::StrictMode);
    return url.isValid() && !url.isRelative() && url.scheme().compare("https", Qt::CaseInsensitive) == 0 && !url.host().isEmpty() &&
           url.userName().isEmpty() && url.password().isEmpty();
}

bool normalizeHomeReminderAction(const QJsonValue &value, QJsonObject &normalized)
{
    normalized = QJsonObject();
    if (!value.isObject()) {
        return false;
    }

    const QJsonObject action = value.toObject();
    const QString label = action.value("label").toString().trimmed();
    const QString type = action.value("type").toString().trimmed().toUpper();
    const QString target = action.value("target").toString().trimmed();
    if (label.isEmpty() || (type != "OPEN_LINK" && type != "OPEN_PAGE") || !isValidHttpsUrl(target)) {
        return false;
    }

    normalized["label"] = label;
    normalized["type"] = type;
    normalized["target"] = target;
    return true;
}

bool normalizeHomeReminder(const QJsonObject &source, QJsonObject &normalized, QString &errorMessage)
{
    normalized = QJsonObject();

    const QString id = source.value("id").toString().trimmed();
    const QString type = source.value("type").toString().trimmed();
    if (id.isEmpty() || type.isEmpty()) {
        errorMessage = "Home reminder is missing an id or type.";
        return false;
    }

    const QJsonValue contentValue = source.value("content");
    if (!contentValue.isObject()) {
        errorMessage = "Home reminder content is invalid.";
        return false;
    }

    const QJsonObject content = contentValue.toObject();
    const QString title = content.value("title").toString().trimmed();
    const QString description = content.value("description").toString().trimmed();
    if (title.isEmpty() && description.isEmpty()) {
        errorMessage = "Home reminder does not contain display text.";
        return false;
    }

    QString imageUrl = content.value("image_url").toString().trimmed();
    if (!imageUrl.isEmpty() && !isValidHttpsUrl(imageUrl)) {
        imageUrl.clear();
    }

    QJsonObject primaryAction;
    normalizeHomeReminderAction(content.value("action"), primaryAction);

    QJsonArray extraActions;
    const QJsonValue extraActionsValue = content.value("extra_actions");
    if (extraActionsValue.isArray()) {
        const QJsonArray sourceActions = extraActionsValue.toArray();
        for (const QJsonValue &sourceAction : sourceActions) {
            QJsonObject extraAction;
            if (normalizeHomeReminderAction(sourceAction, extraAction)) {
                extraActions.append(extraAction);
            }
        }
    }

    normalized["id"] = id;
    normalized["type"] = type;
    normalized["title"] = title;
    normalized["description"] = description;
    normalized["image_id"] = content.value("image_id").toString().trimmed();
    normalized["image_url"] = imageUrl;
    normalized["background"] = content.value("background").toString().trimmed();
    normalized["action"] = primaryAction;
    normalized["extra_actions"] = extraActions;
    normalized["payload"] = source.value("payload").isObject()
                                ? source.value("payload").toObject()
                                : QJsonObject();
    return true;
}

} // namespace

Draco* Draco::m_instance = NULL;
Draco::Draco() :
    m_uid(""), m_pid(""),
    m_emailRequested(""),
    m_expireSec(-1),
    m_ChatId(""),
    m_loginHalfToken(""),
    m_deviceId(""),
    m_stayLoggedIn(false),
    m_isSubscribed(false),
    m_federatedSigninBusy(false)
    ,m_Apple(QAppleSigninViewPtr(new QAppleSigninView()))
    ,m_Google(QGoogleSigninViewPtr(new QGoogleSigninView()))
    ,m_rest(QRestPtr(new QRest()))
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);

    connect(m_Apple.data(), &QAppleSigninView::loginSucceeded,
            this, &Draco::onAppleSigninSucceeded);
    connect(m_Google.data(), &QGoogleSigninView::loginSucceeded,
            this, &Draco::onGoogleSigninSucceeded);
    connect(m_Apple.data(), &QAppleSigninView::loginFailed,
            this, &Draco::onFederatedSigninFailed);
    connect(m_Google.data(), &QGoogleSigninView::loginFailed,
            this, &Draco::onFederatedSigninFailed);
}

QString Draco::dracoToken()
{
    return QRest::dracoToken();
}

void Draco::setDracoToken(const QString token)
{
    QRest::setDracoToken(token);
}

QByteArray Draco::machineUniqueId()
{
    return QRest::machineUniqueId();
}

Draco::~Draco()
{

}

void Draco::onAppleSigninSucceeded(QJsonObject result)
{
    setFederatedSigninState(false);
    applyFederatedSigninResult(result);
}

void Draco::onGoogleSigninSucceeded(QJsonObject result)
{
    setFederatedSigninState(false);
    applyFederatedSigninResult(result);
}

bool Draco::federatedSigninBusy() const
{
    return m_federatedSigninBusy;
}

QString Draco::federatedSigninProvider() const
{
    return m_federatedSigninProvider;
}

void Draco::setFederatedSigninState(bool busy, const QString &provider)
{
    if (m_federatedSigninProvider != provider) {
        m_federatedSigninProvider = provider;
        emit federatedSigninProviderChanged();
    }
    if (m_federatedSigninBusy != busy) {
        m_federatedSigninBusy = busy;
        emit federatedSigninBusyChanged();
    }
}

void Draco::applyFederatedSigninResult(const QJsonObject &result)
{
    const QJsonValue errorValue = result.value("error");
    if (!errorValue.isObject()) {
        onFederatedSigninFailed("The sign-in response is invalid. Please try again.");
        return;
    }

    const QJsonObject error = errorValue.toObject();
    const QJsonValue errorCodeValue = error.value("code");
    if (!errorCodeValue.isDouble()) {
        onFederatedSigninFailed("The sign-in response is invalid. Please try again.");
        return;
    }

    const int errorCode = errorCodeValue.toInt(-1);
    if (errorCode != 0) {
        const QString message = error.value("message").toString("Social sign-in failed.");
        AppModel::instance()->showToast(errorCode, message, EWARNING::WarningType::ERROR_MSG);
        return;
    }

    const QJsonObject data = result.value("data").toObject();
    const QString userId = data.value("userId").toString();
    const QString tokenId = data.value("tokenId").toString();
    const QString deviceId = data.value("deviceId").toString();
    const int expireIn = data.value("expireInSeconds").toInt();
    if (userId.isEmpty() || tokenId.isEmpty() || deviceId.isEmpty() || expireIn <= 0) {
        onFederatedSigninFailed("The sign-in response is incomplete. Please try again.");
        return;
    }

    setUid(userId);
    setDeviceId(deviceId);
    setDracoToken(tokenId);
    setExpireSec(expireIn);
    QEventProcessor::instance()->sendEvent(E::EVT_NUNCHUK_LOGIN_SUCCEEDED);
}

void Draco::onFederatedSigninFailed(const QString &message)
{
    setFederatedSigninState(false);
    DBG_WARN << "Federated sign-in failed";
    AppModel::instance()->showToast(0, message, EWARNING::WarningType::ERROR_MSG);
}

Draco *Draco::instance()
{
    if(NULL == m_instance){
        m_instance = new Draco();
    }
    return m_instance;
}

void Draco::refreshDevices()
{
    QtConcurrent::run([this]() {
        CLIENT_INSTANCE->syncDevices(getDevices());
    });
}

void Draco::refreshContacts()
{
    if(CLIENT_INSTANCE->isNunchukLoggedIn()){
        QtConcurrent::run([this]() {
            // Pending lists sync first (and as soon as each is fetched) so
            // sent/received requests show up without waiting on the general
            // contacts list, which is fetched and synced last.
            QList<DracoUser> contactsSent = getContactsSent();
            QThreadForwarder::instance()->forwardInQueuedConnection([contactsSent](){
                CLIENT_INSTANCE->syncContactsSent(contactsSent);
            });

            QList<DracoUser> contactsReceived = getContactsReceived();
            QThreadForwarder::instance()->forwardInQueuedConnection([contactsReceived](){
                CLIENT_INSTANCE->syncContactsReceived(contactsReceived);
            });

            QList<DracoUser> contacts = getContacts();
            DBG_INFO << "contacts size: " << contacts.size();
            QThreadForwarder::instance()->forwardInQueuedConnection([contacts](){
                CLIENT_INSTANCE->syncContacts(contacts);
            });
        });
    }
}

void Draco::checkAccountAvailability(const QString &email)
{
    DBG_INFO << email;
    QJsonObject data;
    data["username"] = email;
    data["type"] = "Email";
    int     reply_code      = -1;
    QString reply_msg    = "";

    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::ACCOUNT_AVAILABILITY], data, reply_code, reply_msg,
                                          QRest::GetRequestOptions(QRest::NetworkErrorPolicy::ShowToast,
                                                                   QRest::AuthenticationPolicy::Anonymous));
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code    = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            bool activated = data.value("activated").toBool();
            if(!activated){
                response_code = DRACO_CODE::ACCOUNT_NOT_ACTIVATED;
            }
            bool has_subscription = data.value("has_subscription").toBool();
            setIsSubscribed(has_subscription);
        }
        else if(response_code == DRACO_CODE::REQUIRED_VERIFICATION){
            requireCaptchaVerification([this, email]() {
                checkAccountAvailability(email);
            });
        }
        else {

        }
        // FIXME
        // else {
        //     AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        // }
        DBG_INFO << jsonObj;
        setEmailRequested(email);
        emit accountAvailabilityResult(reply_code, response_code, response_msg);
    }
}

bool Draco::getCurrencies(QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::GET_CURRENCIES], QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj;
        return true;
    }
    errormsg = reply_msg;
    return false;
}

void Draco::btcRates()
{
    QFunctionTime f(__PRETTY_FUNCTION__);
    QUrl url = QUrl::fromUserInput("https://api.nunchuk.io/v1/prices");
    QNetworkRequest requester_(url);
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    OurSharedPointer<QNetworkAccessManager> manager = m_rest->networkManager();
    if (manager.isNull()) {
        return;
    }
    QNetworkReplyPtr reply(manager->get(requester_));
    QEventLoop eventLoop;
    QObject::connect(reply.get(), &QNetworkReply::finished, &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        QByteArray response_data = reply->readAll();
        QJsonDocument json = QJsonDocument::fromJson(response_data);
        QJsonObject jsonObj = json.object();
        QJsonObject data = jsonObj["data"].toObject();
        QJsonObject prices = data["prices"].toObject();
        QJsonObject btc = prices["BTC"].toObject();
        double rates_double  = btc["USD"].toDouble();
        AppModel::instance()->setBtcRates(rates_double);
    }
}

void Draco::exchangeRates(const QString &currency)
{
    QFunctionTime f(__PRETTY_FUNCTION__);
    QUrl url = QUrl::fromUserInput("https://api.nunchuk.io/v1.1/forex/rates");
    QNetworkRequest requester_(url);
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    OurSharedPointer<QNetworkAccessManager> manager = m_rest->networkManager();
    if (manager.isNull()) {
        return;
    }
    QNetworkReplyPtr reply(manager->get(requester_));
    QEventLoop eventLoop;
    QObject::connect(reply.get(),   &QNetworkReply::finished,   &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        QByteArray response_data = reply->readAll();
        QJsonDocument json = QJsonDocument::fromJson(response_data);
        QJsonObject jsonObj = json.object();
        double rates_double  = jsonObj[currency].toDouble();
        AppModel::instance()->setExchangeRates(rates_double);
        AppSetting::instance()->updateUnit();
    }
}

void Draco::feeRates()
{
    QFunctionTime f(__PRETTY_FUNCTION__);
    int replyCode = -1;
    const QJsonObject feeRates = fetchFeeRates(AppSetting::instance()->primaryServer(), replyCode);
    applyFeeRates(feeRates, replyCode);
}

QJsonObject Draco::fetchFeeRates(int primaryServer, int &replyCode)
{
    QString cmd;
    switch (primaryServer) {
    case (int)AppSetting::Chain::TESTNET:
        cmd = "https://api.nunchuk.io/v1.1/fees/testnet/recommended";
        break;
    case (int)AppSetting::Chain::SIGNET:
        cmd = "https://api.nunchuk.io/v1.1/fees/signet/recommended";
        break;
    default:
        cmd = "https://api.nunchuk.io/v1.1/fees/recommended";
        break;
    }
    // Route through QRest::getSync like every other Draco endpoint, instead of
    // building the QNetworkRequest by hand — this is what actually attaches
    // the Authorization/device/app-version headers (see QRest::doGetSync).
    QString replyMessage;
    return m_rest->getSync(cmd, QJsonObject(), replyCode, replyMessage);
}

void Draco::applyFeeRates(const QJsonObject &feeRates, int replyCode)
{
    if (replyCode == DRACO_CODE::SUCCESSFULL) {
        DBG_INFO << feeRates;
        AppModel::instance()->setFastestFee(feeRates["fastestFee"].toInt());
        AppModel::instance()->setHalfHourFee(feeRates["halfHourFee"].toInt());
        AppModel::instance()->setHourFee(feeRates["hourFee"].toInt());
        AppModel::instance()->setMinFee(feeRates["minimumFee"].toInt());
        AppModel::instance()->setLasttimeCheckEstimatedFee(QDateTime::currentDateTime());
    }
}

void Draco::verifyNewDevice(const QString &pin)
{
    QJsonObject data;
    data["email"] = Uid();
    data["loginHalfToken"] = loginHalfToken();
    data["pin"] = pin;
    data["deviceId"] = deviceId();
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::VERIFY_NEW_DEVICE], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {
            QJsonObject dataObj = jsonObj["data"].toObject();
            setDeviceId(dataObj["deviceId"].toString());
            setDracoToken(dataObj["tokenId"].toString());
            setExpireSec(dataObj["expireInSeconds"].toInt());
            if (getMe()) {
                CLIENT_INSTANCE->setIsNewDevice(true);
            } else {
                setDracoToken("");
                response_code = -1;
                response_msg = "Unable to load your account information. Please try again.";
            }
        }
        else{
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        emit verifyNewDeviceResult(reply_code, response_code, response_msg);
    }
    else{
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        emit verifyNewDeviceResult(reply_code, -1, reply_msg);
    }
}

void Draco::resendVerifyNewDeviceCode()
{
    QJsonObject data;
    data["email"] = Uid();
    data["deviceId"] = deviceId();
    data["loginHalfToken"] = loginHalfToken();
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::RESEND_VERIFY_NEW_DEVICE_CODE], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        emit resendVerifyNewDeviceCodeResult(reply_code, response_code, response_msg);
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::inviteFriends(const QStringList& emails)
{
    if(emails.count() > 0){
        QJsonObject data;
        data["friendEmails"] = QJsonArray::fromStringList(emails);
        int     reply_code = -1;
        QString reply_msg  = "";
        QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::INVITE_FRIEND], data, reply_code, reply_msg);
        if(reply_code == DRACO_CODE::SUCCESSFULL){
            QJsonObject errorObj = jsonObj["error"].toObject();
            int response_code = errorObj["code"].toInt();
            QString response_msg = errorObj["message"].toString();
            emit resendVerifyNewDeviceCodeResult(reply_code, response_code, response_msg);
            if(response_code != DRACO_CODE::RESPONSE_OK){
                AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
}

void Draco::removeContact(const QString &contact_id)
{
    QJsonObject data;
    data["contact_id"] = contact_id;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->deleteSync(commands[Common::CMD_IDX::REMOVE_FRIEND], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::cancelFriendRequest(const QString &contact_id)
{
    QJsonObject data;
    data["contact_id"] = contact_id;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->deleteSync(commands[Common::CMD_IDX::CANCEL_REQUEST_FRIEND], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

QString Draco::deviceId() const
{
    return m_deviceId;
}

void Draco::setDeviceId(const QString &value)
{
    if(m_deviceId != value){
        m_deviceId = value;
        emit deviceIdChanged();
    }
}

QString Draco::loginHalfToken() const
{
    return m_loginHalfToken;
}

void Draco::setLoginHalfToken(const QString &value)
{
    if(m_loginHalfToken != value){
        m_loginHalfToken = value;
        emit loginHalfTokenChanged();
    }
}

QString Draco::chatId() const
{
    return m_ChatId;
}

void Draco::setChatId(const QString &value)
{
    if(m_ChatId != value){
        m_ChatId = value;
        emit chatIdChanged();
    }
}

void Draco::reset()
{
    setUid("");
    setPid("");
    setEmailRequested("");
    setExpireSec(0);
    setChatId("");
    setDracoToken("");
    setDeviceId("");
    setIsSubscribed(false);
}

int Draco::expireSec() const
{
    return m_expireSec;
}

void Draco::setExpireSec(int value)
{
    m_expireSec = value;
    emit expireSecChanged();
}

QString Draco::emailRequested() const
{
    return m_emailRequested;
}

void Draco::setEmailRequested(const QString &value)
{
    if(m_emailRequested != value){
        m_emailRequested = value;
        emit emailRequestedChanged();
    }
}

QString Draco::Uid() const
{
    return m_uid;
}

void Draco::setUid(const QString &currentUser)
{
    if(m_uid != currentUser){
        m_uid = currentUser;
        emit uidChanged();
    }
}

QString Draco::Pid() const
{
    return m_pid;
}

void Draco::setPid(const QString &pid)
{
    if(m_pid != pid){
        m_pid = pid;
        emit pidChanged();
    }
}

void Draco::createAccount(const QString& name, const QString& email)
{
    QJsonObject data;
    data["name"] = name;
    data["email"] =  email;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::CREATE_ACCOUNT], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        emit createAccountResult(reply_code, response_code, response_msg);
        if(response_code == DRACO_CODE::RESPONSE_OK){
            setUid(email);
            QJsonObject dataObj = jsonObj["data"].toObject();
            setDeviceId(dataObj["deviceId"].toString());
            setDracoToken(dataObj["tokenId"].toString());
            setExpireSec(dataObj["expireInSeconds"].toInt());
            setEmailRequested(email);
            QGuestMigration::instance()->markNewAccount(email);
        }
        else if(response_code == DRACO_CODE::REQUIRED_VERIFICATION){
            requireCaptchaVerification([this, name, email]() {
                createAccount(name, email);
            });
        }
        else{
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    else{
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        emit createAccountResult(reply_code, -1, reply_msg);
    }
}

void Draco::singin(const QString& email, const QString& password)
{
    setDracoToken("");
    QJsonObject data;
    data["email"] = email;
    data["password"] = password;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::SIGNIN], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        DBG_INFO << "sign-in response:" << response_code << response_msg;
        setUid(email);
        setPid(password);
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            setDeviceId(dataObj["deviceId"].toString());
            setDracoToken(dataObj["tokenId"].toString());
            setExpireSec(dataObj["expireInSeconds"].toInt());
            if (!getMe()) {
                setDracoToken("");
                response_code = -1;
                response_msg = "Unable to load your account information. Please try again.";
            }
        }
        else if(response_code == DRACO_CODE::LOGIN_NEW_DEVICE){
            QJsonObject detailsObj = errorObj["details"].toObject();
            setDeviceId(detailsObj["deviceId"].toString());
            setLoginHalfToken(detailsObj["halfToken"].toString());
        }
        else if(response_code == DRACO_CODE::REQUIRED_VERIFICATION){
            requireCaptchaVerification([this, email, password]() {
                singin(email, password);
            }, [this, reply_code]() {
                emit signinResult(reply_code, -1, "Verification was cancelled. Please try again.");
            });
        }
        else{
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        setEmailRequested(email);
        emit signinResult(reply_code, response_code, response_msg);
    }
    else{
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        emit signinResult(reply_code, -1, reply_msg);
    }
}

bool Draco::signout()
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    m_rest->postSync(commands[Common::CMD_IDX::SIGNOUT], data, reply_code, reply_msg);
    reset();
    AppModel::instance()->stopCheckAuthorize();
    return reply_code == DRACO_CODE::SUCCESSFULL;
}

void Draco::recoverPassword(const QString& email, const QString& forgotToken, const QString& newpassword)
{
    QJsonObject data;
    data["email"] = email;
    data["forgotPasswordToken"] = forgotToken;
    data["newPassword"] = newpassword;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::RECOVER_PASSWORD], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code    = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        emit recoverPasswordResult(reply_code, response_code, response_msg);
    }
    else{
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        emit recoverPasswordResult(reply_code, -1, reply_msg);
    }
}

void Draco::forgotPassword(const QString& email)
{
    QJsonObject data;
    data["email"] = email;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::FORGOT_PASSWORD], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        emit forgotPasswordResult(reply_code, response_code, response_msg);
        if(response_code == DRACO_CODE::RESPONSE_OK){
            setEmailRequested(email);
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    else{
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        emit forgotPasswordResult(reply_code, -1, reply_msg);
    }
}

void Draco::resendPassword(const QString &email)
{
    QJsonObject data;
    data["email"] = email;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::RESEND_PASSWORD], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::changePassword(const QString& oldpassword, const QString& newpassword)
{
    QJsonObject data;
    data["oldPassword"] = oldpassword;
    data["newPassword"] = newpassword;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::CHANGE_PASSWORD], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            setPid(newpassword);
            getMe();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        emit changePasswordResult(reply_code, response_code, response_msg);
    }
    else{
        AppModel::instance()->showToast(reply_code, reply_msg, EWARNING::WarningType::EXCEPTION_MSG);
        emit changePasswordResult(reply_code, -1, reply_msg);
    }
}

bool Draco::getMe()
{
    bool ret = false;
    int     reply_code = -1;
    QString reply_msg  = "";
    DracoUser user;
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::GET_ME], QJsonObject(), reply_code, reply_msg);
    DBG_INFO << jsonObj;
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject userObj = dataObj["user"].toObject();
            user.id          = userObj["id"].toString();
            user.name        = userObj["name"].toString();
            user.email       = userObj["email"].toString();
            user.gender      = userObj["gender"].toString();
            user.avatar      = userObj["avatar"].toString();
            user.status      = userObj["status"].toString();
            user.status_text = userObj["status_text"].toString();
            user.chat_id     = userObj["chat_id"].toString();
            user.username    = userObj["username"].toString();
            user.login_type  = userObj["login_type"].toString();
            setChatId(user.chat_id);
            if (user.login_type == "PRIMARY_KEY") {
                setUid(user.username);
            } else {
                setUid(user.email);
            }            
            setEmailRequested(user.email);

            if(!qUtils::strCompare(user.email, AppSetting::instance()->groupSetting())){
                AppSetting::instance()->setGroupSetting(user.email);
            }
            AppModel::instance()->startCheckAuthorize();
            CLIENT_INSTANCE->setIsNunchukLoggedIn(true);
            getUserSubscriptions();
            ret = true;
        }
        else if(response_code == DRACO_CODE::UNAUTHORIZED){
            if (CLIENT_INSTANCE->isNunchukLoggedIn()) {
                CLIENT_INSTANCE->requestSignout();
            } else {
                setDracoToken("");
                QMetaObject::invokeMethod(CLIENT_INSTANCE, []() {
                    CLIENT_INSTANCE->deleteStayLoggedInData();
                }, Qt::QueuedConnection);
            }
            AppModel::instance()->stopCheckAuthorize();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }

    CLIENT_INSTANCE->setMe(user);
    return ret;
}

void Draco::getMepKey(const QString &public_address)
{
    QString cmd = QString("%1%2").arg(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_PUBLIC_ADDRESS], public_address);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject userObj = dataObj["user"].toObject();
            setChatId(userObj["chat_id"].toString());
            DracoUser user;
            user.id          = userObj["id"].toString();
            user.name        = userObj["name"].toString();
            user.email       = userObj["email"].toString();
            user.gender      = userObj["gender"].toString();
            user.avatar      = userObj["avatar"].toString();
            user.status      = userObj["status"].toString();
            user.status_text = userObj["status_text"].toString();
            user.chat_id     = userObj["chat_id"].toString();
            user.username    = userObj["username"].toString();
            user.login_type  = userObj["login_type"].toString();
            if(!qUtils::strCompare(user.email, AppSetting::instance()->groupSetting())){
                AppSetting::instance()->setGroupSetting(user.email);
            }
            CLIENT_INSTANCE->setMe(user);
            AppModel::instance()->startCheckAuthorize();
            CLIENT_INSTANCE->setIsNunchukLoggedIn(true);
        }
        else if(response_code == DRACO_CODE::UNAUTHORIZED){
            CLIENT_INSTANCE->requestSignout();
            AppModel::instance()->stopCheckAuthorize();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

DracoUser Draco::search(const QString &email)
{
    DracoUser user;
    QJsonObject data;
    data["email"] = email;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::SEARCH_FRIEND], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject userObj = dataObj["user"].toObject();
            user.id = userObj["id"].toString();
            user.name = userObj["name"].toString();
            user.email = userObj["email"].toString();
            user.gender = userObj["gender"].toString();
            user.avatar = userObj["avatar"].toString();
            user.status = userObj["status"].toString();
            user.status_text = userObj["status_text"].toString();
            user.chat_id = userObj["chat_id"].toString();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return user;
}

QVariant Draco::requestFriends(const QVariant emails)
{
    QVariantMap ret;
    QStringList failed_emails;
    failed_emails.clear();
    ret.clear();
    ret["result"] = false;
    ret["failedEmails"] = failed_emails;
    QStringList inputs = emails.toStringList();
    if(inputs.count() <= 0){
        return QVariant::fromValue(ret);
    }
    QJsonObject data;
    data["emails"] = QJsonArray::fromStringList(inputs);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->putSync(commands[Common::CMD_IDX::REQUEST_FRIEND], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QStringList failed_emails = dataObj["failed_emails"].toVariant().toStringList();
            // Sync sent-list now (on this thread) so the UI shows the new
            // pending contact immediately, before the caller closes the popup.
            CLIENT_INSTANCE->syncContactsSent(getContactsSent());
            refreshContacts();
            ret["result"] = true;
            ret["failedEmails"] = failed_emails;
            return QVariant::fromValue(ret);
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return QVariant::fromValue(ret);
}

bool Draco::requestSingleFriend(const QString &email)
{
    bool ret = false;
    DracoUser user = search(email);
    if(user.id != ""){
        QJsonObject data;
        data["contact_id"] = user.id;
        int     reply_code = -1;
        QString reply_msg  = "";
        QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::REQUEST_FRIEND], data, reply_code, reply_msg);
        if(reply_code == DRACO_CODE::SUCCESSFULL){
            QJsonObject errorObj = jsonObj["error"].toObject();
            int response_code = errorObj["code"].toInt();
            QString response_msg = errorObj["message"].toString();
            if(response_code == DRACO_CODE::RESPONSE_OK){
                ret = true;
            }
            else {
                AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    return ret;
}

bool Draco::requestMutipleFriend(const QStringList &email, QStringList &failed_emails)
{
    if(email.count() > 0){
        QJsonObject data;
        data["emails"] = QJsonArray::fromStringList(email);
        int     reply_code = -1;
        QString reply_msg  = "";
        QJsonObject jsonObj = m_rest->putSync(commands[Common::CMD_IDX::REQUEST_FRIEND], data, reply_code, reply_msg);
        if(reply_code == DRACO_CODE::SUCCESSFULL){
            QJsonObject errorObj = jsonObj["error"].toObject();
            int response_code = errorObj["code"].toInt();
            QString response_msg = errorObj["message"].toString();
            if(response_code == DRACO_CODE::RESPONSE_OK){
                QJsonObject dataObj = jsonObj["data"].toObject();
                failed_emails = dataObj["failed_emails"].toVariant().toStringList();
                return true;
            }
            else {
                AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
        }
    }
    return false;
}

QList<DracoUser> Draco::getContacts()
{
    QList<DracoUser> contacts;
    contacts.clear();
    QJsonObject data;
    data["lastContactId"] = "0";
    data["count"] = 20;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::GET_FRIENDS_LIST], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray friends = dataObj["friends"].toArray();
            for (auto v : friends) {
                QJsonObject it = v.toObject();
                DracoUser user;
                user.id          = it["id"].toString();
                user.name        = it["name"].toString();
                user.email       = it["email"].toString();
                user.gender      = it["gender"].toString();
                user.avatar      = it["avatar"].toString();
                user.status      = it["status"].toString();
                user.status_text = it["status_text"].toString();
                user.chat_id     = it["chat_id"].toString();
                contacts.append(user);
            }
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return contacts;
}

QList<DracoUser> Draco::getContactsSent()
{
    QList<DracoUser> contacts;
    contacts.clear();

    QJsonObject data;
    data["lastContactId"] = "0";
    data["count"] = 20;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::GET_FRIENDS_SENT], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray friends = dataObj["users"].toArray();
            for (auto v : friends) {
                QJsonObject it = v.toObject();
                DracoUser user;
                user.id          = it["id"].toString();
                user.name        = it["name"].toString();
                user.email       = it["email"].toString();
                user.gender      = it["gender"].toString();
                user.avatar      = it["avatar"].toString();
                user.status      = it["status"].toString();
                user.status_text = it["status_text"].toString();
                user.chat_id     = it["chat_id"].toString();
                contacts.append(user);
            }
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return contacts;
}

QList<DracoUser> Draco::getContactsReceived()
{
    QList<DracoUser> contacts;
    contacts.clear();

    QJsonObject data;
    data["lastContactId"] = "0";
    data["count"] = 20;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::GET_FRIENDS_RECEIVED], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray friends = dataObj["users"].toArray();
            for (auto v : friends) {
                QJsonObject it = v.toObject();
                DracoUser user;
                user.id          = it["id"].toString();
                user.name        = it["name"].toString();
                user.email       = it["email"].toString();
                user.gender      = it["gender"].toString();
                user.avatar      = it["avatar"].toString();
                user.status      = it["status"].toString();
                user.status_text = it["status_text"].toString();
                user.chat_id     = it["chat_id"].toString();
                contacts.append(user);
            }
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return contacts;
}

QList<DracoUser> Draco::getRoomMembers(const QString &id)
{
    QList<DracoUser> members;
    members.clear();
    QString cmd = QString("%1/%2/members").arg(commands[Common::CMD_IDX::GET_ROOM_MEMBERS], id);
    QJsonObject data;
    data["lastContactId"] = "0";
    data["count"] = 20;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray friends = dataObj["users"].toArray();
            for (auto v : friends) {
                QJsonObject it = v.toObject();
                DracoUser user;
                user.id          = it["id"].toString();
                user.name        = it["name"].toString();
                user.email       = it["email"].toString();
                user.gender      = it["gender"].toString();
                user.avatar      = it["avatar"].toString();
                user.status      = it["status"].toString();
                user.status_text = it["status_text"].toString();
                user.chat_id     = it["chat_id"].toString();
                members.append(user);
            }
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return members;
}

QList<DracoDevice> Draco::getDevices()
{
    QList<DracoDevice> mDevices;
    mDevices.clear();
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::GET_DEVICES_LIST], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray devices = dataObj["devices"].toArray();
            QStringList ids;
            for (auto v : devices) {
                QJsonObject it = v.toObject();
                DracoDevice device;
                device.id          = it["id"].toString();
                QString names = it["name"].toString();
                QStringList _name = names.split("_");
                _name.removeOne("nunchuk-Desktop");
                QStringList listName;
                for(QString n: _name){
                    if(!listName.contains(n)){
                        listName.append(n);
                    }
                }
                device.name        = listName.join("_");
                device.lastIP      = it["lastIP"].toString();
                device.lastTs      = it["lastTs"].toString();
                if(CLIENT_INSTANCE->loginHandler()){
                    device.thisId = CLIENT_INSTANCE->loginHandler()->devicename().contains(device.name);
                }
                if(ids.contains(device.id) == false){
                    ids.append(device.id);
                    mDevices.append(device);
                }
            }
        }
        else {
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return mDevices;
}

void Draco::accecptFriendRequest(const QString &id)
{
    QJsonObject data;
    data["contact_id"] = id;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::ACCEPT_FRIEND_REQUEST], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::ignoreFriendRequest(const QString &id)
{
    QJsonObject data;
    data["contact_id"] = id;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->deleteSync(commands[Common::CMD_IDX::IGNORE_FRIEND_REQUEST], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

bool Draco::deleteCurrentUser()
{
    bool ret = false;
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->deleteSync(commands[Common::CMD_IDX::DELETE_ACCOUNT], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            ret = true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return ret;
}

bool Draco::sendDeleteConfirmation(const QString &code)
{
    bool ret = false;
    QJsonObject data;
    data["confirmation_code"] = code;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::DELETE_CONFIRM], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->stopCheckAuthorize();
            reset();
            AppModel::instance()->startRemoveAllWallets();
            ret = true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    else{
        if(reply_code == DRACO_CODE::SUCCESSFULL){
            AppModel::instance()->stopCheckAuthorize();
            reset();
            AppModel::instance()->startRemoveAllWallets();
            ret = true;
        }
    }
    return ret;
}

void Draco::setUserProfile(const QString &name, const QString &avartaPath)
{
    DracoUser user = CLIENT_INSTANCE->getMe();
    QJsonObject data;
    if(name != ""){
        data["name"] = name;
    }
    else {
        data["name"] = user.name;
    }
    if(avartaPath != ""){
        data["avatar_url"] = avartaPath;
    }
    else {
        data["avatar_url"] = user.avatar;
    }
    data["gender"] = user.gender;
    data["status_text"] = user.status_text;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::USER_PROFILE], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {
            getMe();
            emit updateProfileResult(reply_code,response_code,response_msg);
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::checkForUpdate()
{
    QString title = "";
    QString message = "";
    QString doItLaterCTALbl = "";
    QString downloadUrl = "";
    QString primaryCTALbl = "";
    int result = 0;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Common::CMD_IDX::CHECK_FOR_UPDATE], QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            bool isUpdateAvailable = dataObj["isUpdateAvailable"].toBool();
            bool isUpdateRequired = dataObj["isUpdateRequired"].toBool();
            doItLaterCTALbl = dataObj["btnCTA"].toString();
            message = dataObj["message"].toString();
            title = dataObj["title"].toString();
            downloadUrl = dataObj["downloadUrl"].toString();
            primaryCTALbl = dataObj["primaryCTA"].toString();
            if(isUpdateRequired){
                result = 2;
            }
            else if(isUpdateAvailable){
                result = 1;
            }
            emit startCheckForUpdate(result, title, message, doItLaterCTALbl,
                                     downloadUrl, primaryCTALbl);
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::signoutDeice(const QString &device_id)
{
    QJsonObject data;
    QJsonArray array;
    array.push_back(device_id);
    data["devices"] = array;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->deleteSync(commands[Common::CMD_IDX::DEVICE_SIGNOUT], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        emit loggedInDeviceChanged(reply_code,response_code,response_msg);
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::signoutAllDeices()
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->deleteSync(commands[Common::CMD_IDX::DEVICE_ALL_SIGNOUT], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        emit loggedInDeviceChanged(reply_code,response_code,response_msg);
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

void Draco::markAsCompromised(const QString &device_id)
{
    QJsonObject data;
    QJsonArray array;
    array.push_back(device_id);
    data["devices"] = array;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Common::CMD_IDX::DEVICE_MARK_COMPROMISED], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        emit loggedInDeviceChanged(reply_code,response_code,response_msg);
        if(response_code != DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
}

bool Draco::pkey_signup(const QString &address, const QString &username, const QString &signature)
{
    bool ret = false;
    QJsonObject data;
    data["address"] = address;
    data["username"] =  username;
    data["signature"] =  signature;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_SIGNUP], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        setUid(username);
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            setDeviceId(dataObj["deviceId"].toString());
            setDracoToken(dataObj["tokenId"].toString());
            setExpireSec(dataObj["expireInSeconds"].toInt());
            getMe();
            AppModel::instance()->setPrimaryKey(username);
            ret = true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
        emit signalpkey_signup(reply_code, response_code, response_msg);
    }
    DBG_INFO << "pkey_signup" << jsonObj;
    return ret;
}

bool Draco::pkey_signin(const QString &address, const QString &username, const QString &signature)
{
    bool ret = false;
    QJsonObject data;
    if(address != ""){
        data["address"] = address;
    }
    if(username != ""){
        data["username"] =  username;
    }
    data["signature"] =  signature;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_SIGNIN], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(reply_code == DRACO_CODE::SUCCESSFULL) {
            setUid(username);
            if(response_code == DRACO_CODE::RESPONSE_OK){
                ret = true;
                QJsonObject dataObj = jsonObj["data"].toObject();
                setDeviceId(dataObj["deviceId"].toString());
                setDracoToken(dataObj["tokenId"].toString());
                setExpireSec(dataObj["expireInSeconds"].toInt());
                getMe();
                AppModel::instance()->setPrimaryKey(username);
            }
            else if(response_code == DRACO_CODE::LOGIN_NEW_DEVICE){
                ret = true;
                QJsonObject detailsObj = errorObj["details"].toObject();
                setDeviceId(detailsObj["deviceId"].toString());
                setLoginHalfToken(detailsObj["halfToken"].toString());
            }
            else{
                AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG );
            }
        }
        emit signalpkey_signin(reply_code, response_code, response_msg);
    }
    return ret;
}

QString Draco::get_pkey_nonce(const QString &address,const QString &username)
{
    QJsonObject data;
    data["address"] = address;
    data["username"] =  username;
    QString ret = "";
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_NONCE], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            ret = dataObj["nonce"].toString();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return ret;
}

QString Draco::pkey_manual_nonce(const QString &address, const QString &username, const QString &nonce, const QString &type)
{
    QString ret = "";
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject data;
    if(address != ""){
        data["address"] = address;
    }
    if(username != ""){
        data["username"] =  username;
    }
    if(username != ""){
        data["nonce"] =  nonce;
    }
    QJsonObject jsonObj;
    if(type == "change_pkey"){
        QString cmd = QString("%1%2").arg(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_NONCE], "?type=change_pkey");
        jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    }else{
        jsonObj = m_rest->postSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_NONCE], data, reply_code, reply_msg);
    }
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            ret = dataObj["nonce"].toString();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return ret;
}

bool Draco::pkey_username_availability(const QString &username, QJsonObject &errorObj)
{
    QJsonObject data;
    data["username"] =  username;
    bool ret = false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_USERNAME], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            ret = true;
        }
        else if(response_code == DRACO_CODE::REQUIRED_VERIFICATION){
            // requireCaptchaVerification(); TBD Can emit trigge captcha and captcha verification result back to UI to handle
            ret = false;
        }
        else {
            ret = false;
            DBG_INFO << response_code << response_msg;
#if 0 // don't show error at here because some case don't allow show error (ex: when only check username availability)
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return ret;
}

bool Draco::pkey_username_availability(const QString &username)
{
    QJsonObject errorObj;
    return pkey_username_availability(username, errorObj);
}

bool Draco::pkey_delete_confirmation(const QString &signed_message)
{
    QJsonObject data;
    data["signed_message"] = signed_message;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_DELETE_CONFIRMTION], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            AppModel::instance()->stopCheckAuthorize();
            reset();
            AppModel::instance()->startRemoveAllWallets();
            return true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    else{
        reset();
        AppModel::instance()->stopCheckAuthorize();
        AppModel::instance()->startRemoveAllWallets();
        return true;
    }
    return false;
}

bool Draco::pkey_change_pkey(const QString &new_key, const QString &old_signed_message, const QString &new_signed_message)
{
    QJsonObject data;
    data["new_key"] = new_key;
    data["old_signed_message"] =  old_signed_message;
    data["new_signed_message"] =  new_signed_message;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[PrimaryKey::CMD_IDX::PRIMARY_KEY_CHANGE_KEY], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

bool Draco::stayLoggedIn() const
{
    return m_stayLoggedIn;
}

void Draco::setStayLoggedIn(bool value)
{
    if(m_stayLoggedIn != value){
        m_stayLoggedIn = value;
        emit stayLoggedInChanged();
    }
}

bool Draco::getUserSubscriptions()
{
    QJsonArray primarySubscriptions;
    QJsonArray secondarySubscriptions;
    bool primarySucceeded = false;
    bool secondarySucceeded = false;

    const int primaryServer = AppSetting::instance()->primaryServer();
    if (primaryServer == (int)nunchuk::Chain::TESTNET) {
        primarySucceeded = getUserSubscriptionsTestnet(primarySubscriptions);
    } else if (primaryServer == (int)nunchuk::Chain::MAIN) {
        primarySucceeded = getUserSubscriptionsMainnet(primarySubscriptions);
    } else {
        return CLIENT_INSTANCE->resolveSubscriptions({}, false);
    }

    if (primarySucceeded && CLIENT_INSTANCE->hasValidSubscriptions(primarySubscriptions)) {
        if (CLIENT_INSTANCE->resolveSubscriptions(primarySubscriptions, false)) {
            return true;
        }
    }

    if (primaryServer == (int)nunchuk::Chain::TESTNET) {
        secondarySucceeded = getUserSubscriptionsMainnet(secondarySubscriptions);
    } else {
        secondarySucceeded = getUserSubscriptionsTestnet(secondarySubscriptions);
    }

    QJsonArray aggregatedSubscriptions = primarySucceeded ? primarySubscriptions : QJsonArray();
    if (secondarySucceeded) {
        for (const QJsonValue &subscription : secondarySubscriptions) {
            aggregatedSubscriptions.append(subscription);
        }
    }

    return CLIENT_INSTANCE->resolveSubscriptions(aggregatedSubscriptions, primarySucceeded && secondarySucceeded);
}

bool Draco::getUserSubscriptionsMainnet(QJsonArray &subscriptions)
{
    subscriptions = {};
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Common::CMD_IDX::USER_SUBCRIPTIONS_STATUS];
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj["data"].toObject();
            subscriptions = data["subscriptions"].toArray();
            return true;
        }
    }
    return false;
}

bool Draco::getUserSubscriptionsTestnet(QJsonArray &subscriptions)
{
    subscriptions = {};
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Common::CMD_IDX::USER_SUBCRIPTIONS_STATUS_TESTNET];
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj["data"].toObject();
            subscriptions = data["subscriptions"].toArray();
            return true;
        }
    }
    return false;
}

bool Draco::getAssistedWallets(QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET];
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
#if 0 // NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::assistedWalletCreateTx(const QString &wallet_id, const QString &psbt, const QString &memo)
{
    QJsonObject data;
    data["psbt"] = psbt;
    data["note"] = memo;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_CREATE_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::assistedWalletUpdateTx(const QString &wallet_id, const QString &txid, const QString &memo)
{
    QJsonObject data;
    data["note"] = memo;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_UPDATE_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id).replace("{transaction_id}",txid);
    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
#if 0 // NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

QJsonObject Draco::assistedWalletSignTx(const QString &wallet_id, const QString &transaction_id, const QString &psbt, const QString &memo)
{
    QJsonObject data;
    data["psbt"] = psbt;
    data["note"] = memo;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_SIGN_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id).replace("{transaction_id}",transaction_id);
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
#if 0 // NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return QJsonObject();
}

bool Draco::assistedWalletCancelTx(const QString &wallet_id, const QString &transaction_id)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_CANCEL_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id).replace("{transaction_id}",transaction_id);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
#if 0 // NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::assistedWalletBatchRandomizeBroadcast(const QString &wallet_id, const QStringList &txids, int days, QString &errormsg)
{
    if (wallet_id.isEmpty() || txids.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_BATCH_RANDOMIZE_BROADCAST_TX];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonArray ids;
    for (const auto &id : txids) {
        ids.append(id);
    }
    QJsonObject data;
    data["transaction_ids"] = ids;
    data["days"] = qBound(1, days, 7);
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            return true;
        }
        errormsg = response_msg;
        return false;
    }
    errormsg = reply_msg;
    return false;
}

QJsonObject Draco::assistedWalletGetTx(const QString &wallet_id, const QString &transaction_id)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    cmd.replace("{transaction_id}",transaction_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return QJsonObject();
}

QJsonObject Draco::assistedWalletGetListTx(const QString &wallet_id)
{
    QJsonObject data;
    data["offset"] = "0";
    data["limit"] = "100";
    data["statuses"] = "PENDING_SIGNATURES,READY_TO_BROADCAST";
    data["types"] = "STANDARD,SCHEDULED,CLAIMING,ROLLOVER,RECURRING";
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_LIST_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return QJsonObject();
}

QJsonObject Draco::assistedWalletDeleteListTx(const QString &wallet_id, const int offset, const int limit)
{
    QJsonObject data;
    data["offset"] = QString("%1").arg(offset);
    data["limit"] = QString("%1").arg(limit);
    data["statuses"] = "CANCELED";
    data["types"] = "STANDARD,SCHEDULED,CLAIMING,ROLLOVER,RECURRING";
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_DELETE_LIST_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return QJsonObject();
}

void Draco::assistedSyncTx(const QString &wallet_id, const QString &transaction_id, const QString &psbt, const QString &note)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_SYNC_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    cmd.replace("{transaction_id}",transaction_id);

    QJsonObject data;
    data["psbt"] = psbt;
    data["note"] = note;

    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
        }
        else {
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
}

bool Draco::assistedRbfTx(const QString &wallet_id, const QString &transaction_id, const QString &psbt, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_RBF_TX];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    cmd.replace("{transaction_id}",transaction_id);

    QJsonObject data;
    data["psbt"] = psbt;

    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::assistedWalletGetListKey(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    data["statuses"] = "PENDING";
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_LIST_KEY], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj.value("data").toObject();
            return true;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::assistedWalletAddKey(const QString &request_id,
                                 const QJsonObject& data,
                                 QJsonObject &output)
{
    int reply_code = -1;
    QString reply_msg = "";
    QMap<QString, QString> paramsQuery;
    paramsQuery["request_id"] = request_id;

    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::ASSISTED_WALLET_ADD_KEY],
                                           paramsQuery, {}, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code    = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();

        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj.value("data").toObject();
            return true;
        } else {
            output = errorObj;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }

    return false;
}

bool Draco::assistedWalletRemoveId(const QString &request_id)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_REMOVE_ID];
    cmd.replace("{request_id}", request_id);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

QJsonObject Draco::assistedGetWalletConfig()
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_CONFIG], {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return {};
}

bool Draco::assistedWalletGetInfo(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_INFO];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::assistedWalletUpdate(const QString &wallet_id, const QString &name, const QString &description, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    if(name != ""){
        data["name"] = name;
    }
    if(description != ""){
        data["description"] = description;
    }

    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_UPDATE_NAME];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::assistedKeyUpdateName(const QString &fingerPrint, const QString &name, const QJsonObject& json)
{
    if (!CLIENT_INSTANCE->isNunchukLoggedIn()) {
        return false;
    }
    QJsonObject data;
    if (json.isEmpty()) {
        data["name"] = name;
    }
    else {
        data = json;
    }
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_KEY_UPDATE_NAME];
    cmd.replace("{xfp}", fingerPrint);
    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

bool Draco::assistedWalletGetTxNotes(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    data["offset"] = "0";
    data["limit"] = "10000";
    data["greater_than_time_millis"] = 0,
    data["statuses"] = "PENDING_CONFIRMATION,CONFIRMED,NETWORK_REJECTED";
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_LIST_TX_NOTES];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj.value("data").toObject();
            return true;
        }
        else {
            errormsg = response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DeleteAssistedWallet(const QString &wallet_id, const QStringList &signatures, const QString &passwordToken, const QString& secQuesToken, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject data;
    data["nonce"] = randomNonce();
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    if (!secQuesToken.isEmpty()) {
        params["Security-Question-token"] = secQuesToken;
    }
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_REMOVE_WALLET];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DeleteWalletRequiredSignatures(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_REMOVE_WALLET_REQUIRED_SIGNATURES];
    cmd.replace("{wallet_id_or_local_id}",wallet_id);
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::verifyPasswordToken(const QString& password, const int action, QString& string_token, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject data;
    data["password"] = password;
    QString command = QString("%1/%2").arg(commands[Common::CMD_IDX::VERIFY_PASSWORD_TOKEN]).arg(target_actions_command[action]);
    QJsonObject jsonObj = m_rest->postSync(command, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject token = dataObj["token"].toObject();
            // token["token"] using for lockdown
            string_token = token["token"].toString();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

QString Draco::randomNonce()
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::GET_RANDOM_NONCE], QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject nonceObj = dataObj["nonce"].toObject();
            return nonceObj["nonce"].toString();
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return "";
}

bool Draco::secQuesGet(QJsonObject& output, QString& errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::SEC_QUES_GET], QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::SecQuesUpdate(const QJsonObject &request_body,
                          const QStringList &signatures,
                          const QString &passwordToken,
                          const QString &secQuesToken,
                          const QString &confirmToken,
                          bool isDraft,
                          QJsonObject &output,
                          QString &errormsg)
{
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    if (!secQuesToken.isEmpty()) {
        params["Security-Question-token"] = secQuesToken;
    }
    if (!confirmToken.isEmpty()) {
        params["Confirmation-token"] = confirmToken;
    }
    QMap<QString, QString> paramsQuery;
    paramsQuery["draft"] = isDraft ? "true" : "false";
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->putSync(commands[Premium::CMD_IDX::SEC_QUES_UPDATE], paramsQuery, params, request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UpdateSecQuesRequiredSignatures(const QJsonObject& request_body,
                                            QJsonObject &output,
                                            QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::SEC_QUES_REQUIRED_SIGNATURES], request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::secQuesAnswer(const QJsonArray& answers,
                          QString& secQuesToken,
                          int &correct_answer,
                          QString& errormsg)
{
    QJsonObject data;
    data["questions_and_answers"] = answers;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::SEC_QUES_VERIFY_ANSWER], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject token = dataObj["token"].toObject();
            secQuesToken = token["token"].toString();
            correct_answer = token["correct_answers"].toInt();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::lockdownPeriods(QJsonArray& output, QString& errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::LOCKDOWN_GET_PERIOD], QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray periods = dataObj["periods"].toArray();
            output = periods;
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::lockdownRequiredSignatures(const QString &period_id,
                                       const QString &wallet_id,
                                       QJsonObject &output,
                                       QString& errormsg)
{
    QJsonObject data;
    data["period_id"] = period_id;
    data["wallet"] = wallet_id;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::LOCKDOWN_REQUIRED_SIGNATURES], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::lockdownByAnswerSecQues(const QString &passwordToken,
                                    const QString &secQuesToken,
                                    const QString &period_id,
                                    const QString &wallet_id,
                                    QString &until_time,
                                    QString &errormsg)
{
    QJsonObject body;
    body["period_id"] = period_id;
    body["wallet"] = wallet_id;
    QJsonObject data;
    data["nonce"] = randomNonce();
    data["body"] = body;

    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    params["Security-Question-token"] = secQuesToken;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::LOCKDOWN_SET_ANSWER_SECURITY_QUESTION], {}, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject resultObj = dataObj["period"].toObject();
            until_time = resultObj["display_name"].toString();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::lockdownBySignDummyTx(const QStringList &signatures,
                                  const QString &passwordToken,
                                  const QString &period_id,
                                  const QString &wallet_id,
                                  QString &until_time,
                                  QString &errormsg)
{

    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;

    QJsonObject body;
    body["period_id"] = period_id;
    body["wallet"] = wallet_id;
    QJsonObject data;
    data["nonce"] = randomNonce();
    data["body"] = body;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::LOCKDOWN_SET_SIGN_DUMMY_TX], {}, params, data, reply_code, reply_msg);
    qInfo() << jsonObj;
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonObject resultObj = dataObj["period"].toObject();
            until_time = resultObj["display_name"].toString();
            qInfo() << resultObj;
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysRequestRecoveryKey(const QString &xfpOrId,
                                       const QStringList &signatures,
                                       const QString &passwordToken,
                                       const QString &secQuesToken,
                                       const QString &confirmToken,
                                       const QJsonObject &body,
                                       QJsonObject &output,
                                       QString &errormsg)
{
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    if (!secQuesToken.isEmpty()) {
        params["Security-Question-token"] = secQuesToken;
    }
    if (!confirmToken.isEmpty()) {
        params["Confirmation-token"] = confirmToken;
    }
    QString cmd = commands[Premium::CMD_IDX::USER_KEYS_REQUEST_RECOVERY_KEY];
    cmd.replace("{key_id_or_xfp}", xfpOrId);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysRecoveryKey(const QString &xfpOrId,
                                const QStringList &signatures,
                                const QString &passwordToken,
                                const QString &secQuesToken,
                                QJsonObject &output,
                                QString &errormsg)
{
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    if (!secQuesToken.isEmpty()) {
        params["Security-Question-token"] = secQuesToken;
    }
    QString cmd = commands[Premium::CMD_IDX::USER_KEYS_RECOVERY_KEY];
    cmd.replace("{key_id_or_xfp}", xfpOrId);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysMarkRecoverStatus(const QString &xfpOrId,
                                      QJsonObject &output,
                                      QString &errormsg)
{
    QJsonObject data;
    data["status"] = "SUCCESS";
    QString cmd = commands[Premium::CMD_IDX::USER_KEYS_MARK_RECOVER_STATUS];
    cmd.replace("{key_id_or_xfp}", xfpOrId);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, {}, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysCalculateRequiredSignatures(const QString &xfpOrId,
                                                QJsonObject &output,
                                                QString &errormsg)
{
    QString cmd = commands[Premium::CMD_IDX::USER_KEYS_CALCULATE_REQUIRED_SIGNATURES];
    cmd.replace("{key_id_or_xfp}", xfpOrId);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, {}, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysGetListUserKey(const QString &passwordToken,
                                   QJsonArray &output,
                                   QString &errormsg)
{
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::USER_KEYS_GET_LIST_USER_KEYS], params, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toArray();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysGetUserKey(const QString &xfpOrId,
                               const QString &passwordToken,
                               QJsonObject &output,
                               QString &errormsg)
{
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    QString cmd = commands[Premium::CMD_IDX::USER_KEYS_RECOVERY_KEY];
    cmd.replace("{key_id_or_xfp}", xfpOrId);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysCreateUserCustomizedQuestion(const QString &question, QJsonObject &output, QString &errormsg)
{
    QJsonObject body;
    body["question"] = question;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::SEC_QUES_CREATE], {}, {}, body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UserKeysDownloadBackup(const QString &verify_token,
                                   const QString &xfpOrId,
                                   const QJsonArray& answers,
                                   QString& output,
                                   QString &errormsg)
{
    QJsonObject data;
    data["questions_and_answers"] = answers;
    QMap<QString, QString> params;
    params["Verify-token"] = verify_token;

    QString cmd = commands[Premium::CMD_IDX::USER_KEYS_DOWNLOAD_BACKUP];
    cmd.replace("{key_id_or_xfp}", xfpOrId);

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            output = dataObj["key_backup_base64"].toString();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::inheritanceDownloadBackup(const QString& magic,
    const QStringList &backup_passwords,
    QJsonObject &output)
{
    QJsonObject data;
    data["magic"] = magic;
    QJsonArray hashed_bps;
    for (QString bp : backup_passwords) {
        QString hashed_bp = qUtils::GetSHA256(qUtils::GetSHA256(bp));
        hashed_bps.push_back(hashed_bp);
    }
    data["hashed_bps"] = hashed_bps;
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_DOWNLOAD_BACKUP];
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
    }
    return false;
}

bool Draco::inheritanceClaimRequest(const QJsonObject& data,
    QJsonObject& output)
{
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_REQUEST];
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            output = dataObj["transaction"].toObject();
            return true;
        }
        else{
            AppModel::instance()->showToast(response_code, output["message"].toString(), EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    return false;
}

bool Draco::inheritanceClaimStatus(const QJsonObject& data,
    const QStringList& authos,
    QJsonObject& output)
{
    QMap<QString, QString> params;
    for (int i = 0; i < authos.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = authos.at(i);
    }
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_STATUS];
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        QString response_msg = output["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            return false;
        }
    }
    return false;
}

bool Draco::inheritanceClaimInit(const QString& magic,
    QJsonObject& output) {
    QJsonObject data;
    data["magic"] = magic;
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_INIT];
    int reply_code = -1;
    QString reply_msg = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        QString response_msg = output["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
    }
    return false;
}

bool Draco::inheritanceClaimDownloadWallet(const QJsonObject &body, QJsonObject &output) {
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_DOWNLOAD_WALLET];
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        QString response_msg = output["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
    }
    return false;
}

bool Draco::inheritanceClaimSigningChallenge(const QString& magic, QJsonObject &output) {
    QJsonObject data;
    data["magic"] = magic;
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_SIGNING_CHALLENGE];
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        QString response_msg = output["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
    }
    return false;
}

bool Draco::inheritanceCreateTx(const QJsonObject& data, const QStringList& authos, QJsonObject &output)
{
    QMap<QString, QString> params;
    for (int i = 0; i < authos.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = authos.at(i);
    }
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_CLAIM_CREATE_TX];
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        QString response_msg = output["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            return false;
        }
    }
    return false;
}

bool Draco::inheritanceCheck(const QString& magic, const QString& environment, QJsonObject& output)
{
    QJsonObject data;
    data["magic"] = magic;
    data["environment"] = environment;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::INHERITANCE_CHECK], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        QString response_msg = output["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        } else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

bool Draco::inheritanceGetPlan(const QString& wallet_id, const QString &group_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    data["wallet"] = wallet_id;
    data["group_id"] = group_id;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::INHERITANCE_GET_PLAN], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg << group_id;
            if(errormsg == "on") {
                // FIXME
                // Temporary check timing show toast
                AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            }
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::inheritancePlanCreate(const QStringList &signatures, const QJsonObject data, bool isDraft, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }

    QMap<QString, QString> paramsQuery;
//    paramsQuery["draft"] = isDraft ? "true" : "false";

    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::INHERITANCE_PLAN_CREATE], paramsQuery, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        } else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::inheritancePlanUpdate(const QString &passwordToken,
                                  const QString &secQuesToken,
                                  const QStringList &signatures,
                                  const QJsonObject data,
                                  bool isDraft,
                                  QJsonObject &output,
                                  QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    params["Security-Question-token"] = secQuesToken;

    QMap<QString, QString> paramsQuery;
    paramsQuery["draft"] = isDraft ? "true" : "false";

    QJsonObject jsonObj = m_rest->putSync(commands[Premium::CMD_IDX::INHERITANCE_PLAN_UPDATE], paramsQuery, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        } else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::inheritancePlanCancel(const QString &passwordToken,
                                  const QString &secQuesToken,
                                  const QStringList &signatures,
                                  const QJsonObject data,
                                  bool isDraft,
                                  QJsonObject &output,
                                  QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    params["Security-Question-token"] = secQuesToken;

    QMap<QString, QString> paramsQuery;
    paramsQuery["draft"] = isDraft ? "true" : "false";

    QJsonObject jsonObj = m_rest->deleteSync(commands[Premium::CMD_IDX::INHERITANCE_PLAN_CANCEL], paramsQuery, params, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::inheritanceFakeUpdate()
{
    QJsonObject data;
    data["activation_time_milis"] = 0;
    data["buffer_period_id"] = "5MINUTES";
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->putSync(commands[Premium::CMD_IDX::INHERITANCE_FAKE_UPDATE], data, reply_code, reply_msg);
    qInfo() << jsonObj;
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            DBG_INFO << "OK";
            return true;
        }
        else {
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

bool Draco::inheritancePlanRequiredSignatures(const QJsonObject &data, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::INHERITANCE_PLAN_REQUIRED_SIGNATURES], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        } else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

bool Draco::inheritancePlanBufferPeriod(QJsonArray& output, QString& errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->getSync(commands[Premium::CMD_IDX::INHERITANCE_PLAN_BUFFER_PERIODS], QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject dataObj = jsonObj["data"].toObject();
            QJsonArray periods = dataObj["periods"].toArray();
            output = periods;
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::InheritancePlanningRequestApprove(const QString &request_id, const QString &wallet_id, const QString &group_id, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> paramsQuery;
    paramsQuery["wallet"] = wallet_id;
    if (group_id == wallet_id) {
        paramsQuery["group_id"] = "";
    } else {
        paramsQuery["group_id"] = group_id;
    }
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_REQUEST_PLANING_APPROVE];
    cmd.replace("{request_id}", request_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, paramsQuery, {}, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::InheritancePlanningRequestDeny(const QString &request_id, const QString &wallet_id, const QString &group_id, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> paramsQuery;
    paramsQuery["wallet"] = wallet_id;
    if (group_id == wallet_id) {
        paramsQuery["group_id"] = "";
    } else {
        paramsQuery["group_id"] = group_id;
    }
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_REQUEST_PLANING_DENY];
    cmd.replace("{request_id}", request_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, paramsQuery, {}, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::inheritanceAssociateMagic(const QJsonObject& data, QJsonObject& output, QString& errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::INHERITANCE_ASSOCIATE_MAGIC];
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        output = jsonObj["error"].toObject();
        int response_code = output["code"].toInt();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = output["message"].toString();
            AppModel::instance()->showToast(response_code, errormsg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ServerKeysGet(const QString &id_or_xfp, const QString &derivation_path, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::SERVER_KEYS_GET];
    cmd.replace("{key_id_or_xfp}", id_or_xfp);
    QJsonObject data;
    data["derivation_path"] = derivation_path;

    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj["data"].toObject();
            output = data["key"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ServerKeysUpdate(const QString& passwordToken,
                             const QString& secQuesToken,
                             const QString& id_or_xfp,
                             const QString& derivation_path,
                             const QStringList& signatures,
                             const QJsonObject& request_body,
                             QJsonObject &output,
                             QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    params["Security-Question-token"] = secQuesToken;

    QMap<QString, QString> paramsQuery;
    paramsQuery["derivation_path"] = derivation_path;

    QString cmd = commands[Premium::CMD_IDX::SERVER_KEYS_UPDATE];
    cmd.replace("{key_id_or_xfp}", id_or_xfp);

    QJsonObject jsonObj = m_rest->putSync(cmd, paramsQuery, params, request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ServerKeysRequiredSignature(const QString &key_id_or_xfp,
                                        const QString &derivation_path,
                                        const QJsonObject& request_body,
                                        QJsonObject& output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::SERVER_KEYS_REQUIRED_SIGNATURES];
    cmd.replace("{key_id_or_xfp}", key_id_or_xfp);
    QMap<QString, QString> paramsQuery;
    paramsQuery["derivation_path"] = derivation_path;
    QJsonObject jsonObj = m_rest->postSync(cmd, paramsQuery, {}, request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::RequestConfirmationCode(const QString &action,
                                        const QJsonObject &requestBody,
                                        QJsonObject &output,
                                        QString &errormsg)
{


    QMap<QString, QString> paramsQuery;
    paramsQuery["action"] = action ;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::CONFIRMATION_CODE], paramsQuery, {}, requestBody, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::VerifyConfirmationCode(const QString &code_id,
                                   const QString &code,
                                   QJsonObject &output,
                                   QString &errormsg)
{
    QJsonObject data;
    data["code"] = code;
    QString cmd = commands[Premium::CMD_IDX::VERIFY_CONFIRMATION_CODE];
    cmd.replace("{code_id}", code_id);
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetAlerts(const QString wallet_id, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    const int size = 20;
    auto getAlerts = [&] (int index, QJsonArray &alert) -> bool {
        QJsonObject data;
        data["offset"] = QString("%1").arg(index); // Adjust offset
        data["limit"] = QString("%1").arg(size);  // Adjust limit

        int     reply_code = -1;
        QString reply_msg  = "";
        QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_ALERTS];
        cmd.replace("{wallet_id_or_local_id}", wallet_id);
        QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
        if(reply_code == DRACO_CODE::SUCCESSFULL){
            QJsonObject errorObj = jsonObj["error"].toObject();
            int response_code = errorObj["code"].toInt();
            QString response_msg = errorObj["message"].toString();
            if(response_code == DRACO_CODE::RESPONSE_OK){
                QJsonObject ret = jsonObj["data"].toObject();
                alert = ret["alerts"].toArray();
                return true;
            }
            else{
                errormsg = response_msg;
                DBG_INFO << response_code << response_msg;
                return false;
            }
        }
        errormsg = reply_msg;
        return false;
    };
    QJsonArray alerts;
    int index = 0;
    while (true) {
        QJsonArray alert {};
        bool ret = getAlerts(index, alert);
        if (ret == false) {
            return false;
        }
        if (alert.isEmpty()) {
            break;
        }
        for (const auto &item : alert) {
            alerts.append(item);
        }
        if (alert.size() < size) {
            break;
        }
        index += size;
    }
    output["alerts"] = alerts;
    return true;
}

bool Draco::GetAlertsCount(const QString wallet_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_ALERTS_COUNT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DismissAlert(const QString wallet_id, const QString alert_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_ALERTS_DISMISS];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{alert_id}", alert_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::MarkAlertAsRead(const QString wallet_id, const QString alert_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_ALERTS_READ];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{alert_id}", alert_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::HealthCheckForKey(const QString &wallet_id, const QString &xfp, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_HEALTHCHECK];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);

    data["nonce"] = randomNonce();
    data["body"] = QJsonObject();

    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetWalletHealthStatus(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_HEALTH];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);

    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetDummyTransaction(const QString &wallet_id, const QString &txid, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_DUMMY_TX];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{dummy_transaction_id}", txid);

    QJsonObject data;
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UpdateDummyTransaction(const QString &wallet_id, const QStringList &authorizations, const QString &txid, QJsonObject &output, QString &errormsg)
{
    QMap<QString, QString> params;
    for (int i = 0; i < authorizations.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = authorizations.at(i);
    }
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_UPDATE_DUMMY_TX];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{dummy_transaction_id}", txid);

    QJsonObject data;
    QJsonObject jsonObj = m_rest->putSync(cmd, {}, params, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::CancelDummyTransaction(const QString &wallet_id, const QString &txid, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_DUMMY_TX];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{dummy_transaction_id}", txid);

    QJsonObject data;
    QJsonObject jsonObj = m_rest->deleteSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::FinalizeDummyTransaction(const QString &wallet_id, const QString &txid, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_FINALIZE_DUMMY_TX];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{dummy_transaction_id}", txid);

    QJsonObject data;
    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetHistorySignerList(const QString &xfp, QJsonObject& output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_HEALTH_CHECK_HISTORY_GET];
    cmd.replace("{xfp}", xfp);

    QJsonObject jsonObj = m_rest->getSync(cmd, {}, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        } else {
            errormsg = response_msg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetCountryCodeList(QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::COUNTRY_CODE_LIST];

    QJsonObject jsonObj = m_rest->getSync(cmd, {}, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        response_msg = reply_msg;
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetHomeReminder(bool anonymous, QJsonObject &reminder, QString &errormsg)
{
    reminder = QJsonObject();
    errormsg.clear();

    int reply_code = -1;
    QString reply_msg;
    const QString cmd = commands[Premium::CMD_IDX::HOME_REMINDER_V2];
    QRest::GetRequestOptions requestOptions;
    requestOptions.networkErrorPolicy = QRest::NetworkErrorPolicy::Silent;
    requestOptions.authenticationPolicy = anonymous
                                              ? QRest::AuthenticationPolicy::Anonymous
                                              : QRest::AuthenticationPolicy::CurrentToken;
    requestOptions.verificationTokenPolicy = QRest::VerificationTokenPolicy::Exclude;
    const QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg, requestOptions);
    if (reply_code != DRACO_CODE::SUCCESSFULL) {
        errormsg = reply_msg.isEmpty() ? "Unable to get the home reminder." : reply_msg;
        DBG_WARN << "GetHomeReminder transport error:" << reply_code << errormsg;
        return false;
    }

    const QJsonValue errorValue = jsonObj.value("error");
    if (!errorValue.isUndefined() && !errorValue.isNull()) {
        if (!errorValue.isObject()) {
            errormsg = "Home reminder response contains an invalid error object.";
            DBG_WARN << errormsg;
            return false;
        }

        const QJsonObject errorObject = errorValue.toObject();
        const QJsonValue responseCodeValue = errorObject.value("code");
        if (!responseCodeValue.isUndefined() && !responseCodeValue.isDouble()) {
            errormsg = "Home reminder response contains an invalid error code.";
            DBG_WARN << errormsg;
            return false;
        }

        const int responseCode = responseCodeValue.toInt(DRACO_CODE::RESPONSE_OK);
        if (responseCode != DRACO_CODE::RESPONSE_OK) {
            errormsg = errorObject.value("message").toString().trimmed();
            if (errormsg.isEmpty()) {
                errormsg = "Unable to get the home reminder.";
            }
            DBG_WARN << "GetHomeReminder API error:" << responseCode << errormsg;
            return false;
        }
    }

    const QJsonValue dataValue = jsonObj.value("data");
    if (!dataValue.isObject()) {
        errormsg = "Home reminder response does not contain valid data.";
        DBG_WARN << errormsg;
        return false;
    }

    const QJsonValue reminderValue = dataValue.toObject().value("reminder");
    if (reminderValue.isUndefined() || reminderValue.isNull()) {
        return true;
    }
    if (!reminderValue.isObject()) {
        errormsg = "Home reminder response contains an invalid reminder.";
        DBG_WARN << errormsg;
        return false;
    }

    if (!normalizeHomeReminder(reminderValue.toObject(), reminder, errormsg)) {
        DBG_WARN << "GetHomeReminder parser error:" << errormsg;
        return false;
    }
    return true;
}

bool Draco::RequestOnboardingNoAdvisor(const QString &country_code, const QString &email, const QString &note, QString &errormsg)
{
    QJsonObject data;
    data["country_code"] = country_code;
    data["email"] = email;
    data["note"] = note;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::ONBOARDING_NO_ADVISOR], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {

            return true;
        }
        response_msg = reply_msg;
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetElectrumServers(QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Common::CMD_IDX::GET_ELECTRUM_SERVERS];

    QJsonObject jsonObj = m_rest->getSync(cmd, {}, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        response_msg = reply_msg;
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ChangeEmail(const QJsonObject &request_body,
                        const QStringList &signatures,
                        const QString &passwordToken,
                        const QString &secQuesToken,
                        const QString &confirmToken,
                        bool isDraft,
                        QJsonObject &output,
                        QString &errormsg)
{
    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }
    params["Verify-token"] = passwordToken;
    if (!secQuesToken.isEmpty()) {
        params["Security-Question-token"] = secQuesToken;
    }
    if (!confirmToken.isEmpty()) {
        params["Confirmation-token"] = confirmToken;
    }
    QMap<QString, QString> paramsQuery;
    paramsQuery["draft"] = isDraft ? "true" : "false";
    DBG_INFO << request_body;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::CHANGING_EMAIL], paramsQuery, params, request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::CalculateRequireSignaturesForChangingEmail(const QString &new_email, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    data["new_email"] = new_email;
    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::CALCULATE_REQUIRED_SIGNATURES_FOR_CHANGING_EMAIL], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}


bool Draco::GetKeyHealthReminder(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_KEY_HEALTH_REMINDER];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);

    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::AddOrUpdateKeyHealthReminder(const QString &wallet_id, const QJsonObject &request_body, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_ADD_OR_UPDATE_KEY_HEALTH_REMINDER];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->putSync(cmd, request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DeleteKeyHealthReminder(const QString &wallet_id, const QStringList &xfps, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_DELETE_KEY_HEALTH_REMINDER];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QMap<QString, QString> paramsQuery;
    for (int i = 0; i < xfps.count(); i++) {
        paramsQuery.insert("xfps", xfps.at(i));
    }
    QJsonObject jsonObj = m_rest->deleteSync(cmd, paramsQuery, {}, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::SkipKeyHealthReminder(const QString &wallet_id, const QString &xfp, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_SKIP_KEY_HEALTH_REMINDER];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ConfigureWalletReplacement(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_CONFIGURE_WALLET_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->putSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::InitiateKeyReplacement(const QString &wallet_id, const QString &xfp, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_INITIATE_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::CancelKeyReplacement(const QString &wallet_id, const QString &xfp, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_CANCEL_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ReplaceKey(const QString &wallet_id, const QString &xfp, const QString& passwordToken, const QJsonObject& request_body, QJsonObject &output)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_REPLACE_KEY];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);
    QJsonObject jsonObj = m_rest->postSync(cmd, {} , params, request_body, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            output = errorObj;
            return false;
        }
    }
    return false;
}

bool Draco::FinalizeKeyReplacement(const QString &wallet_id, const QString& passwordToken, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_FINALIZE_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetKeyReplacementStatus(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_STATUS_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        response_msg = reply_msg;
        errormsg = reply_msg;
    }
    return false;
}

bool Draco::ResetKeyReplacement(const QString &wallet_id, const QString& passwordToken, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty()) return false;
    int     reply_code = -1;
    QString reply_msg  = "";
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_RESET_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, params, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        errormsg = response_msg;
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::VerifyKeyReplacement(const QString &wallet_id, const QString &xfp, const QString& verification_method, const QString& type, const QString& key_checksum, const QString& passwordToken, QJsonObject& result, const QJsonObject &key)
{
    if (wallet_id.isEmpty() || xfp.isEmpty()) return false;

    QJsonObject data;
    // BUGFIX: verification_method ("SEED_PHRASE"/"ENCRYPTED_BACKUP") only means something for an
    // off-chain claim_options key; omit it for on-chain callers (old behavior) instead of always
    // sending "SEED_PHRASE", which made the backend wrongly validate MINISCRIPT keys as off-chain.
    if (!verification_method.isEmpty()) {
        data["verification_method"] = verification_method;
    }
    data["verification_type"] = type;
    if (!key_checksum.isEmpty()) {
        data["key_checksum"] = key_checksum;
    }
    if (!key.isEmpty()) {
        data["key"] = key;
    }
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_VERIFY_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);

    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            result = jsonObj["data"].toObject();
            return true;
        } else {
            result = errorObj;
            return false;
        }
    }
    return false;
}

bool Draco::SetClaimOptionsKeyReplacement(const QString &wallet_id, const QString &xfp, const QStringList &claim_options, const QString &passwordToken, QJsonObject &output, QString &errormsg)
{
    if (wallet_id.isEmpty() || xfp.isEmpty()) return false;

    QJsonObject data;
    data["claim_options"] = QJsonArray::fromStringList(claim_options);
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_SET_CLAIM_OPTIONS];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);

    QJsonObject jsonObj = m_rest->putSync(cmd, {}, params, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        } else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::RemoveKeyReplacement(const QString &wallet_id, const QString &xfp, const QString& passwordToken, QJsonObject& result) {
    if (wallet_id.isEmpty() || xfp.isEmpty()) return false;

    int reply_code = -1;
    QString reply_msg = "";
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_REMOVE_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);

    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            result = jsonObj["data"].toObject();
            return true;
        } else {
            result = errorObj;
            return false;
        }
    }
    return false;
}

bool Draco::GetSavedAddress(QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_GET_SAVED_ADDRESSES];

    QJsonObject criteria;
    criteria["offset"]  = 0;
    criteria["limit"]   = 0;

    QJsonObject data;
    data["criteria"] = criteria;
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::AddOrUpdateSavedAddress(const QString &label, const QString &address, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_ADD_SAVED_ADDRESS];

    QJsonObject data;
    data["label"]   = label;
    data["address"] = address;

    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            DBG_INFO << output;
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << errormsg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DeleteSavedAddress(const QString &label, const QString &address, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_DELETE_SAVED_ADDRESS];
    cmd.replace("{address}", address);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            DBG_INFO << output;
            return true;
        }
        errormsg = response_msg;
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::SignDummyTransactionToSignIn(const QString &dummy_transaction_id, const QStringList& signatures, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";

    QMap<QString, QString> params;
    for (int i = 0; i < signatures.count(); i++) {
        params[QString("AuthorizationX-%1").arg(i+1)] = signatures.at(i);
    }

    QString cmd = commands[Premium::CMD_IDX::SIGN_DUMMY_TRANSACTION_TO_SIGN_IN];
    cmd.replace("{dummy_transaction_id}", dummy_transaction_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, {}, params, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::SignInUsingXPUBorWallet(const QString &bsms, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    data["data"] = bsms;

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(commands[Premium::CMD_IDX::SIGN_IN_USING_XPUB_WALLET], data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetCoinControl(const QString &wallet_id, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_COINCONTROL_GET];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject data;
    QJsonObject jsonObj = m_rest->getSync(cmd, {}, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            DBG_INFO << output;
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << errormsg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::UpdateCoinControl(const QString &wallet_id, const QString &data, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_COINCONTROL_UPDATE];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    // Post with data
    QJsonObject body;
    body["data"] = data;
    QJsonObject jsonObj = m_rest->postSync(cmd, body, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();

        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            DBG_INFO << output;
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << errormsg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::isSubscribed() const
{
    return m_isSubscribed;
}

void Draco::setIsSubscribed(bool newIsSubscribed)
{
    if (m_isSubscribed == newIsSubscribed)
        return;
    m_isSubscribed = newIsSubscribed;
    emit isSubscribedChanged();
}

bool Draco::DraftWalletMarkAnAlertAsRead(const QString alert_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_MARK_ALERT_AS_READ];
    cmd.replace("{alert_id}", alert_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletDismissAnAlert(const QString alert_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_DISMISS_ALERT];
    cmd.replace("{alert_id}", alert_id);

    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletGetAlerts(QJsonObject &output, QString &errormsg)
{
    const int size = 20;
    auto getAlerts = [&] (int index, QJsonArray &alert) -> bool {
        QJsonObject data;
        data["offset"] = QString("%1").arg(index); // Adjust offset
        data["limit"] = QString("%1").arg(size);  // Adjust limit

        int     reply_code = -1;
        QString reply_msg  = "";
        QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_GET_ALERTS];
        QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
        if(reply_code == DRACO_CODE::SUCCESSFULL){
            QJsonObject errorObj = jsonObj["error"].toObject();
            int response_code = errorObj["code"].toInt();
            QString response_msg = errorObj["message"].toString();
            if(response_code == DRACO_CODE::RESPONSE_OK){
                QJsonObject ret = jsonObj["data"].toObject();
                alert = ret["alerts"].toArray();
                return true;
            }
            else{
                errormsg = response_msg;
                DBG_INFO << response_code << response_msg;
                return false;
            }
        }
        errormsg = reply_msg;
        return false;
    };
    QJsonArray alerts;
    int index = 0;
    while (true) {
        QJsonArray alert {};
        bool ret = getAlerts(index, alert);
        if (ret == false) {
            return false;
        }
        if (alert.isEmpty()) {
            break;
        }
        for (const auto &item : alert) {
            alerts.append(item);
        }
        if (alert.size() < size) {
            break;
        }
        index += size;
    }
    output["alerts"] = alerts;
    return true;
}

bool Draco::DraftWalletGetAlertsCount(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_GET_TOTAL_ALERTS];
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletSetServerKey(const QString &server_key_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    data["server_key_id"] = server_key_id;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_SET_SERVER_KEY];
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletRequestAddKey(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    QJsonArray tags;
    tags.append("INHERITANCE");
    data["tags"] = tags;
    data["key_index"] = 0;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_GET_REQUEST_ADD_KEY];
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletPushRequestAddKey(const QString &request_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    QJsonArray tags;
    tags.append("INHERITANCE");
    data["tags"] = tags;
    data["key_index"] = 0;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_PUSH_REQUEST_ADD_KEY];
    cmd.replace("{request_id}", request_id);
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletInit(int m, int n, bool required_server_key, bool allow_inheritance, QJsonObject &output, QString &errormsg)
{
    QJsonObject wallet_config;
    wallet_config["m"] = m;
    wallet_config["n"] = n;
    wallet_config["required_server_key"] = required_server_key;
    wallet_config["allow_inheritance"] = allow_inheritance;
    QJsonObject data;
    data["wallet_config"] = wallet_config;

    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_INIT];
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletGetStatusOfARequestAddKey(const QString &request_id, QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_GET_REQUEST_ADD_KEY];
    cmd.replace("{request_id}", request_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletGetCurrent(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_GET_CURRENT];
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
#if 0
            // AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletResetCurrent(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_RESET_CURRENT];
    QJsonObject jsonObj = m_rest->deleteSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ReplacementDownloadBackupFile(const QString& wallet_id, const QString& xfp, const QString& passwordToken, QJsonObject& output, QString& errormsg)
{
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;

    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_DOWNLOAD_BACKUP_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    cmd.replace("{xfp}", xfp);

    QJsonObject jsonObj = m_rest->postSync(cmd,{}, params, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ReplacementUploadBackupFile(const QString& wallet_id, const QString& passwordToken, const QMap<QString, QVariant>& requestBody, QJsonObject& output, QString& errormsg)
{
    QMap<QString, QString> params;
    params["Verify-token"] = passwordToken;

    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_UPLOAD_BACKUP_KEY_REPLACEMENT];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->postMultiPartSync(cmd,{}, params, requestBody, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            DBG_INFO << jsonObj;
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletDownloadBackupFile(const QString& xfp, QJsonObject& output, QString& errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_DOWNLOAD_BACKUP];
    cmd.replace("{xfp}", xfp);

    QJsonObject jsonObj = m_rest->postSync(cmd, {}, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletUploadBackupFile(const QMap<QString, QVariant>& requestBody, QJsonObject& output, QString& errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_UPLOAD_BACKUP];

    QJsonObject jsonObj = m_rest->postMultiPartSync(cmd, requestBody, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::DraftWalletSignerVerify(const QString& xfp, const QString& verification_method, const QString& type, const QString& key_checksum, QString& errormsg, const QJsonObject &key)
{
    QJsonObject data;
    // BUGFIX: see VerifyKeyReplacement() above - omit for on-chain (empty) callers.
    if (!verification_method.isEmpty()) {
        data["verification_method"] = verification_method;
    }
    data["verification_type"] = type;
    if (!key_checksum.isEmpty()) {
        data["key_checksum"] = key_checksum;
    }
    if (!key.isEmpty()) {
        data["key"] = key;
    }
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_VERIFY];
    cmd.replace("{xfp}", xfp);

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK) {
            QJsonObject dataObj = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    return false;
}

bool Draco::DraftWalletSetClaimOptions(const QString& xfp, const QStringList& claim_options, QJsonObject& output, QString& errormsg)
{
    QJsonObject data;
    data["claim_options"] = QJsonArray::fromStringList(claim_options);
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_SET_CLAIM_OPTIONS];
    cmd.replace("{xfp}", xfp);

    int     reply_code = -1;
    QString reply_msg  = "";
    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        } else {
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetTaprootSupportedSigners(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Common::CMD_IDX::TAPROOT_SUPPORTED_SIGNERS];
    static constexpr int TAPROOT_SUPPORTED_TIMEOUT_MS = 10 * 1000;
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg,
                                          QRest::GetRequestOptions(QRest::NetworkErrorPolicy::ShowToast,
                                                                   QRest::AuthenticationPolicy::CurrentToken,
                                                                   QRest::VerificationTokenPolicy::Include,
                                                                   TAPROOT_SUPPORTED_TIMEOUT_MS));
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

void Draco::RefreshTaprootSupportedAsync()
{
    if(m_taprootRefreshing.exchange(true)){
        return;
    }
    QtConcurrent::run([this]() {
        QJsonObject data;
        QString     error_msg = "";
        if(GetTaprootSupportedSigners(data, error_msg)){
            QMutexLocker locker(&m_taprootMutex);
            m_taproot_support_types = data["supported_signers"].toArray();
        }
        m_taprootRefreshing = false;
    });
}

QJsonArray Draco::GetTaprootSupportedLocal() const
{
    QMutexLocker locker(&m_taprootMutex);
    return m_taproot_support_types;
}

QJsonArray Draco::GetTaprootSupportedCached(bool reset)
{
    {
        QMutexLocker locker(&m_taprootMutex);
        if(reset){
            m_taproot_support_types = {};
        }
        if(!m_taproot_support_types.isEmpty()){
            return m_taproot_support_types;
        }
    }
    QJsonObject data;
    QString     error_msg = "";
    const bool get_result = GetTaprootSupportedSigners(data, error_msg);
    QMutexLocker locker(&m_taprootMutex);
    if(get_result){
        m_taproot_support_types = data["supported_signers"].toArray();
    }
    return m_taproot_support_types;
}

void Draco::requestAppleSigin()
{
    if (m_federatedSigninBusy) {
        if (m_federatedSigninProvider == QStringLiteral("Apple")) {
            return;
        }
        cancelFederatedSignin();
    }
    if (m_Google) {
        m_Google->cancelSignin(false);
    }
    if(m_Apple){
        setFederatedSigninState(true, QStringLiteral("Apple"));
        m_Apple->startSignin();
    }
}

void Draco::requestGoogleSigin()
{
    if (m_federatedSigninBusy) {
        if (m_federatedSigninProvider == QStringLiteral("Google")) {
            return;
        }
        cancelFederatedSignin();
    }
    if (m_Apple) {
        m_Apple->cancelSignin(false);
    }
    if(m_Google){
        setFederatedSigninState(true, QStringLiteral("Google"));
        m_Google->startSignin();
    }
}

void Draco::cancelFederatedSignin()
{
    if (m_Apple) {
        m_Apple->cancelSignin(false);
    }
    if (m_Google) {
        m_Google->cancelSignin(false);
    }
    setFederatedSigninState(false);
}

bool Draco::ElectrumGetPublicServers(QJsonObject &output, QString &errormsg)
{
    QFunctionTime f(__PRETTY_FUNCTION__);
    QUrl url = QUrl::fromUserInput("https://api.nunchuk.io/v1.1/app/electrum");
    QNetworkRequest requester_(url);
    requester_.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    OurSharedPointer<QNetworkAccessManager> manager = m_rest->networkManager();
    if (manager.isNull()) {
        return false;
    }
    QNetworkReplyPtr reply(manager->get(requester_));
    QEventLoop eventLoop;
    QObject::connect(reply.get(), &QNetworkReply::finished, &eventLoop, &QEventLoop::quit);
    eventLoop.exec();
    if (reply->error() == QNetworkReply::NoError) {
        QByteArray response_data = reply->readAll();
        QJsonDocument json = QJsonDocument::fromJson(response_data);
        output = json["data"].toObject();
    }
    return true;
}

bool Draco::ElectrumGetPaidServers(QJsonObject &output, QString &errormsg)
{
    QFunctionTime f(__PRETTY_FUNCTION__);
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = "https://api.nunchuk.io/v1.1/app/electrum";
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::changeAvatar(const QString &filePath, QString &errormsg)
{
    QString url = "https://your-api-domain.com/v1.1/user/me/change-avatar"; // Sửa lại nếu cần

    QFile *file = new QFile(filePath);
    if (!file->open(QIODevice::ReadOnly)) {
        errormsg = "Cannot open file";
        delete file;
        return false;
    }

    QFileInfo fileInfo(filePath);
    QString fileName = fileInfo.fileName();
    QString mimeType = QMimeDatabase().mimeTypeForFile(fileInfo).name();

    QHttpPart imagePart;
    imagePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                        QVariant(QString("form-data; name=\"avatar\"; filename=\"%1\"").arg(fileName)));
    imagePart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant(mimeType));
    imagePart.setBodyDevice(file);

    QHttpMultiPart *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    multiPart->append(imagePart);

    QNetworkRequest request(QUrl::fromUserInput(url));
    request.setRawHeader("Authorization", QString("Bearer %1").arg(dracoToken()).toUtf8());
    request.setRawHeader("Connection", "keep-alive");
    request.setRawHeader("x-nc-device-id", machineUniqueId());
    request.setRawHeader("x-nc-app-version", qApp->applicationVersion().toUtf8());
    request.setRawHeader("x-nc-device-class", "Desktop");
    request.setRawHeader("x-nc-os-name", QSysInfo::productType().toUtf8());

    OurSharedPointer<QNetworkAccessManager> manager = m_rest->networkManager();
    if (manager.isNull()) {
        errormsg = "Invalid network manager.";
        return false;
    }

    QScopedPointer<QNetworkReply> reply(manager->post(request, multiPart));
    multiPart->setParent(reply.data());

    QEventLoop loop;
    QObject::connect(reply.data(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();

    if (reply->error() != QNetworkReply::NoError) {
        errormsg = reply->errorString();
        return false;
    }

    int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpCode >= 200 && httpCode < 300) {
        return true;
    }
    else {
        errormsg = QString("HTTP %1").arg(httpCode);
        return false;
    }
}

bool Draco::removeAvatar(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Common::CMD_IDX::REMOVE_AVATAR];
    QJsonObject jsonObj = m_rest->deleteSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            emit updateProfileResult(reply_code,response_code,response_msg);
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::GetWalletSetupConfig(QJsonObject &output, QString &errormsg)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CONFIG_WALLET_SETUP];
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            // TBD
            return true;
        }
        else{
            errormsg = response_msg;
            // AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}


static bool parseDraftPolicyReply(const QJsonObject &jsonObj, int reply_code, const QString &reply_msg, QJsonObject &output, QString &errormsg)
{
    if (reply_code != DRACO_CODE::SUCCESSFULL) {
        errormsg = reply_msg;
        return false;
    }
    QJsonObject errorObj = jsonObj["error"].toObject();
    int response_code = errorObj["code"].toInt();
    if (response_code == DRACO_CODE::RESPONSE_OK) {
        output = jsonObj["data"].toObject();
        return true;
    }
    errormsg = errorObj["message"].toString();
    output = QJsonObject{{"error", errorObj}};
    AppModel::instance()->showToast(response_code, errormsg, EWARNING::WarningType::EXCEPTION_MSG);
    return false;
}

bool Draco::DraftWalletUpdatePrimary(const QJsonObject &request_body, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_PRIMARY];
    QJsonObject jsonObj = m_rest->putSync(cmd, request_body, reply_code, reply_msg);
    return parseDraftPolicyReply(jsonObj, reply_code, reply_msg, output, errormsg);
}

bool Draco::DraftWalletResetPrimary(QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_PRIMARY];
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, reply_code, reply_msg);
    return parseDraftPolicyReply(jsonObj, reply_code, reply_msg, output, errormsg);
}

bool Draco::DraftWalletAddFallback(const QJsonObject &request_body, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_FALLBACKS];
    QJsonObject jsonObj = m_rest->postSync(cmd, request_body, reply_code, reply_msg);
    return parseDraftPolicyReply(jsonObj, reply_code, reply_msg, output, errormsg);
}

bool Draco::DraftWalletUpdateFallback(int fallback_index, const QJsonObject &request_body, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_FALLBACK_INDEX];
    cmd.replace("{fallback_index}", QString::number(fallback_index));
    QJsonObject jsonObj = m_rest->putSync(cmd, request_body, reply_code, reply_msg);
    return parseDraftPolicyReply(jsonObj, reply_code, reply_msg, output, errormsg);
}

bool Draco::DraftWalletRemoveFallback(int fallback_index, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_FALLBACK_INDEX];
    cmd.replace("{fallback_index}", QString::number(fallback_index));
    QJsonObject jsonObj = m_rest->deleteSync(cmd, {}, reply_code, reply_msg);
    return parseDraftPolicyReply(jsonObj, reply_code, reply_msg, output, errormsg);
}

bool Draco::DraftWalletUpdateTimelock(const QJsonObject& request_body, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::DRAFT_WALLET_TIMELOCK];
    QJsonObject jsonObj = m_rest->putSync(cmd, request_body, reply_code, reply_msg);
    DBG_INFO << request_body << jsonObj;
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            errormsg = response_msg;
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::walletChangeTimelock(const QString &wallet_id, const QJsonObject& request_body, const QString &verify_token, QJsonObject &output)
{
    QMap<QString, QString> params;
    params["Verify-token"] = verify_token;
    // TOken using action TARGET_ACTION::REPLACE_KEY

    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::ASSISTED_WALLET_REPLACEMENT_TIMELOCK];
    cmd.replace("{wallet_id_or_local_id}", wallet_id);

    QJsonObject jsonObj = m_rest->postSync(cmd, {}, params, request_body, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else{
            output = errorObj;
            return false;
        }
    }
    return false;
}

bool Draco::ClaimingWalletGet(const QString &local_id, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_GET_BY_ID];
    cmd.replace("{local_id}", local_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        errormsg = response_msg;
    } else {
        errormsg = reply_msg;
    }
    return false;
}

bool Draco::ClaimingWalletUpdate(const QString &local_id, const QString &name, const QString &description, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_UPDATE_BY_ID];
    cmd.replace("{local_id}", local_id);

    QJsonObject data;
    if(name != ""){
        data["name"] = name;
    }
    if(description != ""){
        data["description"] = description;
    }
    QJsonObject jsonObj = m_rest->putSync(cmd, data, reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        errormsg = response_msg;
    } else {
        errormsg = reply_msg;
    }
    return false;
}

bool Draco::ClaimingWalletDelete(const QString &local_id, QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_DELETE_BY_ID];
    cmd.replace("{local_id}", local_id);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, QJsonObject(), reply_code, reply_msg, false);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        errormsg = response_msg;
    } else {
        QString body_msg = jsonObj["error"].toObject()["message"].toString();
        errormsg = body_msg.isEmpty() ? reply_msg : body_msg;
        DBG_INFO << "ClaimingWalletDelete failed:" << local_id << reply_code << errormsg;
    }
    return false;
}

bool Draco::ClaimingWalletList(QJsonObject &output, QString &errormsg)
{
    int reply_code = -1;
    QString reply_msg = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_LIST];
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if (reply_code == DRACO_CODE::SUCCESSFULL) {
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if (response_code == DRACO_CODE::RESPONSE_OK) {
            output = jsonObj["data"].toObject();
            return true;
        }
        errormsg = response_msg;
    } else {
        errormsg = reply_msg;
    }
    return false;
}

QJsonObject Draco::ClaimingWalletTransactionGetList(const QString &wallet_id)
{
    QJsonObject data;
    data["offset"] = "0";
    data["limit"] = "100";
    data["statuses"] = "PENDING_SIGNATURES,READY_TO_BROADCAST";
    data["types"] = "STANDARD,SCHEDULED,CLAIMING,ROLLOVER,RECURRING";
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_TX_GET_LIST];
    cmd.replace("{local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return QJsonObject();
}

QJsonObject Draco::ClaimingWalletTransactionGetOne(const QString &wallet_id, const QString &transaction_id)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_TX_GET_ONE];
    cmd.replace("{local_id}", wallet_id).replace("{transaction_id}", transaction_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, QJsonObject(), reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            QJsonObject data = jsonObj.value("data").toObject();
            return data;
        }
        else {
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return QJsonObject();
}

bool Draco::ClaimingWalletTransactionCancel(const QString &wallet_id, const QString &transaction_id)
{
    QJsonObject data;
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_TX_CANCEL];
    cmd.replace("{local_id}", wallet_id);
    cmd.replace("{transaction_id}", transaction_id);
    QJsonObject jsonObj = m_rest->deleteSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            return true;
        }
        else {
#if 0 // NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
        }
    }
    return false;
}

bool Draco::ClaimingWalletTransactionRbf(const QString &wallet_id, const QString &transaction_id, const QString &psbt, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_TX_RBF];
    cmd.replace("{local_id}",wallet_id);
    cmd.replace("{transaction_id}",transaction_id);

    QJsonObject data;
    data["psbt"] = psbt;

    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::ClaimingWalletTransactionSync(const QString &wallet_id, const QString &psbt, QJsonObject &output, QString &errormsg)
{
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_TX_CREATE_UPDATE];
    cmd.replace("{local_id}", wallet_id);

    QJsonObject data;
    data["psbt"] = psbt;

    QJsonObject jsonObj = m_rest->postSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj["data"].toObject();
            return true;
        }
        else {
            errormsg = response_msg;
            DBG_INFO << response_code << response_msg;
#if 0 //NO NEED
            AppModel::instance()->showToast(response_code, response_msg, EWARNING::WarningType::EXCEPTION_MSG);
#endif
            return false;
        }
    }
    errormsg = reply_msg;
    return false;
}

bool Draco::CancelClaimingWalletTransactionGetList(const QString &wallet_id, int offset, int limit, QJsonObject &output, QString &errormsg) {
    QJsonObject data;
    data["offset"] = QString("%1").arg(offset);
    data["limit"] = QString("%1").arg(limit);
    data["statuses"] = "CANCELED";
    data["types"] = "STANDARD,SCHEDULED,CLAIMING,ROLLOVER,RECURRING";
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::CLAIMING_WALLET_TX_GET_LIST];
    cmd.replace("{local_id}", wallet_id);
    QJsonObject jsonObj = m_rest->getSync(cmd, data, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            output = jsonObj.value("data").toObject();
            return true;
        }
        else {
            DBG_INFO << response_code << response_msg;
        }
    }
    return false;
}

bool Draco::TimeLockConvert(const QJsonObject& requestBody, QJsonObject &result) {
    int     reply_code = -1;
    QString reply_msg  = "";
    QString cmd = commands[Premium::CMD_IDX::TIMELOCK_CONVERT];
    QJsonObject jsonObj = m_rest->postSync(cmd, requestBody, reply_code, reply_msg);
    if(reply_code == DRACO_CODE::SUCCESSFULL){
        QJsonObject errorObj = jsonObj["error"].toObject();
        int response_code = errorObj["code"].toInt();
        QString response_msg = errorObj["message"].toString();
        if(response_code == DRACO_CODE::RESPONSE_OK){
            result = jsonObj["data"].toObject();
            return true;
        }
        else{
            DBG_INFO << response_msg;
            return false;
        }
    }
    DBG_INFO << reply_msg;
    return false;
}

void Draco::requireCaptchaVerification(std::function<void()> onSuccess, std::function<void()> onCancel)
{
    auto *captcha = new QCaptchaVerification();

    QPointer<QCaptchaVerification> safeCaptcha = captcha;

    connect(captcha, &QCaptchaVerification::verified, this,
        [this, onSuccess, safeCaptcha](const QString &token) {

            if (!safeCaptcha) return;

            m_rest->setVerificationToken(token);

            if (onSuccess) {
                onSuccess();
            }

            safeCaptcha->safeClose();
        });

    connect(captcha, &QCaptchaVerification::cancelled, this,
        [safeCaptcha, onCancel]() {
            if (onCancel) {
                onCancel();
            }
            if (safeCaptcha) {
                safeCaptcha->safeClose();
            }
        });

    captcha->startVerifyCaptcha();
}
