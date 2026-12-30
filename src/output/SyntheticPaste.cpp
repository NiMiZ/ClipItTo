#include "SyntheticPaste.h"

#include <QFileInfo>
#include <QGuiApplication>

#include <algorithm>
#include <vector>

// Platform headers define macros (None, Bool, KeyPress, ...) that clash with Qt: include last.
#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include "MacPaste.h"
#elif defined(CLIPITTO_HAVE_XTEST)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#endif

namespace clipitto {

#if defined(Q_OS_WIN)

namespace {

HWND g_pasteTarget = nullptr;
HWND g_lastOther = nullptr; // the window of another program that was in front last (watchPasteTarget)
PasteTarget g_target = PasteTarget::unsupported(); // what to call it: executable name and window class, no title

QStringList namesOf(HWND window)
{
    QStringList ids;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
        wchar_t path[MAX_PATH * 2] = {};
        DWORD size = DWORD(sizeof(path) / sizeof(path[0]));
        if (QueryFullProcessImageNameW(handle, 0, path, &size)) {
            ids << QFileInfo(QString::fromWCharArray(path, int(size))).completeBaseName();
        }
        CloseHandle(handle);
    }
    wchar_t cls[256] = {};
    const int length = GetClassNameW(window, cls, int(sizeof(cls) / sizeof(cls[0])));
    if (length > 0) {
        ids << QString::fromWCharArray(cls, length);
    }
    return ids;
}

bool isOwn(HWND window)
{
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    return process == GetCurrentProcessId();
}

void CALLBACK noteForeground(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD)
{
    if (window && !isOwn(window) && !isPassingWindow(namesOf(window))) {
        g_lastOther = window;
    }
}

void setTarget(HWND window)
{
    g_pasteTarget = window;
    const QStringList ids = namesOf(window);
    g_target = ids.isEmpty() ? PasteTarget::unknown() : PasteTarget::known(ids);
}

// In front: the remembered window itself, or a dialog of it.
bool targetIsInFront()
{
    const HWND front = GetForegroundWindow();
    return front && (front == g_pasteTarget || GetAncestor(front, GA_ROOTOWNER) == GetAncestor(g_pasteTarget, GA_ROOTOWNER));
}

// False when the window the user came from is gone, was never seen, or does not come to the front: Windows has put some
// other window there, and neither a password nor a text with Enter in it must go to that one.
bool bringTargetToFront()
{
    if (!g_pasteTarget || !IsWindow(g_pasteTarget)) {
        return false;
    }
    if (targetIsInFront()) {
        return true;
    }
    SetForegroundWindow(g_pasteTarget); // allowed: our process had the foreground until the popup hid a moment ago
    for (int tries = 0; tries < 10 && !targetIsInFront(); ++tries) {
        Sleep(10); // rarely needed: the switch between two programs may take a moment
    }
    return targetIsInFront();
}

// With the scan code, as from a real keyboard: a web page or an Electron program gets the key's place ("KeyV") from it,
// and on a Hebrew keyboard, where V types another letter, that is all it has to know Ctrl+V by.
INPUT keyInput(WORD vk, DWORD flags)
{
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = flags;
    return in;
}

} // namespace

bool isPassingWindow(const QStringList& names)
{
    static const QStringList passing = {
        QStringLiteral("Shell_TrayWnd"), QStringLiteral("Shell_SecondaryTrayWnd"), // the taskbar
        QStringLiteral("NotifyIconOverflowWindow"), QStringLiteral("TopLevelWindowForOverflowXamlIsland"), // hidden tray icons
        QStringLiteral("ForegroundStaging"), QStringLiteral("MultitaskingViewFrame"), QStringLiteral("TaskSwitcherWnd"),
        QStringLiteral("XamlExplorerHostIslandWindow"), // Alt+Tab, Win+Tab
        QStringLiteral("StartMenuExperienceHost"), QStringLiteral("ShellExperienceHost"),
        QStringLiteral("CredentialUIBroker"), QStringLiteral("LockApp"), QStringLiteral("LogonUI"),
    };
    return std::ranges::any_of(names, [](const QString& name) { return passing.contains(name, Qt::CaseInsensitive); });
}

void watchPasteTarget()
{
    noteForeground(nullptr, 0, GetForegroundWindow(), 0, 0, 0, 0);
    // Called from our event loop, for as long as the process runs.
    SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, noteForeground, 0, 0,
                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void rememberPasteTarget()
{
    HWND window = GetForegroundWindow();
    if (!window || isOwn(window) || isPassingWindow(namesOf(window))) {
        window = g_lastOther;
    }
    if (window) {
        setTarget(window);
    } else if (g_target.state == PasteTarget::State::Unsupported) {
        g_target = PasteTarget::unknown(); // nothing seen yet; else the previous one is kept
    }
}

void rememberFrontAsPasteTarget()
{
    setTarget(GetForegroundWindow());
}

PasteTarget rememberedPasteTarget()
{
    return g_target;
}

bool pasteWithSyntheticKeys(PasteKeys keys)
{
    if (!bringTargetToFront()) {
        return false;
    }

    const bool shiftInsert = keys == PasteKeys::ShiftInsert;
    const WORD key = shiftInsert ? VK_INSERT : 'V';
    const DWORD keyFlags = shiftInsert ? KEYEVENTF_EXTENDEDKEY : 0; // Insert is an extended key
    WORD modifiers[2] = {WORD(shiftInsert ? VK_SHIFT : VK_CONTROL), 0};
    if (keys == PasteKeys::CtrlShiftV) {
        modifiers[1] = VK_SHIFT;
    }
    const UINT count = modifiers[1] ? 2 : 1;

    // Modifiers down, key down, key up, modifiers up (reverse order).
    INPUT inputs[6] = {};
    UINT n = 0;
    const auto add = [&](WORD vk, DWORD flags) { inputs[n++] = keyInput(vk, flags); };
    for (UINT i = 0; i < count; ++i) {
        add(modifiers[i], 0);
    }
    add(key, keyFlags);
    add(key, keyFlags | KEYEVENTF_KEYUP);
    for (UINT i = count; i-- > 0;) {
        add(modifiers[i], KEYEVENTF_KEYUP);
    }
    return SendInput(n, inputs, sizeof(INPUT)) == n;
}

bool canTypeText()
{
    return true;
}

TypeResult typeWithSyntheticKeys(QStringView piece, bool first)
{
    static HWND typeTarget = nullptr;
    if (first) {
        typeTarget = nullptr;
        if (!bringTargetToFront()) {
            return TypeResult::TargetLost;
        }
        typeTarget = GetForegroundWindow();
    }
    if (!typeTarget || GetForegroundWindow() != typeTarget) {
        return TypeResult::TargetLost;
    }
    std::vector<INPUT> inputs;
    inputs.reserve(size_t(piece.size()) * 2);
    const auto press = [&inputs](WORD vk, WORD unicode) {
        for (const DWORD up : {DWORD(0), DWORD(KEYEVENTF_KEYUP)}) {
            INPUT in = keyInput(vk, up);
            if (vk == 0) {
                in.ki.wScan = unicode;
                in.ki.dwFlags |= KEYEVENTF_UNICODE;
            }
            inputs.push_back(in);
        }
    };
    for (const QChar c : piece) {
        if (c == QLatin1Char('\r')) {
            continue; // \r\n is one Enter
        }
        if (c == QLatin1Char('\n')) {
            press(VK_RETURN, 0);
        } else if (c == QLatin1Char('\t')) {
            press(VK_TAB, 0);
        } else {
            press(0, c.unicode()); // a character outside the BMP goes out as its two halves, which Windows joins
        }
    }
    if (inputs.empty()) {
        return TypeResult::Sent;
    }
    const UINT count = UINT(inputs.size());
    const UINT sent = SendInput(count, inputs.data(), sizeof(INPUT));
    SecureZeroMemory(inputs.data(), inputs.size() * sizeof(INPUT)); // the text is not left in freed memory
    return sent == count ? TypeResult::Sent : TypeResult::TargetLost;
}

bool copyWithSyntheticKeys()
{
    INPUT inputs[4] = {};
    const WORD keys[4] = {VK_CONTROL, 'C', 'C', VK_CONTROL};
    for (int i = 0; i < 4; ++i) {
        inputs[i] = keyInput(keys[i], i >= 2 ? KEYEVENTF_KEYUP : 0);
    }
    return SendInput(4, inputs, sizeof(INPUT)) == 4;
}

bool modifierKeysHeld()
{
    for (const int vk : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN}) {
        if (GetAsyncKeyState(vk) & 0x8000) {
            return true;
        }
    }
    return false;
}

qint64 clipboardChangeCount()
{
    return qint64(GetClipboardSequenceNumber());
}

std::optional<bool> clipboardKnownEmpty()
{
    // Needs no OpenClipboard, so another program holding the clipboard open can't make a full one look empty.
    return CountClipboardFormats() == 0;
}

bool foregroundIsTerminal()
{
    wchar_t cls[256] = {};
    const int length = GetClassNameW(GetForegroundWindow(), cls, int(sizeof(cls) / sizeof(cls[0])));
    const QString name = QString::fromWCharArray(cls, length > 0 ? length : 0);
    return name == QLatin1String("ConsoleWindowClass") || name == QLatin1String("CASCADIA_HOSTING_WINDOW_CLASS")
        || name == QLatin1String("mintty") || name == QLatin1String("VirtualConsoleClass");
}

#elif defined(Q_OS_MACOS)

void rememberPasteTarget()
{
    macRememberPasteTarget();
}

void watchPasteTarget()
{
    macWatchPasteTarget();
}

void rememberFrontAsPasteTarget()
{
    macRememberFrontAsPasteTarget();
}

PasteTarget rememberedPasteTarget()
{
    // The app is known (NSWorkspace) but ⌘V is the paste key of every Mac app, terminals included:
    // there is nothing to choose.
    return PasteTarget::unsupported();
}

bool pasteWithSyntheticKeys(PasteKeys)
{
    return macPasteCommandV(); // always ⌘V: Ctrl+V / Shift+Insert are not Mac paste keys
}

bool canTypeText()
{
    return false;
}

TypeResult typeWithSyntheticKeys(QStringView, bool)
{
    return TypeResult::Unsupported;
}

bool copyWithSyntheticKeys()
{
    return macCopyCommandC();
}

bool modifierKeysHeld()
{
    return macModifierKeysHeld();
}

qint64 clipboardChangeCount()
{
    return macPasteboardChangeCount();
}

bool foregroundIsTerminal()
{
    return false; // ⌘C copies in a Mac terminal; it never stops a program
}

#elif defined(CLIPITTO_HAVE_XTEST)

namespace {

PasteTarget g_target = PasteTarget::unsupported();

int ignoreXError(Display*, XErrorEvent*)
{
    return 0; // the window went away meanwhile: no name, no crash
}

// The WM_CLASS of the window that has the focus: instance and class names ("xterm", "XTerm").
QStringList activeWindowClass(Display* display)
{
    QStringList ids;
    const Atom property = XInternAtom(display, "_NET_ACTIVE_WINDOW", True);
    if (property == 0) {
        return ids; // no EWMH window manager
    }
    Atom type = 0;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    Window window = 0;
    if (XGetWindowProperty(display, DefaultRootWindow(display), property, 0, 1, False, XA_WINDOW, &type, &format,
                           &count, &remaining, &data)
            == Success
        && data) {
        if (count == 1 && format == 32) {
            window = *reinterpret_cast<Window*>(data);
        }
        XFree(data);
    }
    XClassHint hint{nullptr, nullptr};
    if (window != 0 && XGetClassHint(display, window, &hint) != 0) {
        if (hint.res_name) {
            ids << QString::fromLocal8Bit(hint.res_name);
        }
        if (hint.res_class) {
            ids << QString::fromLocal8Bit(hint.res_class);
        }
    }
    if (hint.res_name) {
        XFree(hint.res_name);
    }
    if (hint.res_class) {
        XFree(hint.res_class);
    }
    return ids;
}

} // namespace

void rememberPasteTarget()
{
    auto* x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    Display* display = x11 ? x11->display() : nullptr;
    // On a Wayland session the X server only knows the XWayland windows: its "active window" would be wrong
    // for every other app, so say nothing rather than guess.
    if (!display || qgetenv("XDG_SESSION_TYPE") == "wayland" || !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) {
        g_target = PasteTarget::unsupported();
        return;
    }
    XErrorHandler previous = XSetErrorHandler(ignoreXError);
    const QStringList ids = activeWindowClass(display);
    XSync(display, False);
    XSetErrorHandler(previous);
    // Our own popup (already open) is no target: keep the previous one.
    if (ids.contains(QLatin1String("clipitto"), Qt::CaseInsensitive)
        || ids.contains(QLatin1String("clipitto-daemon"), Qt::CaseInsensitive)) {
        if (g_target.state == PasteTarget::State::Unsupported) {
            g_target = PasteTarget::unknown();
        }
        return;
    }
    g_target = ids.isEmpty() ? PasteTarget::unknown() : PasteTarget::known(ids);
}

void watchPasteTarget() {}

void rememberFrontAsPasteTarget()
{
    rememberPasteTarget();
}

PasteTarget rememberedPasteTarget()
{
    return g_target;
}

bool pasteWithSyntheticKeys(PasteKeys keys)
{
    auto* x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    Display* display = x11 ? x11->display() : nullptr;
    if (!display) {
        return false;
    }
    const KeySym modifier = keys == PasteKeys::ShiftInsert ? XK_Shift_L : XK_Control_L;
    const KeySym key = keys == PasteKeys::ShiftInsert ? XK_Insert : XK_v;
    const KeyCode modifierCode = XKeysymToKeycode(display, modifier);
    const KeyCode extraCode = keys == PasteKeys::CtrlShiftV ? XKeysymToKeycode(display, XK_Shift_L) : KeyCode(0);
    const KeyCode keyCode = XKeysymToKeycode(display, key);
    if (!modifierCode || !keyCode || (keys == PasteKeys::CtrlShiftV && !extraCode)) {
        return false;
    }
    XTestFakeKeyEvent(display, modifierCode, True, CurrentTime);
    if (extraCode) {
        XTestFakeKeyEvent(display, extraCode, True, CurrentTime);
    }
    XTestFakeKeyEvent(display, keyCode, True, CurrentTime);
    XTestFakeKeyEvent(display, keyCode, False, CurrentTime);
    if (extraCode) {
        XTestFakeKeyEvent(display, extraCode, False, CurrentTime);
    }
    XTestFakeKeyEvent(display, modifierCode, False, CurrentTime);
    XFlush(display);
    return true;
}

bool canTypeText()
{
    return false; // XTest presses keys of the current layout only: a text in another script would come out wrong
}

TypeResult typeWithSyntheticKeys(QStringView, bool)
{
    return TypeResult::Unsupported;
}

// Linux reads the selection itself (the PRIMARY selection): no keys are pressed for it.
bool copyWithSyntheticKeys()
{
    return false;
}

bool modifierKeysHeld()
{
    auto* x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    Display* display = x11 ? x11->display() : nullptr;
    if (!display) {
        return false;
    }
    Window root = 0;
    Window child = 0;
    int rootX = 0;
    int rootY = 0;
    int x = 0;
    int y = 0;
    unsigned int mask = 0;
    XQueryPointer(display, DefaultRootWindow(display), &root, &child, &rootX, &rootY, &x, &y, &mask);
    return (mask & (ShiftMask | ControlMask | Mod1Mask | Mod4Mask)) != 0; // Mod1: Alt, Mod4: Super
}

qint64 clipboardChangeCount()
{
    return -1;
}

bool foregroundIsTerminal()
{
    return false;
}

#else

void rememberPasteTarget() {}
void watchPasteTarget() {}
void rememberFrontAsPasteTarget() {}

PasteTarget rememberedPasteTarget()
{
    return PasteTarget::unsupported();
}

bool pasteWithSyntheticKeys(PasteKeys)
{
    return false;
}

bool canTypeText()
{
    return false;
}

TypeResult typeWithSyntheticKeys(QStringView, bool)
{
    return TypeResult::Unsupported;
}

bool copyWithSyntheticKeys()
{
    return false;
}

bool modifierKeysHeld()
{
    return false;
}

qint64 clipboardChangeCount()
{
    return -1;
}

bool foregroundIsTerminal()
{
    return false;
}

#endif

#if !defined(Q_OS_WIN)
// One answer for every other platform: an empty clipboard can't be told there from one that is busy or may not be read.
std::optional<bool> clipboardKnownEmpty()
{
    return std::nullopt;
}
#endif

} // namespace clipitto
