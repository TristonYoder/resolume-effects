add_ffgl_plugin(LyricFlip
    BUNDLE_ID studio.7andco.ffgl.lyricflip
    SOURCES LyricFlip.cpp AdvancedOutput.cpp)

if(WIN32)
    # SHGetFolderPathW, to find Documents for the Advanced Output files.
    target_link_libraries(LyricFlip PRIVATE shell32)
endif()
