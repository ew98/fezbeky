// SPDX-License-Identifier: MIT
#pragma once

#include "catalog/LibraryService.hpp"
#include "db/ComparisonStore.hpp"
#include "duplicates/StripComparer.hpp"
#include "library/DuplicateChecker.hpp"
#include "trash/FileTrash.hpp"
#include "trash/TrashMover.hpp"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace fezbeky
{

// Behind the Duplicates screen: finds identical copies of videos, and other versions of them by
// their pictures, and has the ones the user chose moved to the Trash. At least one file of every
// group always stays.
class DuplicateFinder : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the app")
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString step READ step NOTIFY progressChanged)
    // How alike videos have to be to be listed together, in percent. At 100 only files with
    // identical contents are. Changing it regroups what the last search found.
    Q_PROPERTY(int alike READ alike WRITE setAlike NOTIFY alikeChanged)
    // Each with title and copies; each copy with id, name, folder, details, poster, match (how it
    // compares with the first one) and identical (to another one listed before it).
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(QList<int> selected READ selected NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedSize READ selectedSize NOTIFY selectionChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY summaryChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    static constexpr int kLeastAlike = 30;

    enum class State
    {
        Idle,
        Searching,
        Moving
    };
    Q_ENUM(State)

    // trash: how files are moved; the finder takes it over. saved: where results are kept.
    DuplicateFinder(LibraryService* library, std::unique_ptr<FileTrash> trash,
                    std::filesystem::path saved, QObject* parent = nullptr);
    ~DuplicateFinder() override;

    State state() const;
    double progress() const;
    QString step() const;
    int alike() const;
    void setAlike(int percent);
    QVariantList groups() const;
    QList<int> selected() const;
    QString selectedSize() const;
    QString summary() const;
    QString message() const;

    Q_INVOKABLE void search();
    Q_INVOKABLE void cancel();
    // Selecting the last copy left of a video is refused.
    Q_INVOKABLE void setSelected(int copyId, bool on);
    // All but the first of every set of identical files. Files that are only alike are for the
    // user to judge.
    Q_INVOKABLE void selectExtras();
    Q_INVOKABLE void clearSelection();
    // The full paths of the selected copies, for the confirmation.
    Q_INVOKABLE QStringList selectedPaths() const;
    // How many of them are not identical to a file that stays.
    Q_INVOKABLE int selectedAlike() const;
    // Only after the user has confirmed.
    Q_INVOKABLE void moveSelectedToTrash();
    // Plays this very file, for the user to check it.
    Q_INVOKABLE void play(int copyId);

    // A search stands still while paused, so that it doesn't disturb a video that is playing. It
    // stops within a few seconds and goes on where it was.
    void setPaused(bool paused);
    void setMoveTimeout(int ms);

signals:
    void stateChanged();
    // A search got to its end; not sent if the user stopped it.
    void searchFinished();
    void progressChanged();
    void alikeChanged();
    void groupsChanged();
    void summaryChanged();
    void selectionChanged();
    void messageChanged();
    void playRequested(const std::filesystem::path& file, std::int64_t videoId);

private:
    struct Item
    {
        int id = 0;
        std::int64_t videoId = 0;
        std::size_t set = 0; // files in the same set are identical
        DuplicateChecker::Copy file;
    };
    struct Group
    {
        std::vector<Item> items;
        QSet<std::size_t> unsure; // sets that only might belong here
    };
    using Pair = std::pair<std::int64_t, std::int64_t>; // video ids, the lower one first
    struct Found
    {
        DuplicateChecker::Result files;
        // Percent, from kLeastAlike. Below 0 if it can't be told, see StripComparer::percent.
        std::map<Pair, int> alike;
        int notCompared = 0; // videos without usable pictures
        bool lookFailed = false;
    };

    void check(const std::vector<DuplicateChecker::Group>& candidates);
    // These run on the pool's thread.
    void compare(Found& found, const QHash<std::int64_t, std::int64_t>& durations);
    std::optional<std::vector<QByteArray>> look(const std::filesystem::path& file,
                                                const std::vector<std::int64_t>& timesMs);
    void report(double progress, const QString& step);
    void waitWhilePaused() const;
    std::int64_t stripTime(std::int64_t videoId) const;

    void show(const Found& found);
    // Forgets what was found, and drops what a search still running finds.
    void discard();
    void clearResults();
    // Makes the groups from the sets of files and the percentages.
    void regroup();
    void publish();
    void setState(State state);
    void setMessage(const QString& message);
    // The number of files in a group that aren't selected.
    int keptIn(std::size_t group) const;
    void moved(const std::vector<std::filesystem::path>& files, int stillThere);
    static Pair pair(std::int64_t a, std::int64_t b);
    static std::int64_t savedBy(const Group& group);
    static QString sizeText(std::int64_t bytes);

    LibraryService* library_;
    std::unique_ptr<FileTrash> trash_;
    TrashMover mover_; // after trash_, which it uses
    QThreadPool pool_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> paused_{false};
    std::filesystem::path saved_;
    // Used only by the pool's one thread, and kept to make searching again quick.
    std::optional<ComparisonStore> store_;
    std::map<std::pair<std::int64_t, qint64>, std::optional<StripComparer::Video>> videos_;
    std::map<ComparisonStore::Pair, int> compared_;
    QElapsedTimer sinceReport_;

    // The question the pool's thread is waiting on.
    std::shared_ptr<std::promise<std::optional<std::vector<QByteArray>>>> answer_;
    std::int64_t lookJob_ = 0;

    State state_ = State::Idle;
    double progress_ = 0;
    QString step_;
    int alike_ = 80;
    bool searched_ = false;
    bool checkingFolders_ = false;        // waiting for the library to rescan, before comparing
    std::vector<std::vector<Item>> sets_; // identical files; most have just one
    std::map<Pair, int> scores_;
    std::vector<Group> groups_;
    QVariantList shown_;
    QSet<int> selected_;
    QString message_;
    int nextId_ = 1;
    std::vector<Item> moving_;
};

} // namespace fezbeky
