# (sourced by run.sh) ee_mmi_half_test.cpp
for knob in "" -DRAC_PS2_EE_MMI_HALF=1; do
    t mmi $knob -I"$F/ee_hw/rac3" "$here/ee_mmi_half_test.cpp" "$P/ee_interpreter.cpp" "$P/vu_interpreter.cpp" "$P/vu_xgkick.cpp" "$P/ee_memory.cpp" "$here/../stubs.cpp"
done
