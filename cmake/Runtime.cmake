set(NIL_GIT_SOURCE "C:/Program Files/Git" CACHE PATH "Clean full Git for Windows distribution")
function(bundle_runtime target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-Dsrc=${NIL_GIT_SOURCE}" "-Ddest=$<TARGET_FILE_DIR:${target}>/runtime/git"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
    VERBATIM)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE)
  foreach(item IN ITEMS usr/bin/bash.exe mingw64/bin/git.exe bin/bash.exe bin/git.exe LICENSE.txt)
    if(NOT EXISTS "${src}/${item}")
      message(FATAL_ERROR "Missing ${src}/${item}. Set NIL_GIT_SOURCE to a clean Git for Windows.")
    endif()
  endforeach()
  file(MAKE_DIRECTORY "${dest}/tmp")
  file(COPY "${src}/LICENSE.txt" "${src}/ReleaseNotes.html" "${src}/git-bash.exe" "${src}/git-cmd.exe" DESTINATION "${dest}")
  foreach(dir IN ITEMS bin cmd dev etc mingw64 usr)
    execute_process(COMMAND robocopy "${src}/${dir}" "${dest}/${dir}" /E /XJ /MT:8 /R:1 /W:1 /NFL /NDL /NJH /NJS /NP
      /XD .ssh .gnupg home local tmp
      /XF gitconfig .gitconfig hosts networks protocols services install-options.txt *_key *_key.pub .bash_history .git-credentials
      RESULT_VARIABLE rc)
    if(NOT rc MATCHES "^[0-7]$")
      message(FATAL_ERROR "Cannot copy Git component ${dir}: ${rc}")
    endif()
  endforeach()
endif()
