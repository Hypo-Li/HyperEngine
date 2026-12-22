find_package(httplib CONFIG REQUIRED)

add_smart_library(McpServer)
target_link_libraries(McpServer PUBLIC Engine PRIVATE httplib::httplib)
