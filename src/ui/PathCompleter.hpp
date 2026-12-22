// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QThreadPool;

namespace fezbeky
{

// Suggests folders for a path being typed: the folders inside the typed parent whose names match
// the last part loosely, so "vid" finds "Videos" and "mvs" finds "My Videos". Only lists
// folders, on a thread of its own, so a slow drive never holds up typing; the latest request is
// the one answered.
class PathCompleter : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QStringList suggestions READ suggestions NOTIFY suggestionsChanged)

public:
    static constexpr int kMostShown = 8;
    // A folder with more than this inside is only partly looked through.
    static constexpr int kMostListed = 5000;

    explicit PathCompleter(QObject* parent = nullptr);
    ~PathCompleter() override;

    QStringList suggestions() const;

    // Looks for suggestions for text, a path as typed; "~" stands for the home folder. Each
    // suggestion is the text with its last part completed, ending in "/".
    Q_INVOKABLE void complete(const QString& text);
    Q_INVOKABLE void clear();
    // The path with "~" expanded, if it names a folder; otherwise an empty string.
    Q_INVOKABLE QString folder(const QString& text) const;
    // The same as a file: URL, or an empty one.
    Q_INVOKABLE QUrl folderUrl(const QString& text) const;

    // How well name matches what was typed, ignoring case: higher is better, negative is no
    // match. Every typed character must appear in order. A match at the start, at the start of
    // words and in one run counts for more.
    static int score(const QString& name, const QString& typed);
    // The best names for typed, at most kMostShown, best first.
    static QStringList best(const QStringList& names, const QString& typed);

signals:
    void suggestionsChanged();

private:
    static QString expanded(const QString& text);

    QStringList suggestions_;
    int request_ = 0;
    std::unique_ptr<QThreadPool> pool_;
};

} // namespace fezbeky
