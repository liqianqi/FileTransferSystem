add_executable(file_server
    main.cpp
    server_app.cpp
    thread_pool.cpp
    protocol.cpp
)

target_link_libraries(file_server PRIVATE common pthread)


