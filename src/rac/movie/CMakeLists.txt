# src/rac/movie: the games' movies played natively (docs/native-engine.md, N8): movie.h. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
# The MPEG-2 decoding is FFmpeg's: the game's target ffmpeg_avcodec (libavcodec and libavutil), made before the engine's
# add_subdirectory. Without it a movie does not open, and the game goes on as if it had been skipped.
find_package(Threads REQUIRED)
rac_engine_add_module(movie SOURCES movie.cpp)
target_link_libraries(rac_movie PRIVATE Threads::Threads)
if(TARGET ffmpeg_avcodec)
    target_link_libraries(rac_movie PRIVATE ffmpeg_avcodec)
    target_compile_definitions(rac_movie PRIVATE RAC_MOVIE_AVCODEC=1)
endif()
