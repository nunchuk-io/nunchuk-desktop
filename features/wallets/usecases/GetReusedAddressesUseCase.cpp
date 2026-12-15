#include "GetReusedAddressesUseCase.h"
#include "core/bridge/ExternalBridges.h"
#include <algorithm>

namespace features::wallets::usecases {
using namespace core::usecase;

namespace {
bool isPendingCoin(const nunchuk::UnspentOutput &coin) {
    switch (coin.get_status()) {
    case nunchuk::CoinStatus::OUTGOING_PENDING_SIGNATURES:
    case nunchuk::CoinStatus::OUTGOING_PENDING_BROADCAST:
    case nunchuk::CoinStatus::OUTGOING_PENDING_CONFIRMATION:
        return true;
    default:
        return false;
    }
}
} // namespace

Result<GetReusedAddressesOutput> GetReusedAddressesUseCase::execute(const GetReusedAddressesInput &input) {
    GetReusedAddressesOutput output;
    if (input.isEscrow) {
        return Result<GetReusedAddressesOutput>::success(output);
    }
    QWarningMessage msg;
    auto groups = bridge::nunchukGetReusedAddresses(input.walletId, input.includeEmpty, msg);
    if (!msg.isSuccess()) {
        return Result<GetReusedAddressesOutput>::failure(msg.what(), msg.code());
    }
    for (auto &group : groups) {
        output.addresses.append(group.address);
        QList<nunchuk::UnspentOutput> coins;
        qint64 total = 0;
        for (const auto &coin : group.coins) {
            if (isPendingCoin(coin)) {
                continue;
            }
            coins.append(coin);
            total += coin.get_amount();
        }
        if (coins.isEmpty()) {
            continue;
        }
        std::sort(coins.begin(), coins.end(), [](const nunchuk::UnspentOutput &a, const nunchuk::UnspentOutput &b) {
            return a.get_amount() > b.get_amount();
        });
        group.coins = coins;
        group.totalSats = total;
        output.groups.append(group);
    }
    std::sort(output.groups.begin(), output.groups.end(), [](const ReusedAddressGroup &a, const ReusedAddressGroup &b) {
        if (a.hasSpent != b.hasSpent) {
            return a.hasSpent;
        }
        return a.totalSats > b.totalSats;
    });
    return Result<GetReusedAddressesOutput>::success(output);
}

} // namespace features::wallets::usecases
