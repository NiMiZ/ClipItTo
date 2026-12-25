# The encrypted link between the PC and a paired phone. No Qt: android/app/src/main/cpp compiles the same file.
add_library(clipitto_phonelink STATIC PhoneLink.cpp PhoneLink.h)
target_include_directories(clipitto_phonelink PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(clipitto_phonelink PRIVATE clipitto_monocypher)
clipitto_set_warnings(clipitto_phonelink)
