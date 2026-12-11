# Which commit a local or test build was made from, so two builds with the same version number can be told apart
# (Settings shows "ClipItTo 0.19.0 (build 1a2b3c4)"). A release, built from its tag, shows the version alone.
#
# Sets CLIPITTO_BUILD_ID: empty for a release (CI building a tag, or HEAD exactly on a vX.Y.Z tag) and outside a git
# checkout; otherwise the short commit id. -DCLIPITTO_BUILD_ID=... overrides it. Only for showing: the version that the
# update check compares (PROJECT_VERSION) never changes.

if(DEFINED CACHE{CLIPITTO_BUILD_ID})
    return() # chosen by hand
endif()

set(CLIPITTO_BUILD_ID "")
find_package(Git QUIET)
if(GIT_FOUND AND NOT "$ENV{GITHUB_REF_TYPE}" STREQUAL "tag")
    # safe.directory: the checkout may be on a drive whose files record no owner.
    set(_git "${GIT_EXECUTABLE}" -c safe.directory=* -C "${PROJECT_SOURCE_DIR}")
    execute_process(COMMAND ${_git} rev-parse --short=7 HEAD
                    OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _failed ERROR_QUIET)
    if(NOT _failed AND _commit)
        execute_process(COMMAND ${_git} describe --tags --exact-match --match "v[0-9]*" HEAD
                        RESULT_VARIABLE _not_on_tag OUTPUT_QUIET ERROR_QUIET)
        if(_not_on_tag)
            set(CLIPITTO_BUILD_ID "${_commit}")
        endif()
        # Configure again when HEAD moves (a commit, a branch switch), or the id goes stale.
        execute_process(COMMAND ${_git} rev-parse --symbolic-full-name HEAD
                        OUTPUT_VARIABLE _branch OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        foreach(_name HEAD packed-refs ${_branch})
            execute_process(COMMAND ${_git} rev-parse --path-format=absolute --git-path "${_name}"
                            OUTPUT_VARIABLE _path OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            if(_path AND EXISTS "${_path}")
                set_property(DIRECTORY "${PROJECT_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_path}")
            endif()
        endforeach()
    endif()
endif()
if(CLIPITTO_BUILD_ID)
    message(STATUS "Build id: ${CLIPITTO_BUILD_ID} (shown after the version; not a release)")
endif()
