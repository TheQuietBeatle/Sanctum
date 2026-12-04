# CMake generated Testfile for 
# Source directory: F:/graphics2/Sanctum
# Build directory: F:/graphics2/Sanctum/build_review
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test(sanctum_navigation_tests "F:/graphics2/Sanctum/build_review/sanctum_navigation_tests.exe")
set_tests_properties(sanctum_navigation_tests PROPERTIES  _BACKTRACE_TRIPLES "F:/graphics2/Sanctum/CMakeLists.txt;17;add_test;F:/graphics2/Sanctum/CMakeLists.txt;0;")
subdirs("_deps/glfw-build")
subdirs("_deps/glm-build")
