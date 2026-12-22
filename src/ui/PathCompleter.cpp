// SPDX-License-Identifier: MIT
#include "ui/PathCompleter.hpp"

#include "core/NaturalOrder.hpp"
#include "library/SourceFile.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMetaObject>
#include <QThreadPool>

#include <algorithm>

namespace fezbeky
{

PathCompleter::PathCompleter(QObject* parent)
    : QObject(parent), pool_(std::make_unique<QThreadPool>())
{
    // One at a time: a request that waits behind one stuck on a slow drive is answered after.
    pool_->setMaxThreadCount(1);
}

PathCompleter::~PathCompleter()
{
    pool_->clear();
    pool_->waitForDone();
}

QStringList PathCompleter::suggestions() const
{
    return suggestions_;
}

void PathCompleter::clear()
{
    ++request_; // an answer still on its way is dropped
    if (!suggestions_.isEmpty())
    {
        suggestions_.clear();
        emit suggestionsChanged();
    }
}

QString PathCompleter::expanded(const QString& text)
{
    if (text == u"~" || text.startsWith(u"~/"))
    {
        return QDir::homePath() + text.mid(1);
    }
    return text;
}

QString PathCompleter::folder(const QString& text) const
{
    const QString path = QDir::cleanPath(expanded(text.trimmed()));
    if (!QDir::isAbsolutePath(path))
    {
        return {};
    }
    const auto stat = SourceFile::stat(QFile::encodeName(path).toStdString());
    return stat && stat->directory ? path : QString();
}

QUrl PathCompleter::folderUrl(const QString& text) const
{
    const QString path = folder(text);
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

void PathCompleter::complete(const QString& text)
{
    const int request = ++request_;
    const qsizetype slash = text.lastIndexOf(u'/');
    if (slash < 0 || !QDir::isAbsolutePath(expanded(text)))
    {
        clear();
        return;
    }
    const QString typedParent = text.left(slash + 1); // as typed, ending in '/'
    const QString typed = text.mid(slash + 1);
    const QString parent = expanded(typedParent);
    pool_->clear(); // only the latest counts
    pool_->start(
        // The destructor waits for this, so the completer is there while it runs.
        [this, request, typedParent, typed, parent]
        {
            QStringList names;
            QDir::Filters filters = QDir::Dirs | QDir::NoDotAndDotDot;
            if (typed.startsWith(u'.'))
            {
                filters |= QDir::Hidden;
            }
            QDirIterator folders(parent, filters);
            while (folders.hasNext() && names.size() < kMostListed)
            {
                names.append(folders.nextFileInfo().fileName());
            }
            QStringList result;
            for (const QString& name : best(names, typed))
            {
                result.append(typedParent + name + u'/');
            }
            QMetaObject::invokeMethod(this,
                                      [this, request, result]
                                      {
                                          if (request == request_ && suggestions_ != result)
                                          {
                                              suggestions_ = result;
                                              emit suggestionsChanged();
                                          }
                                      });
        });
}

int PathCompleter::score(const QString& name, const QString& typed)
{
    if (typed.isEmpty())
    {
        return 0;
    }
    int result = 0;
    qsizetype at = 0;
    qsizetype last = -2;
    for (const QChar wanted : typed)
    {
        const QChar folded = wanted.toCaseFolded();
        while (at < name.size() && name.at(at).toCaseFolded() != folded)
        {
            ++at;
        }
        if (at == name.size())
        {
            return -1;
        }
        const bool wordStart = at == 0 || !name.at(at - 1).isLetterOrNumber() ||
                               (name.at(at).isUpper() && name.at(at - 1).isLower());
        result += 1;
        result += at == last + 1 ? 4 : 0; // in one run
        result += wordStart ? 6 : 0;
        result += at == 0 ? 10 : 0;
        result += name.at(at) == wanted ? 1 : 0; // the same case
        last = at;
        ++at;
    }
    // Of two equal matches, the shorter name is nearer to what was typed.
    return result * 100 - static_cast<int>(std::min<qsizetype>(name.size(), 99));
}

QStringList PathCompleter::best(const QStringList& names, const QString& typed)
{
    std::vector<std::pair<int, QString>> scored;
    for (const QString& name : names)
    {
        const int value = score(name, typed);
        if (value >= 0)
        {
            scored.emplace_back(value, name);
        }
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b)
                     {
                         return a.first != b.first ? a.first > b.first
                                                   : NaturalOrder::less(a.second, b.second);
                     });
    QStringList result;
    for (const auto& [value, name] : scored)
    {
        if (result.size() == kMostShown)
        {
            break;
        }
        result.append(name);
    }
    return result;
}

} // namespace fezbeky
