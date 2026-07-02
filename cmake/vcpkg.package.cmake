include(CPack)

set(CPACK_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_CONTACT "lei@arcsite.com")

if(WIN32)
    set(CPACK_GENERATOR "ZIP;NSIS")  
    set(CPACK_NSIS_DISPLAY_NAME "${PROJECT_NAME} v${PROJECT_VERSION}")
    set(CPACK_NSIS_INSTALL_DIRECTORY "${PROJECT_NAME}")
elseif(LINUX)
    set(CPACK_GENERATOR "ZIP;DEB")  
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "lei@arcsite.com")
elseif(APPLE)
    set(CPACK_GENERATOR "ZIP;DMG") 
endif()

set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_CURRENT_BINARY_DIR}" "${PROJECT_NAME}" ALL .)

# ==============================================
# output package information (for debugging)
# ==============================================
message(STATUS "")
message(STATUS "========================================")
message(STATUS "  Package Configuration")
message(STATUS "========================================")
message(STATUS "  Project: ${PROJECT_NAME}")
message(STATUS "  Version: ${PROJECT_VERSION}")
message(STATUS "  C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "  Output Directory: ${CMAKE_CURRENT_BINARY_DIR}")
message(STATUS "  Install Directory: ${CMAKE_INSTALL_PREFIX}")
message(STATUS "========================================")
message(STATUS "")