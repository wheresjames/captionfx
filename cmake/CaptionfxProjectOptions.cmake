include_guard(GLOBAL)

if(CAPTIONFX_ENABLE_SANITIZERS AND CAPTIONFX_ENABLE_THREAD_SANITIZER)
  message(FATAL_ERROR
    "ThreadSanitizer cannot be combined with AddressSanitizer; configure separate build trees")
endif()

# Apply project-owned diagnostics and hardening without modifying dependency targets.
function(captionfx_apply_project_options target)
  target_compile_options(${target} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>)
  if(MSVC)
    # UTF-8 sources and strings, standard conformance, the real __cplusplus.
    target_compile_options(${target} PRIVATE /W3 /utf-8 /permissive- /Zc:__cplusplus /Zc:preprocessor)
    # The same warnings as GCC's -Wall -Wextra: implicit numeric conversions (int to float,
    # size_t to int, double to float) are not among them.
    target_compile_options(${target} PRIVATE /wd4244 /wd4267 /wd4305)
    # windows.h without min/max macros and the rarely used parts; getenv without warnings.
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
                                                 _CRT_SECURE_NO_WARNINGS)
  endif()
  if(CAPTIONFX_WARNINGS_AS_ERRORS)
    target_compile_options(${target} PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Werror> $<$<CXX_COMPILER_ID:MSVC>:/WX>)
  endif()
  if(CAPTIONFX_ENABLE_SANITIZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      message(FATAL_ERROR "CAPTIONFX_ENABLE_SANITIZERS is supported with GCC and Clang")
    endif()
    target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=address,undefined)
  endif()
  if(CAPTIONFX_ENABLE_THREAD_SANITIZER)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      message(FATAL_ERROR "CAPTIONFX_ENABLE_THREAD_SANITIZER is supported with GCC and Clang")
    endif()
    target_compile_options(${target} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=thread)
  endif()
  if(CAPTIONFX_ENABLE_HARDENING AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE
      -fstack-protector-strong -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=2)
    if(NOT APPLE)  # ld64 has no -z (Mach-O binaries are read-only-after-relocation already)
      target_link_options(${target} PRIVATE -Wl,-z,relro,-z,now)
    endif()
  endif()
endfunction()
