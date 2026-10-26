# Copies everything that makes up an installable CHIM mod into one folder:
#
#   CHIM.esp, LICENSE           top-level files, copied when they exist
#   Data/...                    the repository's Data folder, as is
#   Data/SKSE/Plugins/chim.dll  the plugin from this build
#
# New game files (ESP, Papyrus scripts, ...) placed under the repository's Data
# folder are picked up automatically. New top-level files are added to
# CHIM_DEPLOY_ROOT_FILES below.
#
# The "deploy" target runs this script in CMake script mode (cmake -P) and
# passes CHIM_SOURCE_DIR, CHIM_BINARY_DIR, CHIM_DEPLOY_DIR and CHIM_PLUGIN_FILE.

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
	else()
		message(STATUS "Deploy: ${rootFile} is not in the repository yet, skipped.")
	endif()
endforeach()

file(COPY "${CHIM_SOURCE_DIR}/Data" DESTINATION "${CHIM_DEPLOY_DIR}")
file(COPY "${CHIM_PLUGIN_FILE}" DESTINATION "${CHIM_DEPLOY_DIR}/Data/SKSE/Plugins")

message(STATUS "Deploy: mod folder ready in ${CHIM_DEPLOY_DIR}")
