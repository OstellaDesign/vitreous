/*
 * PLAYLIST -- Directory scanning, natural sort, folder navigation
 * Matches vitreous.py expand_playlist / navigate_folder / ascend / descend
 *
 * AUTHOR: Star Seeker
 */

#ifndef PLAYLIST_H
#define PLAYLIST_H

#include <QString>
#include <QStringList>

class Playlist {
public:
    void expand(const QString& filepath);
    QString current() const;
    QString currentDir() const;
    int index() const { return m_index; }
    int count() const { return m_files.size(); }
    bool next();
    bool prev();
    bool jumpToFile(const QString& filepath);
    const QStringList& allPaths() const { return m_files; }
    void navigateFolder(int offset);
    void ascend();
    void descend();

private:
    QStringList m_files;
    int m_index = 0;
    QString m_dir;
};

#endif
