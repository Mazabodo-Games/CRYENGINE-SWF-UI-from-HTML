# HtmlToSwf: HTML page -> CRYENGINE Scaleform SWF (FlashUI element) converter.
# Uses the Qt 5.12 shipped with the CRYENGINE 5.7.1 SDKs so the tool can later move into the engine as a Sandbox plugin.
cmake_minimum_required(VERSION 3.16)
project(HtmlToSwf LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# Qt 5.12 from the CRYENGINE 5.7.1 SDKs: <CRYENGINE>/Code/SDKs/Qt/5.12.3_pyside2/Qt. Pass it with -DHTMLTOSWF_QT_DIR=... or set the
# HTMLTOSWF_QT_DIR environment variable.
set(HTMLTOSWF_QT_DIR "$ENV{HTMLTOSWF_QT_DIR}" CACHE PATH "Qt 5 installation (contains lib/cmake)")
if(NOT EXISTS "${HTMLTOSWF_QT_DIR}/lib/cmake/Qt5")
	message(FATAL_ERROR "Set HTMLTOSWF_QT_DIR to a Qt 5.12 installation, for example <CRYENGINE>/Code/SDKs/Qt/5.12.3_pyside2/Qt")
endif()
list(APPEND CMAKE_PREFIX_PATH "${HTMLTOSWF_QT_DIR}")
find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets)

set(BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Bin")
foreach(cfg RELEASE DEBUG RELWITHDEBINFO MINSIZEREL)
	set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${cfg} "${BIN_DIR}")
endforeach()

if(MSVC)
	add_compile_options(/utf-8 /W3 /MP /permissive-)
	add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

add_library(HtmlToSwfCore STATIC
	Source/Core/Scene.h Source/Core/Scene.cpp
	Source/Core/Font.h Source/Core/Font.cpp
	Source/Core/SwfWriter.h Source/Core/SwfWriter.cpp
	Source/Core/ScriptCompiler.h Source/Core/ScriptCompiler.cpp
	Source/Core/Document.h Source/Core/Document.cpp
	Source/Core/StyleValues.h Source/Core/StyleValues.cpp
	Source/Core/Builder.h Source/Core/Builder.cpp
	Source/Core/Converter.h Source/Core/Converter.cpp
	Resources/HtmlToSwf.qrc)
target_link_libraries(HtmlToSwfCore PUBLIC Qt5::Core Qt5::Gui)

add_executable(HtmlToSwf Source/Cli/main.cpp)
target_link_libraries(HtmlToSwf PRIVATE HtmlToSwfCore)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Source/Studio/main.cpp")
	file(GLOB STUDIO_SOURCES Source/Studio/*.cpp Source/Studio/*.h)
	add_executable(HtmlToSwfStudio WIN32 ${STUDIO_SOURCES})
	target_link_libraries(HtmlToSwfStudio PRIVATE HtmlToSwfCore Qt5::Widgets)
endif()

# Qt runtime next to the executables (DLLs, platform, image formats, styles), so Bin runs on its own without the engine.
set(WINDEPLOYQT "${HTMLTOSWF_QT_DIR}/bin/windeployqt.exe")
set(DEPLOY_TARGETS HtmlToSwf)
if(TARGET HtmlToSwfStudio)
	list(APPEND DEPLOY_TARGETS HtmlToSwfStudio)
endif()
foreach(t ${DEPLOY_TARGETS})
	add_custom_command(TARGET ${t} POST_BUILD
		COMMAND "${WINDEPLOYQT}" --release --no-translations --no-compiler-runtime --no-opengl-sw --no-angle "$<TARGET_FILE:${t}>"
		VERBATIM)
endforeach()
add_custom_target(DeployQt ALL
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "${HTMLTOSWF_QT_DIR}/plugins/platforms/qoffscreen.dll" "${BIN_DIR}/platforms"
	DEPENDS ${DEPLOY_TARGETS}
	VERBATIM)
