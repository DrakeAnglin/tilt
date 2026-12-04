idf_component_register(SRC_DIRS "."
                       PRIV_INCLUDE_DIRS "." "${ESP_MATTER_PATH}/examples/common/utils")
target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
# A public release (tools/release_firmware.py) is built with no secrets at all: no Wi-Fi, no update password.
if(TILT_RELEASE)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE TILT_RELEASE=1)
endif()
# A build for one board: ./build.sh -DTILT_BOARD=3 flash marks the controller as a v3 board (logic.h boardOf). The mark
# is kept in flash, so later updates need no flag. CMake remembers the flag in the build folder: -DTILT_BOARD=0 clears
# it. A release is for every board and never carries it.
if(TILT_BOARD)
  if(TILT_RELEASE)
    message(FATAL_ERROR "a release is built for every board: no TILT_BOARD (pass -DTILT_BOARD=0)")
  endif()
  target_compile_definitions(${COMPONENT_LIB} PRIVATE TILT_BOARD=${TILT_BOARD})
endif()
