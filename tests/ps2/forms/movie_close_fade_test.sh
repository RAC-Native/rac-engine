# (sourced by run.sh) movie_close_fade_test.cpp
for knob in "" -DRAC_PS2_MOVIE_CLOSE_FADE=1; do
    t movie $knob -DRAC_PS2_MOVIE_BUILTIN=1 "$here/movie_close_fade_test.cpp" "$P/movie_hw.cpp"
    if [[ -z ${CXX:-} ]] && pkg-config --exists libavcodec libavutil 2> /dev/null; then
        t movie_av $knob -DRAC_PS2_MOVIE_AVCODEC=1 "$here/movie_close_fade_test.cpp" "$P/movie_hw.cpp" $(pkg-config --cflags --libs libavcodec libavutil)
    fi
done
