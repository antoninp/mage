# This is the CMakeLists.txt for MageSC the SuperCollider external for MAGE
# This file is based on SuperCollider v3 Doc "Writing Unit Generators" and
# was adapted to include MAGE libraries needed.
#
# Copyright UMons - 2014
#
# @author A. Puleo

SET(SRC MageSC.cpp)
SET(SC_UGEN_NAME MageSC)

SET(CMAKE_SHARED_MODULE_PREFIX "")
IF(APPLE OR WIN32)
SET(CMAKE_SHARED_MODULE_SUFFIX ".scx")
ENDIF()

INCLUDE_DIRECTORIES(${SC_PATH}/include/plugin_interface)
INCLUDE_DIRECTORIES(${SC_PATH}/include/common)
INCLUDE_DIRECTORIES(${SC_PATH}/external_libraries/libsndfile/)
INCLUDE_DIRECTORIES(${MAGE_SRC_PATH})
INCLUDE_DIRECTORIES(${MAGE_HTS_ENGINE_PATH})
INCLUDE_DIRECTORIES(${MAGE_PORTAUDIO_PATH})
INCLUDE_DIRECTORIES(${MAGE_SPTK_PATH})

ADD_LIBRARY(${SC_UGEN_NAME} MODULE ${SRC})

TARGET_LINK_LIBRARIES(${SC_UGEN_NAME} ${MAGE_LIB_NAME})
TARGET_LINK_LIBRARIES(${SC_UGEN_NAME} pthread)
