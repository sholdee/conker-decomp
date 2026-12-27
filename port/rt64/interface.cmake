# The hash of the headers that conker-play.exe and conker-gpu.dll share. Both builds compile it in, and
# src/play/gpu_win32.c refuses a DLL with another hash. Only the Windows builds include this file.
function(conker_gpu_interface target)
  set(all "")
  foreach(header inproc.h side_list.h)
    set(path "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${header}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(SHA256 "${path}" hash)
    string(APPEND all "${hash}")
  endforeach()
  string(SHA256 hash "${all}")
  target_compile_definitions(${target} PRIVATE CONKER_GPU_INTERFACE="${hash}")
endfunction()
