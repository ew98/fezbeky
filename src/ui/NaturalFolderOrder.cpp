// SPDX-License-Identifier: MIT
#include "ui/NaturalFolderOrder.hpp"

#include "core/NaturalOrder.hpp"

namespace fezbeky
{

NaturalFolderOrder::NaturalFolderOrder(QObject* parent) : QSortFilterProxyModel(parent)
{
    sort(0); // and from then on by itself
}

bool NaturalFolderOrder::lessThan(const QModelIndex& left, const QModelIndex& right) const
{
    const int name = roleNames().key("fileName");
    return NaturalOrder::less(left.data(name).toString(), right.data(name).toString());
}

} // namespace fezbeky
