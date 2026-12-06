# packages/ext/g3d/CMakeLists.txt — G3D 3D 扩展（glTF 加载 + mesh 渲染，kwik.ext.g3d）
option(KWIK_ENABLE_G3D "Build G3D extension" ON)
if(NOT KWIK_ENABLE_G3D)
    return()
endif()

# 快照守卫（防御性）：源码随主仓分发，理论必然存在；缺则跳过防误删后 configure 报错
if(NOT EXISTS ${PROJECT_SOURCE_DIR}/third_party/fastgltf/CMakeLists.txt)
    message(STATUS "G3D 扩展：third_party/fastgltf 缺失，跳过构建")
    return()
endif()

add_library(kwik_ext_g3d)
target_sources(kwik_ext_g3d
    PUBLIC
        FILE_SET cxx_modules TYPE CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES
            interface/g3d.cppm
    PRIVATE
        impl/g3d.cpp
        impl/g3d_gltf.cpp
        impl/bindings.cpp
)
target_link_libraries(kwik_ext_g3d
    PRIVATE
        kwik_core
        kwik_element
        kwik_render
        kwik_bridge
        kwik_engine
        kwik_utils   # kwik_snprintf（C printf 桥在 utils；定义库须排在使用库之后）
        qjs
        kwik_stb      # stb_image.h 声明（材质贴图解码；实现符号来自 kwik_element）
        TernMath
        fastgltf
)
target_include_directories(kwik_ext_g3d PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(kwik_ext_g3d PRIVATE KWIK_EXT_G3D_MODULE)
# SDK 安装：归档 + 模块接口 + glTF 三方（fastgltf/simdjson 归档 ~15MB，
# 同样按符号拉取）
install(TARGETS kwik_ext_g3d
    FILE_SET cxx_modules DESTINATION share/kwik-ui/modules/ext/g3d
    ARCHIVE DESTINATION lib
)
install(FILES
    "$<TARGET_FILE:fastgltf>"
    "$<TARGET_FILE:simdjson>"
    DESTINATION lib
)
