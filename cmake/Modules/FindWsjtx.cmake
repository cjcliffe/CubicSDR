# - Find WSJTX
# Find the native WSJTX includes and library
#
#  WSJTX_INCLUDES    - where to find wsjtx/version.h
#  WSJTX_LIBRARIES   - List of libraries when using libwsjtx.
#  WSJTX_FOUND       - True if WSJTX found.
#

find_path (WSJTX_INCLUDES wsjtx/version.h)

find_library (WSJTX_LIBRARIES NAMES wsjtx)

# handle the QUIETLY and REQUIRED arguments and set WSJTX_FOUND to TRUE if
# all listed variables are TRUE
include (FindPackageHandleStandardArgs)
find_package_handle_standard_args (Wsjtx DEFAULT_MSG WSJTX_LIBRARIES WSJTX_INCLUDES)

#mark_as_advanced (WSJTX_LIBRARIES WSJTX_INCLUDES)
