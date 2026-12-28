# niveleer-cli edits the properties of a design file: names, looks, visibility
# and the listing are saved, reported, and a wrong edit leaves the file alone.
# Run with -DCLI=<niveleer-cli> -DDIR=<scratch directory>.
file(REMOVE_RECURSE "${DIR}")
file(MAKE_DIRECTORY "${DIR}")

function(cli expected_code)
  execute_process(COMMAND "${CLI}" ${ARGN} WORKING_DIRECTORY "${DIR}"
                  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE out ENCODING UTF-8)
  if(NOT code EQUAL expected_code)
    message(FATAL_ERROR "niveleer-cli ${ARGN}: exit ${code}, expected ${expected_code}\n${out}")
  endif()
  set(out "${out}" PARENT_SCOPE)
endfunction()
function(expect text)
  string(FIND "${out}" "${text}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "no '${text}' in:\n${out}")
  endif()
endfunction()

file(WRITE "${DIR}/make.json" [=[{"ops": [
  {"op": "add", "type": "box", "params": {"width": "40 mm", "depth": "30 mm", "height": "10 mm"}},
  {"op": "add", "type": "cylinder", "params": {"center": ["80 mm", "0 mm", "0 mm"], "radius": "8 mm", "height": "20 mm"}}]}]=])
file(WRITE "${DIR}/names.json" [=[{"ops": [
  {"op": "body", "body": "f1", "name": "Base", "color": "#c0392b", "material": "steel"},
  {"op": "body", "body": "f2", "name": "Pin", "visible": false},
  {"op": "place", "body": "Pin", "plate": 2},
  {"op": "publish", "title": "Base and pin"}]}]=])
file(WRITE "${DIR}/wrong.json" [=[{"ops": [
  {"op": "body", "body": "Base", "name": "Changed"},
  {"op": "body", "body": "Cover", "name": "Lid"}]}]=])

cli(0 new part.mdl)
cli(0 apply part.mdl make.json)
cli(0 apply part.mdl names.json)
cli(0 inspect part.mdl)
foreach(text "Base" "Pin" "#c0392b" "steel" "hidden")
  expect("${text}")
endforeach()
file(SHA256 "${DIR}/part.mdl" before)
cli(2 apply part.mdl wrong.json)
expect("no body 'Cover'")
file(SHA256 "${DIR}/part.mdl" after)
if(NOT before STREQUAL after)
  message(FATAL_ERROR "a failing batch changed the file")
endif()
cli(0 report part.mdl print)
expect("Pin")
cli(0 report part.mdl publish)
expect("Base and pin")
