add_library(gyro_tfoc OBJECT tfoc_engine.cpp)
target_include_directories(gyro_tfoc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(gyro_tfoc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../core")
target_link_libraries(gyro_tfoc PRIVATE gyro_options)
