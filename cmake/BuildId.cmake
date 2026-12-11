# Which commit a local or test build was made from, so two builds with the same version number can be told apart
# (Settings shows "ClipItTo 0.19.0 (build 1a2b3c4)"). A release, built from its tag, shows the version alone.
#
# Read at build time, not at configure time, so a commit or a branch switch does not make CMake configure again: the
# target clipitto-build-id runs WriteBuildId.cmake on every build, which rewrites BuildId.cpp only when the id changed
# (then only that small file is compiled again and the daemon relinked).
#
# The id is empty for a release (CI building a tag, or HEAD exactly on a vX.Y.Z tag) and outside a git checkout;
# otherwise the short commit id. -DCLIPITTO_BUILD_ID=... overrides it. Only for showing: the version that the update
# check compares (PROJECT_VERSION) never changes.
#
# clipitto_add_build_id(<target>): adds the generated file, which defines clipitto::buildId() (see BuildInfo.h).

set(_clipitto_build_id_script "${CMAKE_CURRENT_LIST_DIR}/WriteBuildId.cmake")

function(clipitto_add_build_id target)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/BuildId.cpp")
    set(args -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DOUT=${out})
    if(DEFINED CACHE{CLIPITTO_BUILD_ID})
        list(APPEND args "-DOVERRIDE=${CLIPITTO_BUILD_ID}" -DHAS_OVERRIDE=ON) # chosen by hand
    endif()
    find_package(Git QUIET)
    if(GIT_FOUND)
        list(APPEND args "-DGIT=${GIT_EXECUTABLE}")
    endif()
    # BYPRODUCTS: Ninja checks the file's time after the step, so an unchanged file compiles nothing.
    add_custom_target(clipitto-build-id
        COMMAND ${CMAKE_COMMAND} ${args} -P "${_clipitto_build_id_script}"
        BYPRODUCTS "${out}"
        COMMENT "" VERBATIM)
    target_sources(${target} PRIVATE "${out}")
    add_dependencies(${target} clipitto-build-id)
endfunction()
