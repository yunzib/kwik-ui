# packages/render/shaders.cmake — Slang 着色器编译配置
#
# 由 packages/render/CMakeLists.txt 通过 include() 引入。
# 依赖 kwik_render 目标已定义。

# ── 查找 slangc ───────────────────────────────────────────────
find_program(SLANGC slangc REQUIRED)
if(NOT SLANGC)
    message(FATAL_ERROR "slangc not found — install Vulkan SDK with Slang")
endif()

# ── 目录 ──────────────────────────────────────────────────────
set(SHADER_SRC_DIR ${PROJECT_SOURCE_DIR}/shaders)
set(SHADER_GEN_DIR ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_GEN_DIR})

# ── Rect ──────────────────────────────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/rect_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/rect.slang
            -entry vertexMain -stage vertex
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/rect.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/rect.slang
            -entry fragmentMain -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/rect.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/rect.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/rect.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/rect_shaders.h
        -DNAME=kRect
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/rect.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling rect shaders to embedded SPIR-V header"
)
target_include_directories(kwik_render PRIVATE ${SHADER_GEN_DIR})
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/rect_shaders.h)

# ── Glyph ─────────────────────────────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/glyph_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/glyph.slang
            -entry vertexMain -stage vertex
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/glyph.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/glyph.slang
            -entry fragmentMain -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/glyph.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/glyph.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/glyph.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/glyph_shaders.h
        -DNAME=kGlyph
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/glyph.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling glyph shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/glyph_shaders.h)

# ── Image ─────────────────────────────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/image_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/image.slang
            -entry vertexMain -stage vertex
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/image.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/image.slang
            -entry fragmentMain -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/image.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/image.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/image.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/image_shaders.h
        -DNAME=kImage
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    # image_common.slang 为 #include 公共段（与 image_yuv 共用），改动须触发重编
    DEPENDS ${SHADER_SRC_DIR}/image.slang ${SHADER_SRC_DIR}/image_common.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling image shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/image_shaders.h)

# ── Image YUV（V1 推流批 2：流纹理 YUV 平面着色器转色）────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/image_yuv_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/image_yuv.slang
            -entry vertexMain -stage vertex
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/image_yuv.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/image_yuv.slang
            -entry fragmentMain -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/image_yuv.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/image_yuv.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/image_yuv.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/image_yuv_shaders.h
        -DNAME=kImageYuv
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/image_yuv.slang ${SHADER_SRC_DIR}/image_common.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling image YUV shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/image_yuv_shaders.h)

# ── Triangle ──────────────────────────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/triangle_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/triangle.slang
            -entry vertexMain -stage vertex
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/triangle.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/triangle.slang
            -entry fragmentMain -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/triangle.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/triangle.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/triangle.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/triangle_shaders.h
        -DNAME=kTriangle
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/triangle.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling triangle shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/triangle_shaders.h)

# ── Mesh (3D, G3D 组件) ───────────────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/mesh_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/mesh.slang
            -entry vertexMain -stage vertex
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/mesh.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/mesh.slang
            -entry fragmentMain -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/mesh.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/mesh.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/mesh.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/mesh_shaders.h
        -DNAME=kMesh
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/mesh.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling mesh shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/mesh_shaders.h)

# ── Mesh 贴图变体（材质最小支持：uv 采样 frag，vert 与纯色版共用） ──
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/mesh_tex_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/mesh.slang
            -entry fragmentMainTextured -stage fragment
            -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/mesh_tex.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/mesh.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/mesh_tex.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/mesh_tex_shaders.h
        -DNAME=kMeshTex
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    # mesh.vert.spv 是上一条 mesh_shaders.h 命令的副产物（非显式 OUTPUT）：
    # 并行构建下必须依赖其主产物，否则本命令可能先跑而读不到 vert spv
    DEPENDS ${SHADER_SRC_DIR}/mesh.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
            ${SHADER_GEN_DIR}/mesh_shaders.h
    COMMENT "Compiling mesh textured shader to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/mesh_tex_shaders.h)

# ── Backdrop 捕捉/模糊（分离高斯）──────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/backdrop_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/backdrop.slang
            -entry vertexMain -stage vertex -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/backdrop.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/backdrop.slang
            -entry fragmentMain -stage fragment -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/backdrop.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/backdrop.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/backdrop.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/backdrop_shaders.h
        -DNAME=kBackdrop
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/backdrop.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling backdrop blur shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/backdrop_shaders.h)

# ── Backdrop 合成（圆角 quad）──────────────────────────────────
add_custom_command(
    OUTPUT ${SHADER_GEN_DIR}/backdrop_quad_shaders.h
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/backdrop_quad.slang
            -entry vertexMain -stage vertex -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/backdrop_quad.vert.spv
    COMMAND ${SLANGC} ${SHADER_SRC_DIR}/backdrop_quad.slang
            -entry fragmentMain -stage fragment -target spirv -profile glsl_450
            -o ${SHADER_GEN_DIR}/backdrop_quad.frag.spv
    COMMAND ${CMAKE_COMMAND}
        -DVERT_SPV=${SHADER_GEN_DIR}/backdrop_quad.vert.spv
        -DFRAG_SPV=${SHADER_GEN_DIR}/backdrop_quad.frag.spv
        -DOUTPUT=${SHADER_GEN_DIR}/backdrop_quad_shaders.h
        -DNAME=kBackdropQuad
        -P ${SHADER_SRC_DIR}/spv_to_header.cmake
    DEPENDS ${SHADER_SRC_DIR}/backdrop_quad.slang ${SHADER_SRC_DIR}/spv_to_header.cmake
    COMMENT "Compiling backdrop composite shaders to embedded SPIR-V header"
)
target_sources(kwik_render PRIVATE ${SHADER_GEN_DIR}/backdrop_quad_shaders.h)