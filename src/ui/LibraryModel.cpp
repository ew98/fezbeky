// SPDX-License-Identifier: MIT
#include "ui/LibraryModel.hpp"

#include "ui/Duration.hpp"

#include "core/NaturalOrder.hpp"

#include <algorithm>
#include <map>

namespace fezbeky
{

LibraryModel::LibraryModel(QObject* parent) : QAbstractListModel(parent)
{
}

void LibraryModel::setSnapshot(std::shared_ptr<const LibrarySnapshot> snapshot)
{
    // After a restore the same number can mean another video or label.
    if (snapshot_ && snapshot->generation != snapshot_->generation)
    {
        selected_.clear();
        currentVideo_ = 0;
        filterLabel_ = 0;
    }
    snapshot_ = std::move(snapshot);
    // A deleted label can't stay hidden: nothing in the sidebar would show it.
    QSet<qint64> known;
    for (const LabelData& label : snapshot_->labels)
    {
        known.insert(label.id);
    }
    const qsizetype before = hidden_.size();
    hidden_.intersect(known);
    if (hidden_.size() != before)
    {
        emit hiddenLabelsChanged();
    }
    rebuild();
}

QVariantList LibraryModel::hiddenLabels() const
{
    QList<qint64> sorted(hidden_.begin(), hidden_.end());
    std::sort(sorted.begin(), sorted.end());
    QVariantList result;
    for (const qint64 id : sorted)
    {
        result.append(id);
    }
    return result;
}

void LibraryModel::setHiddenLabels(const QList<qint64>& labelIds)
{
    const QSet<qint64> hidden(labelIds.begin(), labelIds.end());
    if (hidden != hidden_)
    {
        hidden_ = hidden;
        emit hiddenLabelsChanged();
        rebuild();
    }
}

void LibraryModel::setLabelHidden(qint64 labelId, bool hidden)
{
    QList<qint64> ids(hidden_.begin(), hidden_.end());
    ids.removeAll(labelId);
    if (hidden)
    {
        ids.append(labelId);
    }
    setHiddenLabels(ids);
}

void LibraryModel::showAllLabels()
{
    setHiddenLabels({});
}

void LibraryModel::hideAllLabels()
{
    if (!snapshot_)
    {
        return;
    }
    QList<qint64> ids;
    for (const LabelData& label : snapshot_->labels)
    {
        ids.append(label.id);
    }
    setHiddenLabels(ids);
}

int LibraryModel::hiddenCount() const
{
    return hiddenCount_;
}

int LibraryModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QHash<int, QByteArray> LibraryModel::roleNames() const
{
    return {{HeaderRole, "header"},
            {HeadingRole, "heading"},
            {HeadingCountRole, "headingCount"},
            {TilesRole, "tiles"}};
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size()))
    {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    switch (role)
    {
    case HeaderRole:
        return row.header;
    case HeadingRole:
        return row.heading;
    case HeadingCountRole:
        return row.count;
    case TilesRole:
        return rowCache_[static_cast<std::size_t>(index.row())];
    default:
        return {};
    }
}

QVariantList LibraryModel::tilesOf(int rowIndex) const
{
    const Row& row = rows_[static_cast<std::size_t>(rowIndex)];
    QVariantList tiles;
    const std::pair<int, int> currentPosition =
        current_ >= 0 ? positions_[static_cast<std::size_t>(current_)] : std::pair{-1, -1};
    for (std::size_t column = 0; column < row.tiles.size(); ++column)
    {
        const TileData& tile = snapshot_->videos[static_cast<std::size_t>(row.tiles[column])];
        QStringList tags;
        QStringList allTags;
        QStringList categories;
        for (const std::int64_t label : tile.labelIds)
        {
            if (const auto tag = names_.tags.constFind(label); tag != names_.tags.cend())
            {
                if (tags.size() < 3)
                {
                    tags.append(*tag);
                }
                allTags.append(*tag);
            }
            else if (const auto category = names_.categories.constFind(label);
                     category != names_.categories.cend())
            {
                categories.append(*category);
            }
        }
        std::sort(allTags.begin(), allTags.end(), NaturalOrder::less);
        std::sort(categories.begin(), categories.end(), NaturalOrder::less);
        const QString state = tile.state == LocationState::Present    ? QStringLiteral("present")
                              : tile.state == LocationState::NotFound ? QStringLiteral("notFound")
                                                                      : QStringLiteral("offline");
        tiles.append(QVariantMap{
            {QStringLiteral("id"), static_cast<qint64>(tile.id)},
            {QStringLiteral("title"), tile.title},
            {QStringLiteral("folder"), tile.folder},
            {QStringLiteral("duration"), Duration::text(tile.durationMs)},
            {QStringLiteral("progress"),
             tile.durationMs > 0
                 ? std::clamp(static_cast<double>(tile.positionMs) / tile.durationMs, 0.0, 1.0)
                 : 0.0},
            {QStringLiteral("poster"),
             tile.hasPoster
                 ? QStringLiteral("image://poster/%1?g=%2").arg(tile.id).arg(snapshot_->generation)
                 : QString()},
            {QStringLiteral("tags"), tags},
            {QStringLiteral("allTags"), allTags},
            {QStringLiteral("categories"), categories},
            {QStringLiteral("state"), state},
            {QStringLiteral("selected"), selected_.contains(tile.id)},
            {QStringLiteral("current"),
             currentPosition == std::pair{rowIndex, static_cast<int>(column)}}});
    }
    return tiles;
}

int LibraryModel::columns() const
{
    return columns_;
}

void LibraryModel::setColumns(int columns)
{
    columns = std::max(1, columns);
    if (columns != columns_)
    {
        columns_ = columns;
        rebuild();
    }
}

QString LibraryModel::groupBy() const
{
    return groupBy_;
}

void LibraryModel::setGroupBy(const QString& groupBy)
{
    if (groupBy != groupBy_)
    {
        groupBy_ = groupBy;
        rebuild();
    }
}

qint64 LibraryModel::filterLabel() const
{
    return filterLabel_;
}

void LibraryModel::setFilterLabel(qint64 labelId)
{
    if (labelId != filterLabel_)
    {
        filterLabel_ = labelId;
        rebuild();
    }
}

QString LibraryModel::search() const
{
    return search_;
}

void LibraryModel::setSearch(const QString& search)
{
    if (search != search_)
    {
        search_ = search;
        rebuild();
    }
}

int LibraryModel::videoCount() const
{
    return videoCount_;
}

int LibraryModel::totalCount() const
{
    return snapshot_ ? static_cast<int>(snapshot_->videos.size()) : 0;
}

int LibraryModel::currentRow() const
{
    return current_ >= 0 ? positions_[static_cast<std::size_t>(current_)].first : -1;
}

qint64 LibraryModel::currentId() const
{
    const TileData* tile = tileAt(current_);
    return tile != nullptr ? tile->id : 0;
}

int LibraryModel::selectionCount() const
{
    return static_cast<int>(selected_.size());
}

const TileData* LibraryModel::tileAt(int position) const
{
    if (position < 0 || position >= static_cast<int>(positions_.size()))
    {
        return nullptr;
    }
    const auto [row, column] = positions_[static_cast<std::size_t>(position)];
    return &snapshot_->videos[static_cast<std::size_t>(
        rows_[static_cast<std::size_t>(row)].tiles[static_cast<std::size_t>(column)])];
}

bool LibraryModel::isHidden(const TileData& tile, const QSet<std::int64_t>& categories) const
{
    bool inHiddenCategory = false;
    bool inShownCategory = false;
    for (const std::int64_t label : tile.labelIds)
    {
        const bool hidden = hidden_.contains(label);
        if (categories.contains(label))
        {
            (hidden ? inHiddenCategory : inShownCategory) = true;
        }
        else if (hidden)
        {
            return true; // a hidden tag
        }
    }
    return inHiddenCategory && !inShownCategory;
}

void LibraryModel::rebuild()
{
    std::vector<Row> rows;
    std::vector<std::pair<int, int>> positions;
    LabelNames names;
    if (!snapshot_)
    {
        commit(std::move(rows), std::move(positions), std::move(names), 0);
        return;
    }
    const auto& videos = snapshot_->videos;
    const LabelKind groupKind = groupBy_ == u"category" ? LabelKind::Category : LabelKind::Tag;
    const bool browsingHidden = hidden_.contains(filterLabel_);
    QSet<std::int64_t> categories;
    std::vector<const LabelData*> groupLabels;
    for (const LabelData& label : snapshot_->labels)
    {
        if (label.kind == LabelKind::Tag)
        {
            names.tags.insert(label.id, label.name);
        }
        if (label.kind == LabelKind::Category)
        {
            names.categories.insert(label.id, label.name);
            categories.insert(label.id);
        }
        // A hidden category gets no section: its videos that still show are in their other ones.
        if (label.kind == groupKind && (browsingHidden || !hidden_.contains(label.id)))
        {
            groupLabels.push_back(&label);
        }
    }
    std::stable_sort(groupLabels.begin(), groupLabels.end(),
                     [](const LabelData* a, const LabelData* b)
                     {
                         return NaturalOrder::less(a->name, b->name);
                     });

    // Filter. Browsing a hidden label shows everything in it.
    std::vector<int> visible;
    int hiddenCount = 0;
    for (int i = 0; i < static_cast<int>(videos.size()); ++i)
    {
        const TileData& tile = videos[static_cast<std::size_t>(i)];
        if (filterLabel_ > 0 && !tile.labelIds.contains(filterLabel_))
        {
            continue;
        }
        if (!browsingHidden && isHidden(tile, categories))
        {
            ++hiddenCount;
            continue;
        }
        if (!search_.isEmpty() && !tile.title.contains(search_, Qt::CaseInsensitive) &&
            !tile.folder.contains(search_, Qt::CaseInsensitive))
        {
            continue;
        }
        visible.push_back(i);
    }

    // Sort by name, with numbers in number order (2 before 10).
    std::stable_sort(visible.begin(), visible.end(),
                     [&](int a, int b)
                     {
                         return NaturalOrder::less(videos[static_cast<std::size_t>(a)].title,
                                                   videos[static_cast<std::size_t>(b)].title);
                     });

    // Group.
    std::vector<std::pair<QString, std::vector<int>>> groups;
    if (groupBy_ == u"category" || groupBy_ == u"tag")
    {
        std::vector<int> none;
        std::map<std::int64_t, std::vector<int>> byLabel;
        for (const int i : visible)
        {
            bool any = false;
            for (const std::int64_t label : videos[static_cast<std::size_t>(i)].labelIds)
            {
                const auto found = std::find_if(groupLabels.begin(), groupLabels.end(),
                                                [label](const LabelData* data)
                                                {
                                                    return data->id == label;
                                                });
                if (found != groupLabels.end())
                {
                    byLabel[label].push_back(i);
                    any = true;
                }
            }
            if (!any)
            {
                none.push_back(i);
            }
        }
        for (const LabelData* label : groupLabels)
        {
            if (byLabel.count(label->id) > 0)
            {
                groups.emplace_back(label->name, byLabel[label->id]);
            }
        }
        if (!none.empty())
        {
            groups.emplace_back(groupBy_ == u"category" ? tr("Uncategorized") : tr("Untagged"),
                                none);
        }
    }
    else if (groupBy_ == u"folder")
    {
        std::map<QString, std::vector<int>> byFolder;
        for (const int i : visible)
        {
            byFolder[videos[static_cast<std::size_t>(i)].folder].push_back(i);
        }
        std::vector<QString> names;
        for (const auto& entry : byFolder)
        {
            names.push_back(entry.first);
        }
        std::stable_sort(names.begin(), names.end(), &NaturalOrder::less);
        for (const QString& name : names)
        {
            groups.emplace_back(name, byFolder[name]);
        }
    }
    else
    {
        groups.emplace_back(QString(), visible);
    }

    // Lay out rows.
    for (const auto& [heading, members] : groups)
    {
        if (!heading.isEmpty())
        {
            rows.push_back(Row{true, heading, static_cast<int>(members.size()), {}});
        }
        for (std::size_t start = 0; start < members.size();
             start += static_cast<std::size_t>(columns_))
        {
            Row row;
            const std::size_t end =
                std::min(members.size(), start + static_cast<std::size_t>(columns_));
            row.tiles.assign(members.begin() + static_cast<std::ptrdiff_t>(start),
                             members.begin() + static_cast<std::ptrdiff_t>(end));
            for (std::size_t column = 0; column < row.tiles.size(); ++column)
            {
                positions.emplace_back(static_cast<int>(rows.size()), static_cast<int>(column));
            }
            rows.push_back(std::move(row));
        }
    }

    if (hiddenCount != hiddenCount_)
    {
        hiddenCount_ = hiddenCount;
        emit hiddenLabelsChanged();
    }
    commit(std::move(rows), std::move(positions), std::move(names),
           static_cast<int>(visible.size()));
}

void LibraryModel::commit(std::vector<Row> rows, std::vector<std::pair<int, int>> positions,
                          LabelNames names, int videoCount)
{
    // The same tiles in the same places: update them in place, so the view keeps its scroll
    // position and loaded posters. Anything else rebuilds the view.
    std::vector<std::int64_t> signature;
    for (const Row& row : rows)
    {
        signature.push_back(row.header ? -static_cast<std::int64_t>(qHash(row.heading)) - row.count
                                       : 0);
        for (const int tile : row.tiles)
        {
            signature.push_back(snapshot_->videos[static_cast<std::size_t>(tile)].id);
        }
        signature.push_back(-1);
    }
    const bool sameLayout = signature == signature_ && rows.size() == rows_.size();
    if (!sameLayout)
    {
        beginResetModel();
    }
    rows_ = std::move(rows);
    positions_ = std::move(positions);
    names_ = std::move(names);
    videoCount_ = videoCount;
    signature_ = std::move(signature);

    // Keep the same video current, and deselect videos that are no longer shown: labels must only
    // go to videos the user can see.
    current_ = -1;
    for (int p = 0; p < static_cast<int>(positions_.size()); ++p)
    {
        if (tileAt(p)->id == currentVideo_)
        {
            current_ = p;
            break;
        }
    }
    QSet<std::int64_t> still;
    for (int p = 0; p < static_cast<int>(positions_.size()); ++p)
    {
        const std::int64_t id = tileAt(p)->id;
        if (selected_.contains(id))
        {
            still.insert(id);
        }
    }
    selected_ = still;
    if (sameLayout)
    {
        refreshTiles();
    }
    else
    {
        rowCache_.assign(rows_.size(), QVariantList());
        for (std::size_t row = 0; row < rows_.size(); ++row)
        {
            rowCache_[row] = tilesOf(static_cast<int>(row));
        }
        endResetModel();
    }
    emit rowsRebuilt();
    emit currentChanged();
    emit selectionChanged();
}

void LibraryModel::refreshTiles()
{
    // Only rows that look different are sent, because QML rebuilds every tile of a sent row.
    for (std::size_t row = 0; row < rows_.size(); ++row)
    {
        QVariantList tiles = tilesOf(static_cast<int>(row));
        if (tiles != rowCache_[row])
        {
            rowCache_[row] = std::move(tiles);
            emit dataChanged(index(static_cast<int>(row)), index(static_cast<int>(row)),
                             {TilesRole});
        }
    }
}

void LibraryModel::setCurrent(int position)
{
    if (position < 0 || position >= static_cast<int>(positions_.size()))
    {
        return;
    }
    current_ = position;
    currentVideo_ = tileAt(position)->id;
    emit currentChanged();
}

void LibraryModel::click(int row, int column, int modifiers)
{
    const auto found = std::find(positions_.begin(), positions_.end(), std::pair{row, column});
    if (found == positions_.end())
    {
        return;
    }
    const int position = static_cast<int>(found - positions_.begin());
    const std::int64_t id = tileAt(position)->id;
    if ((modifiers & Qt::ShiftModifier) != 0 && current_ >= 0)
    {
        const int from = std::min(current_, position);
        const int to = std::max(current_, position);
        for (int p = from; p <= to; ++p)
        {
            selected_.insert(tileAt(p)->id);
        }
    }
    else if ((modifiers & Qt::ControlModifier) != 0)
    {
        if (!selected_.remove(id))
        {
            selected_.insert(id);
        }
    }
    else
    {
        selected_ = {id};
    }
    if ((modifiers & Qt::ShiftModifier) == 0)
    {
        setCurrent(position);
    }
    refreshTiles();
    emit selectionChanged();
}

void LibraryModel::moveCurrent(int dx, int dy)
{
    if (positions_.empty())
    {
        return;
    }
    if (current_ < 0)
    {
        setCurrent(0);
        refreshTiles();
        return;
    }
    int target = current_;
    if (dx != 0)
    {
        target = std::clamp(current_ + dx, 0, static_cast<int>(positions_.size()) - 1);
    }
    else if (dy != 0)
    {
        // Up and down keep the column where the next row is long enough, across sections too.
        const auto [row, column] = positions_[static_cast<std::size_t>(current_)];
        int nextRow = row + dy;
        while (nextRow >= 0 && nextRow < static_cast<int>(rows_.size()) &&
               rows_[static_cast<std::size_t>(nextRow)].header)
        {
            nextRow += dy;
        }
        if (nextRow < 0 || nextRow >= static_cast<int>(rows_.size()))
        {
            return;
        }
        const int lastColumn =
            static_cast<int>(rows_[static_cast<std::size_t>(nextRow)].tiles.size()) - 1;
        const auto found = std::find(positions_.begin(), positions_.end(),
                                     std::pair{nextRow, std::min(column, lastColumn)});
        target = static_cast<int>(found - positions_.begin());
    }
    setCurrent(target);
    refreshTiles();
}

void LibraryModel::selectAll()
{
    for (int p = 0; p < static_cast<int>(positions_.size()); ++p)
    {
        selected_.insert(tileAt(p)->id);
    }
    refreshTiles();
    emit selectionChanged();
}

void LibraryModel::clearSelection()
{
    selected_.clear();
    refreshTiles();
    emit selectionChanged();
}

QVariantList LibraryModel::targetIds() const
{
    QVariantList ids;
    if (!selected_.isEmpty())
    {
        for (const std::int64_t id : selected_)
        {
            ids.append(static_cast<qint64>(id));
        }
    }
    else if (const TileData* tile = tileAt(current_))
    {
        ids.append(static_cast<qint64>(tile->id));
    }
    return ids;
}

QVariantList LibraryModel::labelChoices(int kind, const QVariantList& videoIds) const
{
    QVariantList choices;
    if (!snapshot_)
    {
        return choices;
    }
    QSet<std::int64_t> targets;
    for (const QVariant& id : videoIds)
    {
        targets.insert(id.toLongLong());
    }
    for (const LabelData& label : snapshot_->labels)
    {
        if (static_cast<int>(label.kind) != kind)
        {
            continue;
        }
        int having = 0;
        for (const TileData& tile : snapshot_->videos)
        {
            if (targets.contains(tile.id) && tile.labelIds.contains(label.id))
            {
                ++having;
            }
        }
        choices.append(QVariantMap{{QStringLiteral("id"), static_cast<qint64>(label.id)},
                                   {QStringLiteral("name"), label.name},
                                   {QStringLiteral("having"), having},
                                   {QStringLiteral("of"), static_cast<int>(targets.size())}});
    }
    return choices;
}

bool LibraryModel::play(qint64 videoId)
{
    if (snapshot_)
    {
        for (const TileData& tile : snapshot_->videos)
        {
            if (tile.id == videoId && tile.state == LocationState::Present && !tile.path.empty())
            {
                emit playRequested(tile.path, tile.id,
                                   static_cast<double>(tile.positionMs) / 1000.0);
                return true;
            }
        }
    }
    return false;
}

QString LibraryModel::titleOf(qint64 videoId) const
{
    if (snapshot_)
    {
        for (const TileData& tile : snapshot_->videos)
        {
            if (tile.id == videoId)
            {
                return tile.title;
            }
        }
    }
    return {};
}

} // namespace fezbeky
