# PlayStation Vita forward renderer (vitaGL / OpenGL ES 2.0 + S3TC hardware DDS)
# Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

add_library(xrRenderVitaGL STATIC
    vita_texture.cpp
    vita_ui_render.cpp
    vita_world_render.cpp
)

target_include_directories(xrRenderVitaGL PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_include_directories(xrRenderVitaGL PRIVATE
    ${OGSR_ENGINE_DIR}/xr_3da
    ${OGSR_ENGINE_DIR}/Include
    ${OGSR_ENGINE_DIR}/Layers/xrRender
)

target_compile_definitions(xrRenderVitaGL PUBLIC
    XRRENDER_STATIC
    XR_RENDER_VITAGL
)
target_compile_definitions(xrRenderVitaGL PRIVATE
    NDEBUG
)

target_link_libraries(xrRenderVitaGL PUBLIC
    xrCore
    xrCDB
    xrParticles
    Luabind
    vitaGL
    vitaShaRK
    SceShaccCgExt
    mathneon
)
