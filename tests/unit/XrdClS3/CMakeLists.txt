# XrdClS3Obj only exists when libcurl was found
if(NOT TARGET XrdClS3Obj)
  return()
endif()

add_unit_tests(
  SOURCES
    XrdClS3DownloadHandler.cc
    XrdClS3Factory.cc
    XrdClS3File.cc
  LIBRARIES
    XrdClS3Obj
)

# The factory reads the settings of the plug-in files only once in a process,
# thus the tests of these settings have their own executable
add_unit_tests(pluginconfig
  SOURCES
    XrdClS3FactoryPluginConfig.cc
  LIBRARIES
    XrdClS3Obj
)
