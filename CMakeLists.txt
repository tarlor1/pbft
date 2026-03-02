cmake_minimum_required (VERSION 3.10)

# MSVC Hot Reload Policy
if (POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

project ("pbft-research")

find_package(OpenSSL REQUIRED)
find_package(gRPC CONFIG REQUIRED)
find_package(Protobuf CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)

set (PROTO_FILES proto/pbft.proto)
add_library(pbft_proto ${PROTO_FILES} "include/timer.h")
target_link_libraries(pbft_proto
	PUBLIC
		protobuf::libprotobuf
		gRPC::grpc
		gRPC::grpc++
)

target_include_directories(pbft_proto 
    PUBLIC 
        ${CMAKE_CURRENT_BINARY_DIR}
        ${CMAKE_CURRENT_BINARY_DIR}/proto
)

protobuf_generate(TARGET pbft_proto LANGUAGE cpp)
protobuf_generate(
    TARGET pbft_proto 
    LANGUAGE grpc 
    GENERATE_EXTENSIONS .grpc.pb.h .grpc.pb.cc 
    PLUGIN "protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>"
)

add_library(pbft_config src/config.cc "include/timer.h")
target_include_directories(pbft_config PUBLIC include)
target_link_libraries(pbft_config PUBLIC nlohmann_json::nlohmann_json)

add_library(pbft_crypto src/crypto.cc "include/timer.h")
target_include_directories(pbft_crypto PUBLIC include)
target_link_libraries(pbft_crypto PUBLIC OpenSSL::Crypto OpenSSL::SSL)

add_library(pbft_database src/database.cc)
target_include_directories(pbft_database PUBLIC include)
target_link_libraries(pbft_database PUBLIC unofficial::sqlite3::sqlite3 pbft_proto)

add_library(pbft_server_lib src/pbft_server.cc)
target_include_directories(pbft_server_lib PUBLIC include)
target_link_libraries(pbft_server_lib PUBLIC pbft_proto pbft_config pbft_crypto pbft_database gRPC::grpc++)

add_executable(pbft_server src/server_main.cc)
target_link_libraries(pbft_server PRIVATE pbft_server_lib)

add_library(pbft_client_lib src/pbft_client.cc)
target_include_directories(pbft_client_lib PUBLIC include)
target_link_libraries(pbft_client_lib PUBLIC pbft_proto pbft_config pbft_crypto gRPC::grpc++)

add_executable(pbft_client src/client_main.cc)
target_link_libraries(pbft_client PRIVATE pbft_client_lib)

configure_file(config/nodes.json ${CMAKE_BINARY_DIR}/nodes.json COPYONLY)
configure_file(config/clients.json ${CMAKE_BINARY_DIR}/clients.json COPYONLY)