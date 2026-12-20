# Lua 5.4.7 (MIT) for custom object scripts. Third-party code: compiled
# without our warning set, as C++ so that Lua errors are C++ exceptions
# (no longjmp across C++ frames of the host).
file(GLOB DESTINY_LUA_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
add_library(destiny_lua STATIC ${DESTINY_LUA_SOURCES})
set_source_files_properties(${DESTINY_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
target_include_directories(destiny_lua SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(destiny_lua PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON LINKER_LANGUAGE CXX)
if(MSVC)
    target_compile_options(destiny_lua PRIVATE /W0 /TP)
else()
    target_compile_options(destiny_lua PRIVATE -w -x c++)
    target_compile_definitions(destiny_lua PRIVATE LUA_USE_POSIX)
endif()
