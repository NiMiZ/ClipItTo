# ClipItTo for iPhone (docs/ios-design.md). On a Mac with Xcode 16.4 or later:
#   cmake -S ios -B build/ios -G Xcode && open build/ios/ClipItTo.xcodeproj
cmake_minimum_required(VERSION 3.28)
set(CMAKE_SYSTEM_NAME iOS)
set(CMAKE_OSX_DEPLOYMENT_TARGET 17.0 CACHE STRING "")
project(ClipItTo VERSION 0.1.0 LANGUAGES C CXX OBJCXX Swift)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_Swift_LANGUAGE_VERSION 5)
set(CMAKE_XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY 1) # iPhone
set(CMAKE_XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE NO)
set(CMAKE_XCODE_ATTRIBUTE_SWIFT_STRICT_CONCURRENCY targeted)
set(CLIPITTO_IOS_ID io.github.nimiz.clipitto)
set(CLIPITTO_IOS_BUILD 1 CACHE STRING "Build number; TestFlight takes each only once")
set(CLIPITTO_IOS_TEAM "" CACHE STRING "Apple's team ID, to install on an iPhone")
if(CLIPITTO_IOS_TEAM)
    set(CMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM ${CLIPITTO_IOS_TEAM})
    set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic)
endif()

set(repo ${CMAKE_CURRENT_SOURCE_DIR}/..)
include(${repo}/cmake/Monocypher.cmake)

add_library(clipitto_link STATIC Bridge/PhoneLinkBridge.h Bridge/PhoneLinkBridge.mm
    ${repo}/src/phonelink/PhoneLink.h ${repo}/src/phonelink/PhoneLink.cpp)
target_include_directories(clipitto_link PUBLIC Bridge PRIVATE ${repo}/src/phonelink)
target_link_libraries(clipitto_link PRIVATE clipitto_monocypher)
target_compile_options(clipitto_link PRIVATE -Wall -Wextra $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)

set(resources App/Assets.xcassets App/PrivacyInfo.xcprivacy)
add_executable(ClipItTo MACOSX_BUNDLE
    App/ClipItToApp.swift App/ContentView.swift App/Keychain.swift App/Link.swift App/Model.swift App/PairingCode.swift
    App/PairView.swift App/Scanner.swift App/Snapshot.swift App/Store.swift ${resources})
set_source_files_properties(${resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_link_libraries(ClipItTo PRIVATE clipitto_link)
set_target_properties(ClipItTo PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/App/Info.plist.in
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${CLIPITTO_IOS_ID}
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER ${CMAKE_CURRENT_SOURCE_DIR}/Bridge/PhoneLinkBridge.h
    XCODE_ATTRIBUTE_ENABLE_TESTABILITY[variant=Debug] YES
    XCODE_ATTRIBUTE_SKIP_INSTALL NO # or an archive holds no app
    XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)"
    XCODE_GENERATE_SCHEME ON)

# Not xctest_add_bundle(): it does not know iOS. The scheme ClipItTo runs both.
function(clipitto_ios_tests name kind)
    add_library(${name} MODULE ${ARGN})
    add_dependencies(${name} ClipItTo)
    set_target_properties(${name} PROPERTIES
        BUNDLE TRUE
        XCTEST TRUE
        XCTEST_TESTEE ClipItTo
        XCODE_PRODUCT_TYPE com.apple.product-type.bundle.${kind}
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${CLIPITTO_IOS_ID}.${name}
        XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE YES)
endfunction()
clipitto_ios_tests(AppTests unit-test Tests/AppTests.swift)
set_target_properties(AppTests PROPERTIES
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER ${CMAKE_CURRENT_SOURCE_DIR}/Bridge/PhoneLinkBridge.h
    XCODE_ATTRIBUTE_TEST_HOST "$(BUILT_PRODUCTS_DIR)/ClipItTo.app/ClipItTo"
    XCODE_ATTRIBUTE_BUNDLE_LOADER "$(TEST_HOST)")
clipitto_ios_tests(ScreenTests ui-testing UITests/ScreenTests.swift)
set_target_properties(ScreenTests PROPERTIES XCODE_ATTRIBUTE_TEST_TARGET_NAME ClipItTo)
