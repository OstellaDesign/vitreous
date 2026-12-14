#include "vitreous_help_preview.h"
#include "vitreous_window.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QTextStream>
#include <functional>

namespace {
void whenArtifactReady(QApplication& app, VitreousWindow& window,
                       const std::function<void()>& ready)
{
    auto* poll = new QTimer(&window);
    poll->setInterval(40);
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(poll, &QTimer::timeout, &window, [&, poll, elapsed, ready] {
        const QString state = window.property("vitreousArtifactState").toString();
        auto* canvas = window.findChild<ImageCanvas*>("vitreousImageCanvas");
        if (state == QStringLiteral("ready") && canvas && !canvas->currentPixmap().isNull()) {
            poll->stop();
            poll->deleteLater();
            // Let the loaded artifact's queued fitting/layout work finish before sizing help.
            QTimer::singleShot(200, &window, ready);
        } else if (state == QStringLiteral("load_error") || elapsed.elapsed() >= 10000) {
            poll->stop();
            poll->deleteLater();
            QTextStream(stderr) << "HELP_PREVIEW FAIL: artifact not ready; state="
                                << state << Qt::endl;
            window.close();
            app.exit(2);
        }
    });
    poll->start();
}
}

int previewHelp(QApplication& app, const QString& fixture, const QString& output,
                int width, int height, int tab)
{
    Q_UNUSED(tab); // Preserve the existing CLI signature; the help panel has no tabs.
    if (!QFileInfo::exists(fixture) || !QFileInfo(output).isAbsolute() ||
        width < 480 || height < 400 || width > 2560 || height > 1600) return 64;
    app.setOrganizationName("ArmisticePreview");
    app.setApplicationName("VitreousHelpPreview");
    VitreousWindow window(fixture);
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    whenArtifactReady(app, window, [&] {
        window.resize(width, height);
        QTimer::singleShot(200, &window, [&] {
            QKeyEvent open(QEvent::KeyPress, Qt::Key_Question, Qt::ShiftModifier, "?");
            QCoreApplication::sendEvent(&window, &open);
            QTimer::singleShot(250, &window, [&] {
                auto* panel = window.findChild<HelpPanel*>("vitreousHelpOverlay");
                const bool saved = panel && panel->isVisible() &&
                    window.size() == QSize(width, height) && window.grab().save(output, "PNG");
                QTextStream(saved ? stdout : stderr)
                    << (saved ? "HELP_PREVIEW PASS: " : "HELP_PREVIEW FAIL: ")
                    << window.width() << 'x' << window.height() << ' ' << output << Qt::endl;
                window.close();
                app.exit(saved ? 0 : 2);
            });
        });
    });
    return app.exec();
}

int verifyHelpOverlay(QApplication& app, const QString& fixture)
{
    if (!QFileInfo::exists(fixture)) return 64;
    app.setOrganizationName("ArmisticePreview");
    app.setApplicationName("VitreousHelpVerification");
    VitreousWindow window(fixture);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    whenArtifactReady(app, window, [&] {
        window.resize(1040, 680);
        QTimer::singleShot(200, &window, [&] {
            bool passed = true;
            auto check = [&](bool ok, const char* name) {
                QTextStream(ok ? stdout : stderr)
                    << (ok ? "PASS: " : "FAIL: ") << name << Qt::endl;
                passed &= ok;
            };
            auto key = [](QObject* target, int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                          bool repeat = false) {
                QKeyEvent event(QEvent::KeyPress, code, modifiers, QString(), repeat);
                QCoreApplication::sendEvent(target, &event);
            };
            auto* panel = window.findChild<HelpPanel*>("vitreousHelpOverlay");
            auto* scroll = window.findChild<QScrollArea*>("vitreousHelpScroll");
            auto* close = window.findChild<QPushButton*>("vitreousHelpClose");
            check(panel && scroll && close, "help controls exist");
            if (panel && scroll && close) {
                key(&window, Qt::Key_Question, Qt::ShiftModifier);
                QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
                check(panel->isVisible(), "question mark opens help");
                auto* card = panel->findChild<QWidget*>("vitreousHelpCard");
                check(card && panel->rect().contains(card->geometry()), "card remains inside minimum window");
                check(scroll->widget() && scroll->viewport()->width() > 0 &&
                      scroll->widget()->width() <= scroll->viewport()->width() &&
                      scroll->horizontalScrollBar()->maximum() == 0,
                      "help has no horizontal overflow at minimum window size");
                const auto state = window.windowState();
                key(scroll, Qt::Key_F);
                check(window.windowState() == state, "help blocks viewer maximize shortcut");
                key(scroll, Qt::Key_F, Qt::ControlModifier);
                auto* hiddenFind = window.findChild<QLineEdit*>("vitreousFindInput");
                check(!hiddenFind || !hiddenFind->isVisible(), "help blocks viewer find shortcut");
                key(scroll, Qt::Key_Question, Qt::ShiftModifier, true);
                check(panel->isVisible(), "held help key does not flicker closed");
                scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
                key(scroll, Qt::Key_Escape);
                check(!panel->isVisible() && window.isVisible(), "Escape closes help and preserves viewer");
                key(&window, Qt::Key_Question, Qt::ShiftModifier);
                check(scroll->verticalScrollBar()->value() == 0, "reopening starts at top of help");
                close->click();
                check(!panel->isVisible(), "Close button dismisses help");
                key(&window, Qt::Key_Question, Qt::ShiftModifier);
                QMouseEvent outside(QEvent::MouseButtonPress, QPointF(4, 4), QPointF(4, 4),
                                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(panel, &outside);
                check(!panel->isVisible(), "outside click dismisses help");
                key(&window, Qt::Key_F, Qt::ControlModifier);
                auto* input = window.findChild<QLineEdit*>("vitreousFindInput");
                check(input && input->isVisible() && window.windowState() == state,
                      "advertised Ctrl+F opens PDF find without maximizing");
            }
            window.close();
            app.exit(passed ? 0 : 2);
        });
    });
    return app.exec();
}
