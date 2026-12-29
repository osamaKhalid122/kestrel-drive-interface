# WP6/WP7 host RELEASE build with test hooks off.
# Included by run_local.sh through CMAKE_PROJECT_INCLUDE. After the WP's own
# CMakeLists.txt has run, remove the host test-hook definitions from the
# production library only. The WP source tree and its RELEASE #error guards
# are not changed.
function(kdi1_disable_host_hooks)
  set(found FALSE)
  foreach(lib kdi1_service kdi1_supervision)
    if(TARGET ${lib})
      set(found TRUE)
      get_target_property(defs ${lib} COMPILE_DEFINITIONS)
      set(keep "")
      if(defs)
        foreach(def IN LISTS defs)
          string(REGEX REPLACE "=.*$" "" name "${def}")
          if(NOT name MATCHES "^(KDI1_TEST_HOOKS|SERVICE_TEST_HOOKS|SERVICE_HOST_BOUNDED_LOOP|KDI1_SUPERVISION_TEST_HOOKS)$")
            list(APPEND keep "${def}")
          endif()
        endforeach()
      endif()
      set_property(TARGET ${lib} PROPERTY COMPILE_DEFINITIONS "${keep}")
      target_compile_options(${lib} PRIVATE -O2)
    endif()
  endforeach()
  if(NOT found)
    message(FATAL_ERROR "hooks-off host RELEASE: production library not found")
  endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL kdi1_disable_host_hooks)
