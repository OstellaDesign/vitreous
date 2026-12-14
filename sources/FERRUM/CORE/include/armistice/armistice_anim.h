/*
 * ARMISTICE ANIM -- Window Animations
 * Dissolve-to-void minimize, Solve et Coagula maximize crossfade.
 * Exact port of armistice_anim.py.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Motor Primus
 */

#ifndef ARMISTICE_ANIM_H
#define ARMISTICE_ANIM_H

#include <QMainWindow>
#include <functional>

namespace ArmisticeAnim {

void minimize(QMainWindow* win);
void maximize(QMainWindow* win);
void unmaximize(QMainWindow* win);

/* Fade-to-void close — the mirror of minimize()'s dissolve, so X and _
 * read as the same gesture family. Default onClosed calls win->close();
 * pass a custom closure for apps that route close through their own
 * shutdown path (transcript save, worker teardown). */
void closeFade(QMainWindow* win, std::function<void()> onClosed = {});

}  // namespace ArmisticeAnim

#endif
