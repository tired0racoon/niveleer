# Runs "niveleer-cli publish build" on a design that cannot pass the check
# (Printables needs pictures; --no-renders gives none) and on one that can.
# SPDX-License-Identifier: MIT
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(COPY "${DESIGN}" DESTINATION "${WORK}")
get_filename_component(name "${DESIGN}" NAME)
set(doc "${WORK}/${name}")

execute_process(COMMAND "${CLI}" publish build "${doc}" --target printables --out "${WORK}/bad" --no-renders
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
if(NOT rc EQUAL 2)
  message(FATAL_ERROR "publish build with check errors exited with ${rc}, expected 2")
endif()
if(NOT EXISTS "${WORK}/bad/listing.md")
  message(FATAL_ERROR "publish build with check errors did not keep its files")
endif()

execute_process(COMMAND "${CLI}" publish build "${doc}" --target generic --out "${WORK}/good"
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "publish build for the generic target exited with ${rc}, expected 0")
endif()
