# ABI unit tests + engine harnesses, wired into CTest.

# All run-based tests now drive the REAL de-globalized XeTeX engine, which needs
# the in-memory io provider (texkit-std) to accept output. Without texkit-std
# there is no usable seam, so the whole suite is gated on it.
if(NOT TARGET texkit-std)
  message(STATUS "texkit-std not built (TEXKIT_BUILD_STD=OFF); skipping tests/")
  return()
endif()

# Core tests: link texkit-std (which re-exports texkit-core) so the mem provider
# from test_util.h is available.
foreach(t test_abi test_inert test_allocator)
  add_executable(${t} ${t}.c)
  target_link_libraries(${t} PRIVATE texkit-std)
  texkit_harden(${t})
  add_test(NAME ${t} COMMAND ${t})
endforeach()

# Concurrency harness needs the threads library explicitly.
add_executable(test_reentrancy test_reentrancy.c)
target_link_libraries(test_reentrancy PRIVATE texkit-std Threads::Threads)
texkit_harden(test_reentrancy)
add_test(NAME test_reentrancy COMMAND test_reentrancy)

# White-box bridge test: needs the private core headers + the engine headers
# (texkit_internal.h now pulls in the real xetexd.h).
add_executable(test_command_draw test_command_draw.c)
target_link_libraries(test_command_draw PRIVATE texkit-std)
target_include_directories(test_command_draw SYSTEM PRIVATE ${TEXKIT_ENGINE_INCLUDES})
target_include_directories(test_command_draw PRIVATE ${CMAKE_SOURCE_DIR}/src/core)
texkit_harden(test_command_draw)
add_test(NAME test_command_draw COMMAND test_command_draw)

# C++ facade test (subclass-style adapters).
add_executable(test_facade test_facade.cpp)
target_link_libraries(test_facade PRIVATE texkit-std)
texkit_harden(test_facade)
add_test(NAME test_facade COMMAND test_facade)

# In-memory provider test (real end-to-end through the mem provider).
add_executable(test_memory_provider test_memory_provider.c)
target_link_libraries(test_memory_provider PRIVATE texkit-std)
texkit_harden(test_memory_provider)
add_test(NAME test_memory_provider COMMAND test_memory_provider)

# Lambda-first facade test: Builder/lambdas/value-views/Result/RunOptions +
# MemoryFiles RAII. Needs texkit-std for the MemoryFiles provider.
add_executable(test_facade_fluent test_facade_fluent.cpp)
target_link_libraries(test_facade_fluent PRIVATE texkit-std)
texkit_harden(test_facade_fluent)
add_test(NAME test_facade_fluent COMMAND test_facade_fluent)

# Safety: real-engine runs spawn full TeX instances (test_reentrancy several at
# once), so cap every test's runtime — a regression can't hang CI.
set_tests_properties(test_abi test_inert test_allocator test_reentrancy
  test_command_draw test_facade test_memory_provider test_facade_fluent
  PROPERTIES TIMEOUT 120)
