cmake_minimum_required(VERSION 3.21)
project(CryPerformanceDebug LANGUAGES CXX)

# Code Modification - Performance Debug: Build against the installed Win64 engine ABI without rebuilding engine targets.
set(CRYENGINE_ROOT "" CACHE PATH "Root of the matching CRYENGINE 5.7.1 source tree")
set(CRYENGINE_PROFILE_BUILD "" CACHE PATH "Existing engine build directory containing ProjectEngineDefineOverrides.h")
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use Visual Studio MSVC x64.")
endif()
set(CMAKE_CONFIGURATION_TYPES "Profile;Release" CACHE STRING "" FORCE)
set(CMAKE_MODULE_LINKER_FLAGS_PROFILE "" CACHE STRING "Profile module link flags")
if(NOT EXISTS "${CRYENGINE_ROOT}/Code/CryEngine/CryCommon/CrySystem/ICryPlugin.h"
   OR NOT EXISTS "${CRYENGINE_PROFILE_BUILD}/ProjectEngineDefineOverrides.h")
    message(FATAL_ERROR "Set CRYENGINE_ROOT and CRYENGINE_PROFILE_BUILD to the matching configured engine.")
endif()


# Capture group members so a custom pre-preset baseline can be restored.
set(group_header "#pragma once\n")
foreach(group IN ITEMS ObjectDetail Shadows Texture Particles)
    set(group_cfg "${CRYENGINE_ROOT}/Engine/Config/CVarGroups/sys_spec_${group}.cfg")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${group_cfg}")
    file(STRINGS "${group_cfg}" entries REGEX "^[A-Za-z_][A-Za-z_0-9]*[ \t]*=")
    list(TRANSFORM entries REPLACE "^([A-Za-z_][A-Za-z_0-9]*).*" "\\1")
    list(REMOVE_DUPLICATES entries)
    list(JOIN entries "\", \"" keys)
    string(APPEND group_header "constexpr const char* group${group}[] = { \"${keys}\" };\n")
endforeach()
# Code Modification - Low Preset Full Spec: The Low preset applies sys_spec_Full 1, the start of the reference performance list.
# groupFull lists the member groups named in sys_spec_Full.cfg first, then every CVar of their own .cfg files, so the plugin can
# capture the pre-preset values and restore the member groups before their CVars. groupFullMemberCount is the number of members.
set(full_cfg "${CRYENGINE_ROOT}/Engine/Config/CVarGroups/sys_spec_Full.cfg")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${full_cfg}")
file(STRINGS "${full_cfg}" full_members REGEX "^sys_spec_[A-Za-z_0-9]*[ \t]*=")
list(TRANSFORM full_members REPLACE "^([A-Za-z_][A-Za-z_0-9]*).*" "\\1")
list(REMOVE_DUPLICATES full_members)
list(LENGTH full_members full_member_count)
set(full_keys ${full_members})
foreach(member IN LISTS full_members)
    set(member_cfg "${CRYENGINE_ROOT}/Engine/Config/CVarGroups/${member}.cfg")
    if(NOT EXISTS "${member_cfg}")
        message(FATAL_ERROR "sys_spec_Full.cfg names ${member}, but ${member_cfg} is missing.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${member_cfg}")
    file(STRINGS "${member_cfg}" entries REGEX "^[A-Za-z_][A-Za-z_0-9]*[ \t]*=")
    list(TRANSFORM entries REPLACE "^([A-Za-z_][A-Za-z_0-9]*).*" "\\1")
    list(APPEND full_keys ${entries})
endforeach()
list(REMOVE_DUPLICATES full_keys)
list(JOIN full_keys "\", \"" keys)
string(APPEND group_header "constexpr const char* groupFull[] = { \"${keys}\" };\n")
string(APPEND group_header "constexpr size_t groupFullMemberCount = ${full_member_count};\n")
# End of Code Modification - Low Preset Full Spec
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/QualityGroups.h" CONTENT "${group_header}")

add_library(CryPerformanceDebug MODULE PerformanceDebug.cpp)
target_include_directories(CryPerformanceDebug PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${CRYENGINE_ROOT}/Code/CryEngine/CryCommon"
    "${CRYENGINE_ROOT}/Code/CryEngine/CryCommon/3rdParty"
    "${CRYENGINE_ROOT}/Code/SDKs/boost")
target_compile_features(CryPerformanceDebug PRIVATE cxx_std_17)
target_compile_definitions(CryPerformanceDebug PRIVATE
    NDEBUG WIN32 _WINDOWS CRYENGINE_DEFINE ENABLE_DEVELOPER_CONSOLE_IN_RELEASE
    $<$<CONFIG:Profile>:_PROFILE>
    "$<$<CONFIG:Release>:_RELEASE;PURE_CLIENT;RELEASE_LOGGING>"
    SUPPORT_UNSIGNED_PAKS USE_GEOM_CACHES=1 MEMREPLAY_USES_DETOURS=1
    CRY_ENGINE_DEFINE_OVERRIDE_FILE="${CRYENGINE_PROFILE_BUILD}/ProjectEngineDefineOverrides.h"
    CRY_CVAR_OVERRIDE_FILE="${CRYENGINE_PROFILE_BUILD}/ProjectCVarOverrides.h"
    CRY_CVAR_WHITELIST_FILE="${CRYENGINE_PROFILE_BUILD}/ProjectCVarWhitelist.h"
    CODE_BASE_FOLDER="${CRYENGINE_ROOT}/Code/")
target_compile_options(CryPerformanceDebug PRIVATE /W3 /O2 /Zi /bigobj /Zc:__cplusplus)
target_link_options(CryPerformanceDebug PRIVATE /DEBUG)
target_link_libraries(CryPerformanceDebug PRIVATE ntdll user32 advapi32 ws2_32)
# End of Code Modification - Performance Debug

