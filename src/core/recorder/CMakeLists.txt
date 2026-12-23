if(WIN32)
    add_library(swooframe_core_recorder STATIC
        recorder_controller.cpp
        recorder_configuration.cpp
        recording_spool.cpp
        mf_mp4_encoder.cpp
        mf_mp4_reader.cpp
        wasapi_audio_mixer.cpp
        gif_webp_encoder.cpp
        gif_palette.cpp
        webp_lossless.cpp
        input_cam_compositor.cpp
        mf_camera.cpp
        camera_feed.cpp
    )
    target_link_libraries(swooframe_core_recorder PUBLIC swooframe_contracts PRIVATE
        swooframe_core_capture swooframe_core_config Qt6::Gui
        mf mfplat mfreadwrite mfuuid ole32 uuid user32)
endif()
