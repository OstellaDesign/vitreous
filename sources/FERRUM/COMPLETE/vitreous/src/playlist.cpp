/*
 * PLAYLIST -- Implementation
 */

#include "playlist.h"
#include "format_registry.h"
#include <QDir>
#include <QFileInfo>
#include <QCollator>
#include <algorithm>

// Return the absolute path of the first supported file inside `dir`,
// or an empty string if the directory holds none. Used by folder-
// navigation helpers so an empty sibling/parent/child surfaces as a
// skip rather than a silent no-op.
static QString firstSupportedFile(const QDir& dir)
{
    const QStringList entries = dir.entryList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QString& name : entries) {
        if (Formats::isSupported(QFileInfo(name).suffix()))
            return dir.absoluteFilePath(name);
    }
    return {};
}

void Playlist::expand(const QString& filepath) {
    m_files.clear();
    m_index = 0;
    if (filepath.isEmpty()) {
        m_dir.clear();
        return;
    }
    QFileInfo fi(filepath);
    m_dir = fi.absolutePath();
    const QString target = fi.absoluteFilePath();
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    const auto isTarget = [&](const QString& path) {
        return path.compare(target, pathCase) == 0;
    };

    QDir dir(m_dir);
    QStringList entries = dir.entryList(QDir::Files | QDir::NoDotAndDotDot);

    for (const QString& name : entries) {
        QFileInfo f(dir.filePath(name));
        if (Formats::isSupported(f.suffix()))
            m_files.append(f.absoluteFilePath());
    }

    // An explicit open must keep its requested file even when the format is
    // unsupported. The window can then explain the failure rather than show
    // a different sibling. Ordinary browsing still filters other unsupported
    // files, and deliberate arrow navigation can leave the failed target.
    if (std::none_of(m_files.cbegin(), m_files.cend(), isTarget))
        m_files.append(target);

    // Natural sort
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(m_files.begin(), m_files.end(),
              [&](const QString& a, const QString& b) {
                  return collator.compare(QFileInfo(a).fileName(),
                                          QFileInfo(b).fileName()) < 0;
              });

    // Find target index
    m_index = 0;
    for (int i = 0; i < m_files.size(); ++i) {
        if (isTarget(m_files[i])) { m_index = i; break; }
    }
}

QString Playlist::current() const {
    if (m_index >= 0 && m_index < m_files.size())
        return m_files[m_index];
    return {};
}

QString Playlist::currentDir() const {
    return m_dir;
}

bool Playlist::next() {
    if (m_index + 1 < m_files.size()) { ++m_index; return true; }
    return false;
}

bool Playlist::prev() {
    if (m_index > 0) { --m_index; return true; }
    return false;
}

bool Playlist::jumpToFile(const QString& filepath) {
    for (int i = 0; i < m_files.size(); ++i) {
        if (m_files[i] == filepath) { m_index = i; return true; }
    }
    return false;
}

void Playlist::navigateFolder(int offset) {
    if (offset == 0) return;
    QDir current(m_dir);
    if (!current.cdUp()) return;

    QStringList siblings = current.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(siblings.begin(), siblings.end(),
              [&](const QString& a, const QString& b) { return collator.compare(a, b) < 0; });

    QString curName = QFileInfo(m_dir).fileName();
    int idx = siblings.indexOf(curName);
    if (idx < 0) return;

    // Walk in the requested direction, skipping empty folders, until
    // we find one that holds a supported file or run out of siblings.
    const int step = (offset > 0) ? 1 : -1;
    for (int newIdx = idx + step; newIdx >= 0 && newIdx < siblings.size(); newIdx += step) {
        QDir nd(current.absoluteFilePath(siblings[newIdx]));
        const QString hit = firstSupportedFile(nd);
        if (!hit.isEmpty()) { expand(hit); return; }
    }
    // No sibling in this direction holds anything we can show; stay put.
}

void Playlist::ascend() {
    QDir d(m_dir);
    if (!d.cdUp()) return;
    const QString hit = firstSupportedFile(d);
    if (!hit.isEmpty()) expand(hit);
}

void Playlist::descend() {
    QDir d(m_dir);
    QStringList subdirs = d.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(subdirs.begin(), subdirs.end(),
              [&](const QString& a, const QString& b) { return collator.compare(a, b) < 0; });

    // Try subdirs in natural order; first one with a supported file wins.
    // (Previously stopped at the first subdir regardless of whether it
    // had anything we could open.)
    for (const QString& sub : subdirs) {
        QDir sd(d.absoluteFilePath(sub));
        const QString hit = firstSupportedFile(sd);
        if (!hit.isEmpty()) { expand(hit); return; }
    }
}
