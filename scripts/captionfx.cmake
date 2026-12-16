# Cross-platform build / install / uninstall for CaptionFX, run in CMake script mode.
#
#   cmake -P scripts/captionfx.cmake install            # build (Release) and install
#   cmake -P scripts/captionfx.cmake uninstall          # remove everything that was installed
#   cmake -P scripts/captionfx.cmake build              # build only
#   cmake -P scripts/captionfx.cmake reinstall          # uninstall, then install
#
# Options go before -P:
#   -DPREFIX=<dir>     install location
#                      (default: ~/.local on Linux/macOS, %LOCALAPPDATA%/Programs/CaptionFX on Windows)
#   -DBUILD_DIR=<dir>  build tree (default: <source>/build-install)
#   -DJOBS=<n>         parallel build jobs (default: all cores)
#   -DRESTART=OFF      don't restart a running CaptionFX after installing
#
# Install restarts CaptionFX if it was running from this prefix, so the new version takes
# over: each running copy is asked to quit (it saves its settings), then started again
# with the same options in the same desktop session. It is never started if it was not
# running. On Linux and macOS that happens after installing; under sudo nothing is restarted (the
# copies belong to a user) and a note says so. On Windows, where a running program cannot
# be replaced, the copies quit before installing (scripts/captionfx-windows.ps1).
#
# On Windows the build needs a Visual Studio (Build Tools) developer environment, Qt 6
# (found through CMAKE_PREFIX_PATH or the Qt6_DIR environment variable) and vcpkg
# (VCPKG_ROOT) for the dependencies in vcpkg.json.
#
# A system-wide install needs privileges, e.g.
#   sudo cmake -DPREFIX=/usr/local -P scripts/captionfx.cmake install

cmake_minimum_required(VERSION 3.24)

get_filename_component(SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# ---- arguments ------------------------------------------------------------
# In script mode the words after "-P <file>" arrive as CMAKE_ARGV<n>.
set(ACTION "")
math(EXPR _last "${CMAKE_ARGC} - 1")
foreach(_i RANGE ${_last})
  if("${CMAKE_ARGV${_i}}" STREQUAL "-P")
    math(EXPR _action_index "${_i} + 2")  # -P <script> <action>
    if(_action_index LESS CMAKE_ARGC)
      set(ACTION "${CMAKE_ARGV${_action_index}}")
    endif()
  endif()
endforeach()
if(NOT ACTION)
  set(ACTION "install")
endif()
if(NOT ACTION MATCHES "^(build|install|uninstall|reinstall)$")
  message(FATAL_ERROR "Unknown action '${ACTION}'. Use build, install, uninstall or reinstall.")
endif()

if(NOT DEFINED PREFIX)
  if(WIN32)
    file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/Programs/CaptionFX" PREFIX)
  else()
    set(PREFIX "$ENV{HOME}/.local")
  endif()
endif()
get_filename_component(PREFIX "${PREFIX}" ABSOLUTE)
if(NOT DEFINED BUILD_DIR)
  set(BUILD_DIR "${SOURCE_DIR}/build-install")
endif()
get_filename_component(BUILD_DIR "${BUILD_DIR}" ABSOLUTE)
if(NOT DEFINED JOBS)
  cmake_host_system_information(RESULT JOBS QUERY NUMBER_OF_LOGICAL_CORES)
endif()
if(NOT DEFINED RESTART)
  set(RESTART ON)
endif()

# The manifest is also kept inside the prefix so uninstall works after the build tree is gone.
set(KEPT_MANIFEST "${PREFIX}/share/captionfx/install_manifest.txt")

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE _rc)
  if(NOT _rc EQUAL 0)
    string(REPLACE ";" " " _cmd "${ARGN}")
    message(FATAL_ERROR "Command failed (${_rc}): ${_cmd}")
  endif()
endfunction()

# ---- restarting a running CaptionFX (Linux, macOS) ----------------------------
# Pids of running copies of ${PREFIX}/bin/captionfx, for one user (uid) or, with
# uid "", for everyone. A copy whose file was just replaced shows as "... (deleted)".
function(find_instances uid out)
  set(${out} "" PARENT_SCOPE)
  if(NOT IS_DIRECTORY "${PREFIX}/bin")
    return()
  endif()
  if(NOT CMAKE_HOST_APPLE AND (NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" OR NOT IS_DIRECTORY "/proc"))
    return()
  endif()
  find_program(_pgrep pgrep)
  if(NOT _pgrep)
    return()
  endif()
  set(_user_args "")
  if(NOT uid STREQUAL "")
    set(_user_args -U ${uid})  # the real user: -U on macOS's pgrep, the same on Linux's
  endif()
  execute_process(COMMAND "${_pgrep}" ${_user_args} -x captionfx OUTPUT_VARIABLE _pids ERROR_QUIET
                  OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(_pids STREQUAL "")
    return()
  endif()
  file(REAL_PATH "${PREFIX}/bin/captionfx" _installed)
  string(REPLACE "\n" ";" _pids "${_pids}")
  set(_found "")
  foreach(_pid IN LISTS _pids)
    if(CMAKE_HOST_APPLE)
      # No /proc: the path it was started as (ps's comm is the whole path on macOS).
      execute_process(COMMAND ps -o comm= -p ${_pid} OUTPUT_VARIABLE _exe ERROR_QUIET
                      OUTPUT_STRIP_TRAILING_WHITESPACE)
      if(EXISTS "${_exe}")
        file(REAL_PATH "${_exe}" _exe)
      endif()
    else()
      execute_process(COMMAND readlink "/proc/${_pid}/exe" OUTPUT_VARIABLE _exe ERROR_QUIET
                      OUTPUT_STRIP_TRAILING_WHITESPACE)
      string(REGEX REPLACE " \\(deleted\\)$" "" _exe "${_exe}")
    endif()
    if(_exe STREQUAL _installed)
      list(APPEND _found ${_pid})
    endif()
  endforeach()
  set(${out} "${_found}" PARENT_SCOPE)
endfunction()

# A NUL-separated /proc file (cmdline, environ) as a CMake list; false if an entry holds
# a ';' (it cannot be represented in a list).
function(read_proc_list file out ok)
  execute_process(COMMAND sh -c "tr '\\0' '\\n' < '${file}'" OUTPUT_VARIABLE _text ERROR_QUIET)
  string(REGEX REPLACE "\n$" "" _text "${_text}")
  set(${ok} TRUE PARENT_SCOPE)
  if(_text MATCHES ";")
    set(${ok} FALSE PARENT_SCOPE)
  endif()
  string(REPLACE "\n" ";" _list "${_text}")
  set(${out} "${_list}" PARENT_SCOPE)
endfunction()

# Gone, or a zombie: it has exited, only its parent hasn't collected it yet (kill -0 still
# succeeds for one, and a parent that never waits would keep it "running" forever).
function(process_gone pid out)
  execute_process(COMMAND kill -0 ${pid} RESULT_VARIABLE _alive OUTPUT_QUIET ERROR_QUIET)
  if(NOT _alive EQUAL 0)
    set(${out} TRUE PARENT_SCOPE)
    return()
  endif()
  if(EXISTS "/proc/${pid}/stat")
    file(READ "/proc/${pid}/stat" _stat)
    string(REGEX MATCH "\\) ([A-Za-z])" _m "${_stat}")  # after "(comm)": the state letter
    set(_state "${CMAKE_MATCH_1}")
  else()  # macOS: ps's state column
    execute_process(COMMAND ps -o stat= -p ${pid} OUTPUT_VARIABLE _state ERROR_QUIET
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()
  if(_state MATCHES "^Z")
    set(${out} TRUE PARENT_SCOPE)
  else()
    set(${out} FALSE PARENT_SCOPE)
  endif()
endfunction()

function(wait_for_exit pid seconds out_gone)
  math(EXPR _steps "${seconds} * 10")
  foreach(_i RANGE ${_steps})
    process_gone(${pid} _done)
    if(_done)
      set(${out_gone} TRUE PARENT_SCOPE)
      return()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.1)
  endforeach()
  set(${out_gone} FALSE PARENT_SCOPE)
endfunction()

function(restart_running)
  if(NOT RESTART OR NOT (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_HOST_APPLE))
    return()
  endif()
  execute_process(COMMAND id -u OUTPUT_VARIABLE _uid OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_uid STREQUAL "0")
    # Installed as root: the running copies belong to users and must be started in their
    # own sessions, so only say what to do.
    find_instances("" _pids)
    if(_pids)
      message(STATUS "CaptionFX is running; restart it (or log out and in) to use the new version.")
    endif()
    return()
  endif()
  find_instances("${_uid}" _pids)
  if(NOT _pids)
    return()
  endif()
  find_program(_setsid setsid)
  if(NOT _setsid AND NOT CMAKE_HOST_APPLE)
    message(STATUS "CaptionFX is running; restart it to use the new version (setsid not found).")
    return()
  endif()
  set(_exe "${PREFIX}/bin/captionfx")
  foreach(_pid IN LISTS _pids)
    if(CMAKE_HOST_APPLE)
      # ps's args, split at spaces (an option with a space in it is restarted wrong: macOS
      # has no /proc/<pid>/cmdline to read them whole). No session variables to carry over.
      execute_process(COMMAND ps -ww -o args= -p ${_pid} OUTPUT_VARIABLE _text ERROR_QUIET
                      OUTPUT_STRIP_TRAILING_WHITESPACE)
      set(_argv_ok TRUE)
      if(_text MATCHES ";")
        set(_argv_ok FALSE)
      endif()
      separate_arguments(_argv UNIX_COMMAND "${_text}")
      set(_environ "")
    else()
      read_proc_list("/proc/${_pid}/cmdline" _argv _argv_ok)
      read_proc_list("/proc/${_pid}/environ" _environ _env_ok)
    endif()
    if(NOT _argv_ok)
      message(STATUS "CaptionFX (pid ${_pid}) has an option with ';' in it; restart it yourself.")
      continue()
    endif()
    # Its options, minus the ones that only open a window once (--settings, --edit-effect).
    list(POP_FRONT _argv)
    set(_args "")
    set(_quit_args "")
    set(_skip_next FALSE)
    set(_config_next FALSE)
    foreach(_a IN LISTS _argv)
      if(_skip_next)
        set(_skip_next FALSE)
        continue()
      endif()
      if(_a STREQUAL "--settings" OR _a MATCHES "^--settings=")  # --settings=<page> too
        continue()
      elseif(_a STREQUAL "--edit-effect")
        set(_skip_next TRUE)
        continue()
      endif()
      list(APPEND _args "${_a}")
      if(_config_next)
        list(APPEND _quit_args --config "${_a}")
        set(_config_next FALSE)
      elseif(_a STREQUAL "--config")
        set(_config_next TRUE)
      endif()
    endforeach()
    # Its desktop session, so it comes back on the same display even when this runs over SSH
    # (and its config is found the same way).
    set(_session "")
    foreach(_e IN LISTS _environ)
      if(_e MATCHES "^(DISPLAY|WAYLAND_DISPLAY|XAUTHORITY|DBUS_SESSION_BUS_ADDRESS|XDG_RUNTIME_DIR|XDG_SESSION_TYPE|XDG_CURRENT_DESKTOP|XDG_CONFIG_HOME|XDG_DATA_HOME|QT_QPA_PLATFORM)=")
        list(APPEND _session "${_e}")
      endif()
    endforeach()

    message(STATUS "CaptionFX: restarting the running copy (pid ${_pid})")
    # Politely first (it saves its settings); copies that don't answer (--headless ones)
    # answer, so then SIGTERM, and SIGKILL as a last resort.
    execute_process(COMMAND env ${_session} "${_exe}" ${_quit_args} --quit
                    OUTPUT_QUIET ERROR_QUIET TIMEOUT 15)
    wait_for_exit(${_pid} 2 _gone)
    if(NOT _gone)
      execute_process(COMMAND kill -TERM ${_pid} OUTPUT_QUIET ERROR_QUIET)
      wait_for_exit(${_pid} 3 _gone)
    endif()
    if(NOT _gone)
      execute_process(COMMAND kill -KILL ${_pid} OUTPUT_QUIET ERROR_QUIET)
      wait_for_exit(${_pid} 2 _gone)
    endif()
    if(NOT _gone)
      message(STATUS "  pid ${_pid} would not stop; restart CaptionFX yourself.")
      continue()
    endif()
    # Detached in its own session, with no pipes back to this script (macOS has no setsid:
    # nohup in the background, in a shell that exits at once).
    if(CMAKE_HOST_APPLE)
      set(_quoted "")
      foreach(_a IN LISTS _args)
        string(REPLACE "'" "'\\''" _a "${_a}")
        string(APPEND _quoted " '${_a}'")
      endforeach()
      execute_process(COMMAND sh -c "nohup '${_exe}'${_quoted} >/dev/null 2>&1 &"
                      INPUT_FILE /dev/null OUTPUT_QUIET ERROR_QUIET RESULT_VARIABLE _rc)
    else()
      execute_process(COMMAND env ${_session} "${_setsid}" -f "${_exe}" ${_args}
                      INPUT_FILE /dev/null OUTPUT_FILE /dev/null ERROR_FILE /dev/null RESULT_VARIABLE _rc)
    endif()
    if(_rc EQUAL 0)
      list(JOIN _args " " _shown)
      message(STATUS "  started ${_exe} ${_shown}")
    else()
      message(STATUS "  could not start ${_exe}; start it yourself.")
    endif()
  endforeach()
endfunction()

# ---- actions --------------------------------------------------------------
function(do_build)
  message(STATUS "CaptionFX: building ${SOURCE_DIR} in ${BUILD_DIR}")
  set(_generator "")
  set(_platform_args "")
  if(NOT EXISTS "${BUILD_DIR}/CMakeCache.txt")
    find_program(_ninja ninja)
    # On Windows Ninja needs the compiler on PATH (a developer prompt); otherwise CMake's
    # default Visual Studio generator finds it itself.
    find_program(_cl cl)
    if(_ninja AND (NOT CMAKE_HOST_WIN32 OR _cl))
      set(_generator -G Ninja)
    endif()
    if(CMAKE_HOST_WIN32)
      if(DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
        file(TO_CMAKE_PATH "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" _toolchain)
        list(APPEND _platform_args "-DCMAKE_TOOLCHAIN_FILE=${_toolchain}" -DVCPKG_TARGET_TRIPLET=x64-windows)
      else()
        message(STATUS "VCPKG_ROOT is not set: building without vcpkg's dependencies (no shader effects)")
      endif()
      if(DEFINED ENV{Qt6_DIR})
        file(TO_CMAKE_PATH "$ENV{Qt6_DIR}" _qt6_dir)
        list(APPEND _platform_args "-DQt6_DIR=${_qt6_dir}")
      endif()
    endif()
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_DIR}" -B "${BUILD_DIR}" ${_generator}
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_INSTALL_PREFIX=${PREFIX}
            -DCAPTIONFX_BUILD_TESTING=OFF
            ${_platform_args}
    RESULT_VARIABLE _rc)
  if(NOT _rc EQUAL 0)
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
      message(STATUS "On Debian/Ubuntu the build dependencies are:\n"
        "  sudo apt install build-essential cmake ninja-build pkg-config libx11-dev libxext-dev "
        "libpulse-dev libsystemd-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev qt6-base-dev libegl-dev libgles-dev "
        "libwayland-dev wayland-protocols liblayershellqtinterface-dev")
    endif()
    message(FATAL_ERROR "Configuring failed; see the messages above.")
  endif()
  run("${CMAKE_COMMAND}" --build "${BUILD_DIR}" --config Release --parallel ${JOBS})
endfunction()

# Windows: the running copies quit before the install (their files are locked) and are
# started again after it.
set(_windows_state "${BUILD_DIR}/captionfx-running.json")
function(stop_running_windows)
  if(NOT RESTART OR NOT CMAKE_HOST_WIN32)
    return()
  endif()
  execute_process(COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${SOURCE_DIR}/scripts/captionfx-windows.ps1"
                          stop "${PREFIX}" "${_windows_state}")
endfunction()
function(start_running_windows)
  if(NOT RESTART OR NOT CMAKE_HOST_WIN32)
    return()
  endif()
  execute_process(COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${SOURCE_DIR}/scripts/captionfx-windows.ps1"
                          start "${_windows_state}")
endfunction()

function(do_install)
  do_build()
  stop_running_windows()
  message(STATUS "CaptionFX: installing to ${PREFIX}")
  run("${CMAKE_COMMAND}" --install "${BUILD_DIR}" --config Release --prefix "${PREFIX}")
  file(MAKE_DIRECTORY "${PREFIX}/share/captionfx")
  file(COPY_FILE "${BUILD_DIR}/install_manifest.txt" "${KEPT_MANIFEST}")

  # Let desktops pick up the new menu entry and icon (best effort, Linux only).
  find_program(_desktop_db update-desktop-database)
  if(_desktop_db AND EXISTS "${PREFIX}/share/applications")
    execute_process(COMMAND "${_desktop_db}" "${PREFIX}/share/applications" OUTPUT_QUIET ERROR_QUIET)
  endif()
  find_program(_icon_cache gtk-update-icon-cache)
  if(_icon_cache AND EXISTS "${PREFIX}/share/icons/hicolor/index.theme")
    execute_process(COMMAND "${_icon_cache}" -q "${PREFIX}/share/icons/hicolor" OUTPUT_QUIET ERROR_QUIET)
  endif()

  set(_exe "${PREFIX}/bin/captionfx${CMAKE_EXECUTABLE_SUFFIX}")
  message(STATUS "CaptionFX installed: ${_exe}")
  if(NOT WIN32 AND NOT "$ENV{PATH}" MATCHES "(^|:)${PREFIX}/bin(:|$)")
    message(STATUS "Note: ${PREFIX}/bin is not on PATH; start it as ${_exe}")
  endif()
  # The old version keeps running from its replaced file until restarted.
  restart_running()
  start_running_windows()
endfunction()

function(do_uninstall)
  set(_manifest "")
  if(EXISTS "${KEPT_MANIFEST}")
    set(_manifest "${KEPT_MANIFEST}")
  elseif(EXISTS "${BUILD_DIR}/install_manifest.txt")
    set(_manifest "${BUILD_DIR}/install_manifest.txt")
  else()
    message(STATUS "CaptionFX: nothing to uninstall under ${PREFIX}")
    return()
  endif()
  message(STATUS "CaptionFX: uninstalling from ${PREFIX}")
  file(STRINGS "${_manifest}" _files)
  foreach(_f IN LISTS _files)
    if(EXISTS "${_f}" OR IS_SYMLINK "${_f}")
      file(REMOVE "${_f}")
      message(STATUS "  removed ${_f}")
    endif()
  endforeach()
  file(REMOVE "${KEPT_MANIFEST}")
  file(REMOVE_RECURSE "${PREFIX}/share/captionfx")  # only ever holds the manifest

  # A login entry (CaptionFX's "start at login") pointing at the removed program would fail
  # every login: the XDG autostart file on Linux, the LaunchAgent on macOS.
  if(CMAKE_HOST_APPLE)
    set(_autostart "$ENV{HOME}/Library/LaunchAgents/com.wheresjames.captionfx.plist")
  elseif(DEFINED ENV{XDG_CONFIG_HOME} AND NOT "$ENV{XDG_CONFIG_HOME}" STREQUAL "")
    set(_autostart "$ENV{XDG_CONFIG_HOME}/autostart/captionfx.desktop")
  else()
    set(_autostart "$ENV{HOME}/.config/autostart/captionfx.desktop")
  endif()
  if(EXISTS "${_autostart}")
    file(READ "${_autostart}" _entry)
    string(FIND "${_entry}" "${PREFIX}/bin/captionfx" _pos)
    if(_pos GREATER -1)
      if(CMAKE_HOST_APPLE)
        # Loaded since login: unloaded too (best effort; it may not be).
        execute_process(COMMAND id -u OUTPUT_VARIABLE _uid OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND launchctl bootout "gui/${_uid}/com.wheresjames.captionfx"
                        OUTPUT_QUIET ERROR_QUIET)
      endif()
      file(REMOVE "${_autostart}")
      message(STATUS "  removed ${_autostart}")
    endif()
  endif()
  find_program(_desktop_db update-desktop-database)
  if(_desktop_db AND EXISTS "${PREFIX}/share/applications")
    execute_process(COMMAND "${_desktop_db}" "${PREFIX}/share/applications" OUTPUT_QUIET ERROR_QUIET)
  endif()
  if(CMAKE_HOST_APPLE)
    message(STATUS "CaptionFX uninstalled. Settings in ~/Library/Application Support/CaptionFX were kept.")
  else()
    message(STATUS "CaptionFX uninstalled. Settings in ~/.config/captionfx were kept.")
  endif()
endfunction()

if(ACTION STREQUAL "build")
  do_build()
elseif(ACTION STREQUAL "install")
  do_install()
elseif(ACTION STREQUAL "uninstall")
  do_uninstall()
else()
  do_uninstall()
  do_install()
endif()
