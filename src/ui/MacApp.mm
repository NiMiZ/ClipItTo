    // Only on the real Cocoa platform: with another one (the tests use "offscreen") winId() is not an NSView.
    if (!window || !window->windowHandle() || QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return nil; // not created yet, or not a Mac window: nothing to change
    }#import <AppKit/AppKit.h>

#include "MacApp.h"

#include <QGuiApplication>
#include <QWidget>

namespace clipitto::ui {

namespace {

NSWindow* nativeWindow(QWidget* window)
{
    if (!window || !window->windowHandle()) {
        return nil; // not created yet: nothing to change
    }
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId()); // ARC: a bridged cast, not a plain one
    return view ? view.window : nil;
}

} // namespace

void makeBackgroundApp()
{
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
}

void bringAppToFront()
{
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

} // namespace clipitto::ui
