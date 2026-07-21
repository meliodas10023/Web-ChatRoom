cmake_minimum_required(VERSION 3.16)
project(chatapp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 编译选项
add_compile_options(-Wall -O2)

# 头文件目录
include_directories(${CMAKE_SOURCE_DIR}/include)

# 查找 MySQL 头文件路径
find_path(MYSQL_INCLUDE_DIR mysql.h
    PATHS /usr/include/mysql /usr/local/include/mysql
)
if(MYSQL_INCLUDE_DIR)
    include_directories(${MYSQL_INCLUDE_DIR})
endif()

# 公共链接库
find_package(Threads REQUIRED)
find_library(HIREDIS_LIB hiredis)
find_library(MYSQLCLIENT_LIB mysqlclient)
find_library(ZSTD_LIB zstd)
find_library(SSL_LIB ssl)
find_library(CRYPTO_LIB crypto)
find_library(RESOLV_LIB resolv)

set(COMMON_LIBS
    Threads::Threads
    ${HIREDIS_LIB}
    ${MYSQLCLIENT_LIB}
    ${ZSTD_LIB}
    ${SSL_LIB}
    ${CRYPTO_LIB}
    ${RESOLV_LIB}
)

# 主目标: chatserver
add_executable(chatserver src/main.cpp)
target_link_libraries(chatserver PRIVATE ${COMMON_LIBS})

# 基准测试: benchmark
add_executable(benchmark src/benchmark.cpp)
target_link_libraries(benchmark PRIVATE Threads::Threads)

# WebSocket 基准测试: ws_bench
add_executable(ws_bench src/ws_bench.cpp)
target_link_libraries(ws_bench PRIVATE Threads::Threads)

# 安装 web 静态文件到构建目录
file(COPY ${CMAKE_SOURCE_DIR}/web DESTINATION ${CMAKE_BINARY_DIR})
