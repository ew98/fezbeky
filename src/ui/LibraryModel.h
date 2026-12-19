// SPDX-License-Identifier: MIT
#pragma once

#include "ui/LibraryWriter.h"

#include <QAbstractListModel>
#include <QSet>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <memory>
#include <vector>

namespace fezbeky
{

// The library grid as a flat list of rows: section headings and rows of tiles. Keeping rows flat
// lets any grouping scroll through a virtualized ListView.
class LibraryModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the app")
    Q_PROPERTY(int columns READ columns WRITE setColumns NOTIFY layoutChanged)
    Q_PROPERTY(QString groupBy READ groupBy WRITE setGroupBy NOTIFY layoutChanged)
    Q_PROPERTY(qint64 filterLabel READ filterLabel WRITE setFilterLabel NOTIFY layoutChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY layoutChanged)
    Q_PROPERTY(int videoCount READ videoCount NOTIFY layoutChanged)
    // Without missing videos: those are only shown when asked for, with filterLabel -1.
    Q_PROPERTY(int totalCount READ totalCount NOTIFY layoutChanged)
    Q_PROPERTY(int missingCount READ missingCount NOTIFY layoutChanged)
    // Labels whose videos are left out everywhere, except while browsing that label itself.
    Q_PROPERTY(QVariantList hiddenLabels READ hiddenLabels NOTIFY hiddenLabelsChanged)
    // How many videos hiding leaves out of the current view, before the search box applies.
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY hiddenLabelsChanged)
    Q_PROPERTY(int currentRow READ currentRow NOTIFY currentChanged)
    Q_PROPERTY(qint64 currentId READ currentId NOTIFY currentChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)

public:
    enum Role
    {
        HeaderRole = Qt::UserRole + 1,
        HeadingRole,
        HeadingCountRole,
        TilesRole
    };

    explicit LibraryModel(QObject* parent = nullptr);

    void setSnapshot(std::shared_ptr<const LibrarySnapshot> snapshot);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int columns() const;
    void setColumns(int columns);
    QString groupBy() const;
    void setGroupBy(const QString& groupBy);
    qint64 filterLabel() const;
    void setFilterLabel(qint64 labelId);
    QString search() const;
    void setSearch(const QString& search);
    int videoCount() const;
    int totalCount() const;
    int missingCount() const;
    QVariantList hiddenLabels() const;
    void setHiddenLabels(const QList<qint64>& labelIds);
    Q_INVOKABLE void setLabelHidden(qint64 labelId, bool hidden);
    Q_INVOKABLE void showAllLabels();
    int hiddenCount() const;
    int currentRow() const;
    qint64 currentId() const;
    int selectionCount() const;

    // modifiers: Qt.ControlModifier toggles, Qt.ShiftModifier extends from the current tile.
    Q_INVOKABLE void click(int row, int column, int modifiers);
    Q_INVOKABLE void moveCurrent(int dx, int dy);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    // The selection, or the current video if nothing is selected.
    Q_INVOKABLE QVariantList targetIds() const;
    // For the tag editor: each label of a kind, with how many target videos have it.
    Q_INVOKABLE QVariantList labelChoices(int kind, const QVariantList& videoIds) const;
    // Returns false if the video can't be reached now, because its drive is unplugged or the file
    // is gone.
    Q_INVOKABLE bool play(qint64 videoId);
    Q_INVOKABLE QString titleOf(qint64 videoId) const;

signals:
    void layoutChanged();
    void currentChanged();
    void selectionChanged();
    void hiddenLabelsChanged();
    void playRequested(const std::filesystem::path& file, std::int64_t videoId,
                       double startSeconds);

private:
    struct Row
    {
        bool header = false;
        QString heading;
        int count = 0;
        std::vector<int> tiles; // indexes into snapshot videos
    };

    // A video is hidden by any hidden tag, or when all the categories it is in are hidden.
    bool isHidden(const TileData& tile, const QSet<std::int64_t>& categories) const;
    void rebuild();
    void commit(std::vector<Row> rows, std::vector<std::pair<int, int>> positions,
                QHash<std::int64_t, QString> tagNames, int videoCount);
    void setCurrent(int position);
    void refreshTiles();
    QVariantList tilesOf(int row) const;
    const TileData* tileAt(int position) const;

    std::shared_ptr<const LibrarySnapshot> snapshot_;
    QHash<std::int64_t, QString> tagNames_;
    std::vector<Row> rows_;
    std::vector<std::int64_t> signature_;
    std::vector<QVariantList> rowCache_; // what QML was last given for each row
    // Each tile on screen in reading order, as (row, column). A video in two sections shows twice.
    std::vector<std::pair<int, int>> positions_;
    int columns_ = 4;
    QString groupBy_ = QStringLiteral("none");
    qint64 filterLabel_ = 0;
    QSet<qint64> hidden_;
    int hiddenCount_ = 0;
    QString search_;
    int videoCount_ = 0;
    int current_ = -1;
    std::int64_t currentVideo_ = 0;
    QSet<std::int64_t> selected_;
};

} // namespace fezbeky
