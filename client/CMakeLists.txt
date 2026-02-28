add_executable(file_client
    main.cpp
    protocol.cpp
)

target_link_libraries(file_client PRIVATE common pthread)


