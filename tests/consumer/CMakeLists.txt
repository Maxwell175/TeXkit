# A standalone downstream project that consumes the installed TeXkit SDK exactly
# as a third party would: find_package(TeXkit) + target_link_libraries. Built
# OUT of the main tree (its own cmake invocation) against an install prefix, to
# prove the relocatable package config works end to end.
#
#   cmake -S tests/consumer -B build-consumer \
#         -DCMAKE_PREFIX_PATH=<sdk-install-prefix>
#   cmake --build build-consumer
#   ctest --test-dir build-consumer
cmake_minimum_required(VERSION 3.16)
project(texkit_consumer LANGUAGES C)

find_package(TeXkit REQUIRED)

add_executable(consumer consumer.c)
target_link_libraries(consumer PRIVATE TeXkit::std)

enable_testing()
add_test(NAME consumer COMMAND consumer)
set_tests_properties(consumer PROPERTIES TIMEOUT 120)
