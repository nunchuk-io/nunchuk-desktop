#pragma once

#include "core/usecase/DefineUseCase.h"
#include "features/wallets/usecases/ReusedAddressGroup.h"
#include <QList>

namespace features::wallets::usecases {

#define FIELDS_INPUT(X)                                                                                                \
    X(QString, walletId)                                                                                               \
    X(bool, includeEmpty)                                                                                              \
    X(bool, isEscrow)

DEFINE_USECASE_INPUT(GetReusedAddressesInput)

#define FIELDS_RESULT(X)                                                                                               \
    X(QList<ReusedAddressGroup>, groups)                                                                               \
    X(QStringList, addresses)

DEFINE_USECASE_RESULT(GetReusedAddressesOutput)

class GetReusedAddressesUseCase
    : public core::usecase::AsyncUseCase<GetReusedAddressesUseCase, GetReusedAddressesInput, GetReusedAddressesOutput> {
  public:
    core::usecase::Result<GetReusedAddressesOutput> execute(const GetReusedAddressesInput &input) override;
};

#undef FIELDS_RESULT
#undef FIELDS_INPUT

} // namespace features::wallets::usecases
