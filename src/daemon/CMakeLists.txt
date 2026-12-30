# Daemon logic as a portable library, so tests can drive it in-process on every platform.
add_library(clipitto_daemon_lib STATIC
    Daemon.cpp Daemon.h
    DaemonSelfTest.cpp
    DaemonPhone.cpp
    DaemonTranslateSelection.cpp
    SelectionCheck.h
    DaemonUpdate.cpp
    GnomeShortcut.cpp GnomeShortcut.h
    LoginItem.cpp LoginItem.h
    SyncService.cpp SyncService.h
    PhoneSync.cpp PhoneSync.h
    RunOn.h
    Notify.cpp Notify.h
    TranslateCheck.cpp TranslateCheck.h
)
# "Ignore while gaming" (see GameWatcher.h): the full-screen check is Windows only.
target_sources(clipitto_daemon_lib PRIVATE GameWatcher.cpp GameWatcher.h)
if(WIN32)
    target_sources(clipitto_daemon_lib PRIVATE GameWatcher_win.cpp)
    target_link_libraries(clipitto_daemon_lib PRIVATE Shell32)
    # Windows' own Win+V, turned off while it is ClipItTo's shortcut.
    target_sources(clipitto_daemon_lib PRIVATE WindowsClipboardKey.cpp WindowsClipboardKey.h)
    target_link_libraries(clipitto_daemon_lib PRIVATE Advapi32)
else()
    target_sources(clipitto_daemon_lib PRIVATE GameWatcher_none.cpp)
endif()
target_include_directories(clipitto_daemon_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(clipitto_daemon_lib PUBLIC clipitto_core clipitto_capture clipitto_translate clipitto_output clipitto_ui clipitto_phone Qt6::Concurrent)
clipitto_set_warnings(clipitto_daemon_lib)
if(APPLE)
    target_compile_options(clipitto_daemon_lib PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
endif()

# WIN32: a GUI-subsystem program on Windows (no console window); ignored elsewhere.
qt_add_executable(clipitto-daemon WIN32 main.cpp)
if(WIN32)
    # The icon of the program, the Start menu entry and the shortcuts (without it Windows shows a blank window).
    clipitto_add_windows_resource(clipitto-daemon "ClipItTo clipboard history")
endif()
target_link_libraries(clipitto-daemon PRIVATE clipitto_daemon_lib Qt6::Widgets)
target_compile_definitions(clipitto-daemon PRIVATE CLIPITTO_VERSION="${PROJECT_VERSION}")
clipitto_add_build_id(clipitto-daemon) # the commit, read at build time (cmake/BuildId.cmake)
# Windows Hello for password copies (see WindowsHello.h): C++/WinRT on Windows.
target_sources(clipitto_daemon_lib PRIVATE WindowsHello.h)
if(WIN32)
    target_sources(clipitto_daemon_lib PRIVATE WindowsHello_win.cpp SignInStart_win.cpp SignInStart.h)
    target_link_libraries(clipitto_daemon_lib PRIVATE WindowsApp)
elseif(APPLE)
    target_sources(clipitto_daemon_lib PRIVATE WindowsHello_mac.mm)
    target_link_libraries(clipitto_daemon_lib PRIVATE "-framework LocalAuthentication" "-framework Security" "-framework Foundation")
elseif(CLIPITTO_DBUS AND Qt6Keychain_FOUND)
    # Linux: a fingerprint through fprintd (D-Bus) gating a key in the Secret Service keyring.
    target_sources(clipitto_daemon_lib PRIVATE WindowsHello_linux.cpp)
else()
    target_sources(clipitto_daemon_lib PRIVATE WindowsHello_none.cpp)
endif()
# Screen lock and sleep events, one implementation per platform (see ScreenLockWatcher.h).
target_sources(clipitto_daemon_lib PRIVATE ScreenLockWatcher.h)
if(WIN32)
    target_sources(clipitto_daemon_lib PRIVATE ScreenLockWatcher_win.cpp)
    target_link_libraries(clipitto_daemon_lib PRIVATE Wtsapi32 User32)
elseif(APPLE)
    target_sources(clipitto_daemon_lib PRIVATE ScreenLockWatcher_mac.mm)
    target_link_libraries(clipitto_daemon_lib PRIVATE "-framework AppKit" "-framework Foundation")
elseif(CLIPITTO_DBUS)
    target_sources(clipitto_daemon_lib PRIVATE ScreenLockWatcher_dbus.cpp ScreenLockWatcher_dbus.h)
else()
    target_sources(clipitto_daemon_lib PRIVATE ScreenLockWatcher_none.cpp)
endif()
# The history key's keyring, one implementation per platform (see SystemKeyStore.h).
target_sources(clipitto_daemon_lib PRIVATE SystemKeyStore.h)
if(WIN32)
    target_sources(clipitto_daemon_lib PRIVATE SystemKeyStore_win.cpp)
    target_link_libraries(clipitto_daemon_lib PRIVATE Advapi32) # Cred*W
elseif(APPLE)
    # The macOS Keychain (Security.framework): no extra library.
    target_sources(clipitto_daemon_lib PRIVATE SystemKeyStore_mac.mm)
    target_link_libraries(clipitto_daemon_lib PRIVATE "-framework Security" "-framework Foundation")
elseif(Qt6Keychain_FOUND)
    target_sources(clipitto_daemon_lib PRIVATE SystemKeyStore_linux.cpp KeychainKeyStore.cpp KeychainKeyStore.h)
    target_link_libraries(clipitto_daemon_lib PRIVATE Qt6Keychain::Qt6Keychain)
else()
    target_sources(clipitto_daemon_lib PRIVATE SystemKeyStore_none.cpp)
endif()
if(CLIPITTO_DBUS)
    # The freedesktop notification service (Notify.cpp).
    target_compile_definitions(clipitto_daemon_lib PRIVATE CLIPITTO_NOTIFY_DBUS)
    target_link_libraries(clipitto_daemon_lib PRIVATE Qt6::DBus)
    # Linux: D-Bus control channel and the GNOME Shell extension.
    target_compile_definitions(clipitto-daemon PRIVATE CLIPITTO_USE_DBUS)
    target_link_libraries(clipitto-daemon PRIVATE clipitto_ipc)
else()
    # Windows (and builds without D-Bus): local socket / named pipe.
    target_link_libraries(clipitto-daemon PRIVATE clipitto_localipc)
endif()
if(UNIX)
    target_sources(clipitto-daemon PRIVATE UnixSignals.cpp UnixSignals.h)
endif()
if(WIN32)
    target_sources(clipitto-daemon PRIVATE WindowsHotkey.cpp WindowsHotkey.h)
elseif(APPLE)
    target_sources(clipitto-daemon PRIVATE MacHotkey.mm MacHotkey.h)
    target_link_libraries(clipitto-daemon PRIVATE "-framework Carbon")
endif()
target_sources(clipitto-daemon PRIVATE GlobalHotkey.h)
clipitto_set_warnings(clipitto-daemon)
