#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h>

#include "MacPaste.h"

#include <initializer_list>

#include <unistd.h>

namespace clipitto {

namespace {

NSRunningApplication* g_target = nil; // where the paste goes
NSRunningApplication* g_lastOther = nil; // the other app that was in front last (macWatchPasteTarget)

bool isOther(NSRunningApplication* app)
{
    return app && app.processIdentifier != getpid();
}

constexpr CGKeyCode kKeyV = 9; // kVK_ANSI_V, where QWERTY has V
constexpr CGKeyCode kKeyC = 8; // kVK_ANSI_C

// The key that types "v" with ⌘ held in the layout in use. It is not the same key everywhere: Dvorak
// has V elsewhere, while "Dvorak - QWERTY ⌘" and the non-Latin layouts keep it where QWERTY does.
// The key that types `letter` ("v" or "c") with ⌘ held, as pasteKeyCode() below does for "v".
CGKeyCode commandKeyCode(UniChar letter, CGKeyCode qwerty)
{
    TISInputSourceRef input = TISCopyCurrentKeyboardLayoutInputSource();
    if (!input) {
        return qwerty;
    }
    CGKeyCode found = qwerty;
    if (CFDataRef data = static_cast<CFDataRef>(TISGetInputSourceProperty(input, kTISPropertyUnicodeKeyLayoutData))) {
        const UCKeyboardLayout* layout = reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(data));
        const auto types = [layout, letter](CGKeyCode code) {
            UInt32 dead = 0;
            UniChar chars[4] = {};
            UniCharCount length = 0;
            return UCKeyTranslate(layout, code, kUCKeyActionDown, cmdKey >> 8, LMGetKbdType(),
                                  kUCKeyTranslateNoDeadKeysMask, &dead, 4, &length, chars)
                    == noErr
                && length == 1 && (chars[0] == letter || chars[0] == UniChar(letter - u'a' + u'A'));
        };
        if (!types(qwerty)) {
            for (CGKeyCode code = 0; code <= 50; ++code) {
                if (types(code)) {
                    found = code;
                    break;
                }
            }
        }
    }
    CFRelease(input);
    return found;
}

CGKeyCode pasteKeyCode()
{
    TISInputSourceRef input = TISCopyCurrentKeyboardLayoutInputSource();
    if (!input) {
        return kKeyV;
    }
    CGKeyCode found = kKeyV;
    if (CFDataRef data = static_cast<CFDataRef>(TISGetInputSourceProperty(input, kTISPropertyUnicodeKeyLayoutData))) {
        const UCKeyboardLayout* layout = reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(data));
        const auto typesV = [layout](CGKeyCode code) {
            UInt32 dead = 0;
            UniChar chars[4] = {};
            UniCharCount length = 0;
            return UCKeyTranslate(layout, code, kUCKeyActionDown, cmdKey >> 8, LMGetKbdType(),
                                  kUCKeyTranslateNoDeadKeysMask, &dead, 4, &length, chars)
                    == noErr
                && length == 1 && (chars[0] == 'v' || chars[0] == 'V');
        };
        if (!typesV(kKeyV)) {
            for (CGKeyCode code = 0; code <= 50; ++code) { // the character keys
                if (typesV(code)) {
                    found = code;
                    break;
                }
            }
        }
    }
    CFRelease(input);
    return found;
}

void pressCommand(CGKeyCode key)
{
    CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    for (const bool down : {true, false}) {
        CGEventRef event = CGEventCreateKeyboardEvent(source, key, down);
        CGEventSetFlags(event, kCGEventFlagMaskCommand);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
    }
    if (source) {
        CFRelease(source);
    }
}

void pressCommandV()
{
    pressCommand(pasteKeyCode());
}

} // namespace

bool macCopyCommandC()
{
    if (!AXIsProcessTrusted()) {
        NSDictionary* options = @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES};
        AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)options);
        return false;
    }
    pressCommand(commandKeyCode(u'c', kKeyC)); // to the app in front: the shortcut does not change it
    return true;
}

bool macModifierKeysHeld()
{
    const CGEventFlags flags = CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState);
    return (flags & (kCGEventFlagMaskCommand | kCGEventFlagMaskAlternate | kCGEventFlagMaskControl | kCGEventFlagMaskShift)) != 0;
}

long long macPasteboardChangeCount()
{
    return (long long)[NSPasteboard generalPasteboard].changeCount;
}

void macRememberPasteTarget()
{
    NSRunningApplication* front = [NSWorkspace sharedWorkspace].frontmostApplication;
    if (isOther(front)) {
        g_target = front;
    } else if (g_lastOther) {
        g_target = g_lastOther; // our own popup is no target
    }
}

void macWatchPasteTarget()
{
    NSWorkspace* workspace = [NSWorkspace sharedWorkspace];
    if (isOther(workspace.frontmostApplication)) {
        g_lastOther = workspace.frontmostApplication;
    }
    // For as long as the process runs.
    [workspace.notificationCenter addObserverForName:NSWorkspaceDidActivateApplicationNotification
                                              object:nil
                                               queue:[NSOperationQueue mainQueue]
                                          usingBlock:^(NSNotification* note) {
                                              NSRunningApplication* app = note.userInfo[NSWorkspaceApplicationKey];
                                              if (isOther(app)) {
                                                  g_lastOther = app;
                                              }
                                          }];
}

void macRememberFrontAsPasteTarget()
{
    g_target = [NSWorkspace sharedWorkspace].frontmostApplication;
}

bool macAccessibilityGranted()
{
    return AXIsProcessTrusted();
}

bool macPasteCommandV()
{
    if (!AXIsProcessTrusted()) {
        // Ask: macOS shows its permission dialog (and lists ClipItTo in the Accessibility pane).
        NSDictionary* options = @{(__bridge id)kAXTrustedCheckOptionPrompt : @YES};
        AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)options);
        return false;
    }
    NSRunningApplication* target = g_target;
    if (target.terminated) {
        return false; // the keys would go to whichever app is in front now
    }
    const bool wait = target && !target.active;
    if (target) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [target activateWithOptions:NSApplicationActivateIgnoringOtherApps];
#pragma clang diagnostic pop
    }
    if (wait) {
        // Activation is asynchronous: keys sent now could still reach the app that was in front.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            pressCommandV();
        });
    } else {
        pressCommandV();
    }
    return true;
}

} // namespace clipitto
