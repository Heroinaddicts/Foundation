cmake_minimum_required(VERSION 3.22)
project(FoundationSafeThreadChecks LANGUAGES CXX)
enable_testing()
find_package(Threads REQUIRED)
include("../../UtilsApi.cmake")

add_library(ThreadCheckUtils STATIC ThreadCheckUtils.cpp)
target_link_libraries(ThreadCheckUtils PUBLIC Foundation::UtilsApi Threads::Threads)

# Only the startup check replaces operator new. The real scheduler runs in
# another process with its normal allocation and shutdown paths.
add_executable(SafeThreadStartup SafeThreadStartup.cpp)
target_link_libraries(SafeThreadStartup PRIVATE ThreadCheckUtils)
add_test(NAME SafeThreadStartup COMMAND SafeThreadStartup)
set_tests_properties(SafeThreadStartup PROPERTIES TIMEOUT 10)

add_executable(TaskCompletionBudget
    ../TaskCompletionBudget.cpp
    ../../Components/Task/TaskManager.cpp
    ../../Components/Task/TaskGroup.cpp)
target_include_directories(TaskCompletionBudget PRIVATE ../../FoundationApi ../../Components/Interface)
target_link_libraries(TaskCompletionBudget PRIVATE ThreadCheckUtils)
add_test(NAME TaskCompletionBudget COMMAND TaskCompletionBudget)
