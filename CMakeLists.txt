cmake_minimum_required(VERSION 3.24)

# chim.dll must link spdlog and fmt statically. A dynamic or unspecified vcpkg
# triplet yields a plugin importing spdlog.dll and fmt.dll, which the mod does
# not ship, so Skyrim fails to load it. Checked before project() so the vcpkg
# toolchain never installs unsupported manifest dependencies. The fallback
# mirrors the CHIM_BUILD_PLUGIN default below on a Windows host.
if(DEFINED CHIM_BUILD_PLUGIN)
	set(chimPluginRequested ${CHIM_BUILD_PLUGIN})
else()
	set(chimPluginRequested ${CMAKE_HOST_WIN32})
endif()
if(chimPluginRequested AND NOT VCPKG_TARGET_TRIPLET STREQUAL "x64-windows-static-md")
	if(DEFINED VCPKG_TARGET_TRIPLET)
		set(chimTripletDescription "\"${VCPKG_TARGET_TRIPLET}\"")
	else()
		set(chimTripletDescription "unspecified")
	endif()
	message(
		FATAL_ERROR
		"chim.dll requires -DVCPKG_TARGET_TRIPLET=x64-windows-static-md (got ${chimTripletDescription}). "
		"Other triplets make chim.dll import spdlog.dll/fmt.dll, which are not shipped. "
		"Use a fresh build directory, or pass -DCHIM_BUILD_PLUGIN=OFF for a chim_probe-only build."
	)
endif()

project(CHIM VERSION 0.1.0 LANGUAGES CXX)

if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
	message(FATAL_ERROR "Use a build directory outside the source tree.")
endif()

option(CHIM_BUILD_PLUGIN "Build the chim.dll SKSE plugin (Windows x64, CommonLibSSE-NG)." ${WIN32})
option(CHIM_BUILD_CLI "Build the chim_probe standalone transport diagnostic." ON)
option(CHIM_INPUT_DIAGNOSTICS "Log bounded chat focus observations; never records input text." OFF)

include(FetchContent)

# cpp-httplib v0.61.0, pinned to an immutable commit. Optional TLS and
# compression backends are disabled so only plain ws:// is compiled in.
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF)
set(HTTPLIB_USE_WOLFSSL_IF_AVAILABLE OFF)
set(HTTPLIB_USE_MBEDTLS_IF_AVAILABLE OFF)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF)
set(HTTPLIB_INSTALL OFF)
FetchContent_Declare(
	httplib
	GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
	GIT_TAG e4b38653876821e2c7687decc1f27b1f2a4563e2
)
FetchContent_MakeAvailable(httplib)

# nlohmann/json v3.12.0 (MIT), pinned to an immutable commit. Header-only;
# used for bounded parsing of notification frames and request envelopes.
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_Declare(
	nlohmann_json
	GIT_REPOSITORY https://github.com/nlohmann/json.git
	GIT_TAG 55f93686c01528224f448c19128836e7df245f72
)
FetchContent_MakeAvailable(nlohmann_json)

# Shared notification transport, request/turn handling, the local game context
# fences, the recent conversation, the master menu page messages and the NPC Details
# and Prisma Settings and Conversation History requests and workers, and the status bar
# and MiniHUD state rules, and the S38 action wire format, per-load action ledger, adapter interface
# and the bounded game-thread action bridge,
# used by both the plugin and the CLI. It has no CommonLibSSE or game dependency.
add_library(
	chim_transport STATIC
	src/transport.cpp src/transport.h
	src/core/ServerUrl.cpp src/core/ServerUrl.h
	src/core/ApiWire.cpp src/core/ApiWire.h
	src/requests.cpp src/requests.h
	src/context.cpp src/context.h
	src/chat.cpp src/chat.h
	src/voice.cpp src/voice.h
	src/features/chat/RecentConversation.cpp src/features/chat/RecentConversation.h
	src/features/chat/NarrationDisplay.cpp src/features/chat/NarrationDisplay.h
	src/features/chat/DialogueTurnProtocol.cpp src/features/chat/DialogueTurnProtocol.h
	src/features/chat/ChatTurnProtocol.cpp src/features/chat/ChatTurnProtocol.h
	src/features/location/LocationQueryProtocol.cpp src/features/location/LocationQueryProtocol.h
	src/features/menu/MenuMessages.cpp src/features/menu/MenuMessages.h
	src/features/menu/BrowserShortcut.cpp src/features/menu/BrowserShortcut.h
	src/features/npc/NpcDetails.cpp src/features/npc/NpcDetails.h
	src/features/settings/PrismaSettings.cpp src/features/settings/PrismaSettings.h
	src/features/history/ConversationHistory.cpp src/features/history/ConversationHistory.h
	src/features/diary/Diary.cpp src/features/diary/Diary.h
	src/features/learned/Learned.cpp src/features/learned/Learned.h
	src/features/status/StatusModel.cpp src/features/status/StatusModel.h
	src/features/minihud/MiniHudModel.cpp src/features/minihud/MiniHudModel.h
	src/features/actions/ActionProtocol.cpp src/features/actions/ActionProtocol.h src/features/actions/ActionSource.h
	src/features/actions/ActionBridge.cpp src/features/actions/ActionBridge.h
	src/features/voiceinput/VoiceInput.cpp src/features/voiceinput/VoiceInput.h
	src/features/voiceinput/AutomaticSegment.cpp src/features/voiceinput/AutomaticSegment.h
	src/json_http.h
)
target_compile_features(chim_transport PUBLIC cxx_std_17)
target_include_directories(chim_transport PUBLIC src)
target_link_libraries(chim_transport PRIVATE httplib::httplib nlohmann_json::nlohmann_json)
target_compile_definitions(
	chim_transport
	PRIVATE
		CPPHTTPLIB_WEBSOCKET_MAX_PAYLOAD_LENGTH=65536
		CPPHTTPLIB_WEBSOCKET_CLOSE_TIMEOUT_SECOND=1
)
if(WIN32)
	target_compile_definitions(chim_transport PRIVATE _WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
	target_compile_options(chim_transport PRIVATE /utf-8 /permissive- /W4)
endif()

if(CHIM_BUILD_CLI)
	# The labelled action simulation is part of chim_probe only, never chim.dll.
	add_executable(chim_probe src/cli.cpp src/features/actions/ActionSimulation.cpp src/features/actions/ActionSimulation.h)
	target_link_libraries(chim_probe PRIVATE chim_transport)
	if(MSVC)
		target_compile_options(chim_probe PRIVATE /utf-8 /permissive- /W4)
	endif()
endif()

if(CHIM_BUILD_PLUGIN)
	if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
		message(FATAL_ERROR "chim.dll requires a Windows x64 toolchain.")
	endif()

	# CommonLibSSE-NG, pinned. Its spdlog and rapidcsv dependencies come from
	# the vcpkg manifest in this repository.
	set(BUILD_TESTS OFF)
	FetchContent_Declare(
		commonlibsse
		GIT_REPOSITORY https://github.com/CharmedBaryon/CommonLibSSE-NG.git
		GIT_TAG b93280e832f263dbef44e44cbe2936622a02f91a
	)
	FetchContent_MakeAvailable(commonlibsse)
	# CHIM's transport already targets Windows 10. Its memory audio backend uses
	# the same system SDK; replace CommonLib's inherited Windows 7 header target.
	get_target_property(chimCommonLibDefinitions CommonLibSSE INTERFACE_COMPILE_DEFINITIONS)
	list(FILTER chimCommonLibDefinitions EXCLUDE REGEX "^(WINVER|_WIN32_WINNT)=")
	set_property(TARGET CommonLibSSE PROPERTY INTERFACE_COMPILE_DEFINITIONS "${chimCommonLibDefinitions}")
	include("${commonlibsse_SOURCE_DIR}/cmake/CommonLibSSE.cmake")

	add_commonlibsse_plugin(
		chim
		NAME CHIM
		VERSION ${PROJECT_VERSION}
		SOURCES
			src/plugin.cpp
			src/PrismaUI_API.h
			src/core/DisplayText.cpp
			src/core/DisplayText.h
			src/core/PluginConfig.cpp
			src/core/PluginConfig.h
			src/features/chat/ChatPanel.cpp
			src/features/chat/ChatPanel.h
			src/features/menu/MasterMenu.cpp
			src/features/menu/MasterMenu.h
			src/features/minihud/MiniHud.cpp
			src/features/minihud/MiniHud.h
			src/features/status/StatusBar.cpp
			src/features/status/StatusBar.h
			src/features/voice/BFA_API.h
			src/features/voice/FacialAnimation.cpp
			src/features/voice/FacialAnimation.h
			src/features/voice/GameVoice.cpp
			src/features/voice/GameVoice.h
			src/features/voice/VoiceTurnOwner.h
			src/features/voiceinput/WinMmCapture.cpp src/features/voiceinput/WinMmCapture.h
			src/skyrim/ActionExecutor.cpp
			src/skyrim/ActionExecutor.h
			src/skyrim/ActorTargeting.cpp
			src/skyrim/ActorTargeting.h
			src/skyrim/ChatTurnPresenter.h
			src/skyrim/GameEvents.cpp
			src/skyrim/GameEvents.h
			src/skyrim/GameCapture.cpp
			src/skyrim/GameCapture.h
			src/skyrim/GameState.cpp
			src/skyrim/GameState.h
			src/skyrim/GameTaskDispatcher.h
			src/skyrim/SkseTasks.cpp
			src/skyrim/SkseTasks.h
	)
	# CommonLibSSE-NG headers and the generated plugin declaration rely on a
	# plugin precompiled header being present in every translation unit.
	target_precompile_headers(chim PRIVATE src/PCH.h)
	target_compile_features(chim PRIVATE cxx_std_23)
	target_compile_definitions(chim PRIVATE WINVER=0x0A00 _WIN32_WINNT=0x0A00)
	if(CHIM_INPUT_DIAGNOSTICS)
		target_compile_definitions(chim PRIVATE CHIM_INPUT_DIAGNOSTICS=1)
	endif()
	target_link_libraries(chim PRIVATE chim_transport shell32 ole32 winmm xaudio2)
	target_compile_options(chim PRIVATE /utf-8 /permissive- /Zc:preprocessor)
	set_target_properties(chim PROPERTIES OUTPUT_NAME chim)

	# The deploy target builds chim.dll and assembles a ready-to-install mod
	# folder from it, the repository's Data folder and the top-level files listed
	# in cmake/Deploy.cmake. Run it with: cmake --build <dir> --config Release --target deploy
	# With CHIM_DEPLOY_ON_BUILD the mod folder is refreshed by every normal build.
	set(CHIM_DEPLOY_DIR "${CMAKE_BINARY_DIR}/deploy" CACHE PATH "Folder the deploy target fills with the CHIM mod layout.")
	option(CHIM_DEPLOY_ON_BUILD "Assemble the mod folder on every build, not only with --target deploy." OFF)
	set(deployInDefaultBuild "")
	if(CHIM_DEPLOY_ON_BUILD)
		set(deployInDefaultBuild ALL)
	endif()
	add_custom_target(
		deploy ${deployInDefaultBuild}
		COMMAND "${CMAKE_COMMAND}"
			"-DCHIM_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
			"-DCHIM_BINARY_DIR=${CMAKE_BINARY_DIR}"
			"-DCHIM_DEPLOY_DIR=${CHIM_DEPLOY_DIR}"
			"-DCHIM_PLUGIN_FILE=$<TARGET_FILE:chim>"
			-P "${PROJECT_SOURCE_DIR}/cmake/Deploy.cmake"
		COMMENT "Assembling the CHIM mod folder in ${CHIM_DEPLOY_DIR}"
		VERBATIM
	)
	add_dependencies(deploy chim)
endif()
