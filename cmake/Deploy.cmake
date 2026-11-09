# Copies everything that makes up an installable CHIM mod into one folder. The
# folder mirrors Skyrim's Data folder, as MO2 mods do:
#
#   CHIM.esp               from plugin/, unless provided at the root or in Data/
#   LICENSE                from the repository root, when it exists
#   PrismaUI/, SKSE/, ...  the contents of the repository's Data folder, as is
#   SKSE/Plugins/chim.dll  the plugin from this build
#   Scripts/*.pex          Papyrus scripts compiled by this build, when the compiler was found
#   Source/Scripts/*.psc   their sources, from papyrus/Source
#
# New game files (ESP, Papyrus scripts, ...) placed under the repository's Data
# folder are picked up automatically. Files kept in the repository root are
# added to CHIM_DEPLOY_ROOT_FILES below.
#
# The "deploy" target runs this script in CMake script mode (cmake -P) and
# passes CHIM_SOURCE_DIR, CHIM_BINARY_DIR, CHIM_DEPLOY_DIR, CHIM_PLUGIN_FILE and, optionally,
# CHIM_PAPYRUS_OUTPUT_DIR (where the compiled .pex files are).

set(CHIM_DEPLOY_ROOT_FILES CHIM.esp LICENSE)

foreach(requiredVariable CHIM_SOURCE_DIR CHIM_BINARY_DIR CHIM_DEPLOY_DIR CHIM_PLUGIN_FILE)
	if(NOT DEFINED ${requiredVariable})
		message(FATAL_ERROR "Deploy.cmake needs -D${requiredVariable}=<value>.")
	endif()
endforeach()

# Start from an empty folder so files removed from the repository do not linger.
# Only a folder inside the build tree is cleared, so pointing CHIM_DEPLOY_DIR at
# an existing mod folder never deletes anything there.
cmake_path(IS_PREFIX CHIM_BINARY_DIR "${CHIM_DEPLOY_DIR}" NORMALIZE deployDirIsInBuildTree)
cmake_path(COMPARE "${CHIM_BINARY_DIR}" EQUAL "${CHIM_DEPLOY_DIR}" deployDirIsBuildTree)
if(deployDirIsInBuildTree AND NOT deployDirIsBuildTree)
	file(REMOVE_RECURSE "${CHIM_DEPLOY_DIR}")
endif()
file(MAKE_DIRECTORY "${CHIM_DEPLOY_DIR}")

foreach(rootFile IN LISTS CHIM_DEPLOY_ROOT_FILES)
	if(EXISTS "${CHIM_SOURCE_DIR}/${rootFile}")
		file(COPY "${CHIM_SOURCE_DIR}/${rootFile}" DESTINATION "${CHIM_DEPLOY_DIR}")
	elseif(rootFile STREQUAL "CHIM.esp" AND NOT EXISTS "${CHIM_SOURCE_DIR}/Data/CHIM.esp" AND EXISTS "${CHIM_SOURCE_DIR}/plugin/CHIM.esp")
		file(COPY "${CHIM_SOURCE_DIR}/plugin/CHIM.esp" DESTINATION "${CHIM_DEPLOY_DIR}")
	elseif(NOT EXISTS "${CHIM_SOURCE_DIR}/Data/${rootFile}")
		message(STATUS "Deploy: ${rootFile} is not in the repository yet, skipped.")
	endif()
endforeach()

# The trailing slash copies the contents of Data, not the Data folder itself.
if(EXISTS "${CHIM_SOURCE_DIR}/Data")
	file(COPY "${CHIM_SOURCE_DIR}/Data/" DESTINATION "${CHIM_DEPLOY_DIR}")
else()
	message(STATUS "Deploy: the repository has no Data folder yet, skipped.")
endif()
file(COPY "${CHIM_PLUGIN_FILE}" DESTINATION "${CHIM_DEPLOY_DIR}/SKSE/Plugins")

# Papyrus: sources always, compiled scripts when this build produced them.
file(GLOB papyrusSources "${CHIM_SOURCE_DIR}/papyrus/Source/*.psc")
if(papyrusSources)
	file(COPY ${papyrusSources} DESTINATION "${CHIM_DEPLOY_DIR}/Source/Scripts")
endif()
set(papyrusCompiled "")
if(DEFINED CHIM_PAPYRUS_OUTPUT_DIR)
	file(GLOB papyrusCompiled "${CHIM_PAPYRUS_OUTPUT_DIR}/*.pex")
endif()
if(papyrusCompiled)
	file(COPY ${papyrusCompiled} DESTINATION "${CHIM_DEPLOY_DIR}/Scripts")
elseif(papyrusSources)
	message(STATUS "Deploy: no compiled Papyrus scripts found, only their sources were copied.")
endif()

message(STATUS "Deploy: mod folder ready in ${CHIM_DEPLOY_DIR}")
