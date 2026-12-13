#import <AppKit/AppKit.h>

#include "MacApp.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QTimer>
#include <QWidget>

namespace clipitto::ui {

namespace {

NSWindow* nativeWindow(QWidget* window)
{
    // Only on the real Cocoa platform: with another one (the tests use "offscreen") winId() is not an NSView.
    // winId() creates the native window when it is not there yet, so it can be set up before it is shown.
    if (!window || QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return nil;
    }
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId()); // ARC: a bridged cast, not a plain one
    return view ? view.window : nil;
}

// Settings, confirmations, the update box, ...: without this they can open on the desktop Space, or behind
// another app, while an application-modal one blocks everything else.
class DialogKeeper : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        const QEvent::Type type = event->type();
        if ((type != QEvent::Show && type != QEvent::Hide) || event->spontaneous()) {
            return false;
        }
        QDialog* dialog = qobject_cast<QDialog*>(watched);
        if (!dialog || !dialog->isWindow()) {
            return false;
        }
        if (type == QEvent::Hide) {
            returnFocusIfNoWindow();
            return false;
        }
        showOverFullScreen(dialog); // Qt sends Show before the window is put on screen
        QTimer::singleShot(0, dialog, [dialog] {
            if (dialog->isVisible()) {
                bringAppToFront();
                dialog->raise();
                makeKeyWindow(dialog);
            }
        });
        return false;
    }
};

} // namespace

void makeBackgroundApp()
{
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    qApp->installEventFilter(new DialogKeeper(qApp));
}

void bringAppToFront()
{
    [NSApp unhideWithoutActivation]; // returnFocusIfNoWindow() hides the app
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000 // the SDK has -activate
    if (@available(macOS 14, *)) {
        // macOS 14 ignores activateIgnoringOtherApps: more often than not (cooperative activation).
        [NSApp activate];
    }
#endif
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations" // macOS 14 deprecates the argument, not the need
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
}

bool secondaryClickHeld()
{
    constexpr NSUInteger rightButton = 1u << 1; // pressedMouseButtons: bit 1 is the right button
    return ([NSEvent pressedMouseButtons] & rightButton) != 0
        || ([NSEvent modifierFlags] & NSEventModifierFlagControl) != 0;
}

void showOverFullScreen(QWidget* window)
{
    NSWindow* ns = nativeWindow(window);
    if (!ns) {
        return;
    }
    // Into the Space the user is in, also beside a full-screen app; never pulled into its own Space.
    NSWindowCollectionBehavior behavior = ns.collectionBehavior;
    behavior &= ~(NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenPrimary);
    behavior |= NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorFullScreenAuxiliary;
    ns.collectionBehavior = behavior;
}

void makeKeyWindow(QWidget* window)
{
    if (NSWindow* ns = nativeWindow(window)) {
        [ns makeKeyAndOrderFront:nil];
    }
}

void returnFocusIfNoWindow()
{
    if (QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return;
    }
    QTimer::singleShot(0, qApp, [] {
        const QWidgetList windows = QApplication::topLevelWidgets();
        for (const QWidget* window : windows) {
            if (window->isVisible() && window->windowType() != Qt::ToolTip) {
                return;
            }
        }
        if (NSApp.active) {
            [NSApp hide:nil]; // macOS activates the app that was in front
        }
    });
}

} // namespace clipitto::ui
