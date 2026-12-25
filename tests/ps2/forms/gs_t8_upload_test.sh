# (sourced by run.sh) gs_t8_upload_test.cpp
t gs_t8 -I"$F/gs_emu/rac3" -I"$F/vu1/rac3" -I"$F/ee_hw/rac3" "$here/gs_t8_upload_test.cpp" \
    "$F/vu1/rac3/vu1.cpp" "$P/vu_interpreter.cpp" "$P/vu_xgkick.cpp" "$P/ee_memory.cpp" "$here/../stubs.cpp"
