// SPDX-License-Identifier: MIT
#pragma once

#include <QSortFilterProxyModel>
#include <QtQml/qqmlregistration.h>

namespace fezbeky
{

// Puts the folders of Qt's FolderListModel in the order used everywhere else in the app: "Movies 2"
// before "Movies 10". Qt's own order compares digit by digit.
class NaturalFolderOrder : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT

public:
    explicit NaturalFolderOrder(QObject* parent = nullptr);

protected:
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;
};

} // namespace fezbeky
