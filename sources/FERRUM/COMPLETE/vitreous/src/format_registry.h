/*
 * FORMAT REGISTRY -- File extension classification
 * Matches vitreous.py FMT_TEXT / FMT_IMGS / FMT_3D / FMT_DOCS
 *
 * AUTHOR: Star Seeker
 */

#ifndef FORMAT_REGISTRY_H
#define FORMAT_REGISTRY_H

#include <QString>
#include <QSet>
#include <QStringList>

namespace Formats {

enum class Kind { IMAGE, TEXT, DOCUMENT, MODEL_3D, UNKNOWN };

Kind classify(const QString& extension);
bool isSupported(const QString& extension);
QStringList imageFilters();
QStringList allFilters();
const QSet<QString>& imageExtensions();
const QSet<QString>& modelExtensions();

}  // namespace Formats

#endif
