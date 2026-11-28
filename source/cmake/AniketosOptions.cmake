# Lumen build options, included by source/CMakeLists.txt.

set(ONIONHEN_SHADOWMOUNT_ELF "${ONIONHEN_ROOT}/.cache/dependencies/shadowmountplus.elf"
	CACHE FILEPATH "Path to the ShadowMountPlus ELF embedded by the bootstrapper")

# Bug-report address shown in crash notifications (see <onion/distribution.h>).
# Left empty, the notification names the tracker without a link.
set(LUMEN_ISSUES_URL "" CACHE STRING
	"Issue tracker URL shown in Lumen crash notifications")
if(LUMEN_ISSUES_URL)
	if(NOT LUMEN_ISSUES_URL MATCHES "^https://[A-Za-z0-9._~:/?#@!$&'()*+,;=-]+$")
		message(FATAL_ERROR
			"LUMEN_ISSUES_URL must be an https:// URL: ${LUMEN_ISSUES_URL}")
	endif()
	add_compile_definitions(ONION_DIST_ISSUES_URL="${LUMEN_ISSUES_URL}")
endif()
# Lumen's repository on git.etawen.dev, as owner/name. The update check and
# the built-in payload catalog read from it (<onion/distribution.h>). Empty
# builds without update checks.
set(LUMEN_REPO "ssstaris/ProjectLumen" CACHE STRING
	"owner/name of the Lumen repository that publishes releases and payloads.json")
if(LUMEN_REPO)
	if(NOT LUMEN_REPO MATCHES "^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$")
		message(FATAL_ERROR "LUMEN_REPO must look like owner/name: ${LUMEN_REPO}")
	endif()
	add_compile_definitions(ONION_DIST_REPO="${LUMEN_REPO}")
else()
	message(STATUS "LUMEN_REPO not set: no update check, no built-in catalog")
endif()
# Where util sends error reports (<onion/report.h>): the maintainers' relay,
# which forwards them to Discord. Empty (the default) builds without sending;
# reports then stay on the console. Never put a bot token here: the relay
# holds it, the payload only knows this URL.
set(LUMEN_REPORT_URL "" CACHE STRING
	"http(s) URL of the error report relay (empty: do not send)")
if(LUMEN_REPORT_URL)
	if(NOT LUMEN_REPORT_URL MATCHES "^https?://[A-Za-z0-9._~:/?#@!$&'()*+,;=-]+$")
		message(FATAL_ERROR
			"LUMEN_REPORT_URL must be an http(s):// URL: ${LUMEN_REPORT_URL}")
	endif()
	add_compile_definitions(ONION_REPORT_URL="${LUMEN_REPORT_URL}")
endif()
# Version shown to users (welcome notification, About page, Settings banner,
# error reports). Bump it for every build handed out. Empty falls back to the
# git tag, or dirty-<sha> for an untagged tree.
set(LUMEN_VERSION "0.04v" CACHE STRING
	"Release version shown to users (empty: derive from git)")
# Updates must be signed with the release key (<onion/update_key.h>). Test
# builds may trust their own key instead: the 64 hex characters
# tools/gen_update_key.py prints. Never set either option for a release.
set(LUMEN_UPDATE_PUBKEY "" CACHE STRING
	"Test builds only: Ed25519 public key (hex) trusted for updates instead of the release key")
option(LUMEN_ALLOW_UNSIGNED_UPDATES
	"Test builds only: allow a Release build while the release key is still the placeholder" OFF)
if(LUMEN_UPDATE_PUBKEY)
	if(NOT LUMEN_UPDATE_PUBKEY MATCHES "^[0-9a-fA-F]+$")
		message(FATAL_ERROR "LUMEN_UPDATE_PUBKEY must be 64 hex characters")
	endif()
	string(LENGTH "${LUMEN_UPDATE_PUBKEY}" _update_key_length)
	if(NOT _update_key_length EQUAL 64)
		message(FATAL_ERROR "LUMEN_UPDATE_PUBKEY must be 64 hex characters")
	endif()
	add_compile_definitions(ONION_UPDATE_PUBKEY_HEX="${LUMEN_UPDATE_PUBKEY}")
	message(STATUS "Update key: test key ${LUMEN_UPDATE_PUBKEY}")
else()
	file(STRINGS "${PROJECT_ROOT}/include/onion/update_key.h" _update_key
		REGEX "^  \"[0-9a-fA-F]+\"$")
	if(NOT _update_key MATCHES "\"([0-9a-fA-F]+)\"" OR CMAKE_MATCH_1 MATCHES "^0+$")
		if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT LUMEN_ALLOW_UNSIGNED_UPDATES)
			message(FATAL_ERROR
				"The release update key in source/include/onion/update_key.h is "
				"still the placeholder. Set it, or configure a test build with "
				"LUMEN_ALLOW_UNSIGNED_UPDATES=ON (it then rejects every update).")
		endif()
		message(STATUS "Update key: placeholder, every update is rejected")
	endif()
endif()
