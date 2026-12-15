#pragma once

#include <QList>
#include <QString>
#include <nunchuk.h>

namespace features::wallets::usecases {

struct ReusedAddressGroup {
    QString address;
    bool hasSpent{false};
    qint64 totalSats{0};
    QList<nunchuk::UnspentOutput> coins;
};

} // namespace features::wallets::usecases
