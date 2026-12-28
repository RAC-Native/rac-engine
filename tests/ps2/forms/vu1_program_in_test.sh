# (sourced by run.sh) vu1_program_in_test.cpp
for knob in "" -DRAC_PS2_VU1_PROGRAM_MEMO=1; do
    t vu1 $knob -I"$F/vu1/rac3" "$here/vu1_program_in_test.cpp" "$F/vu1/rac3/vu1.cpp" "$P/vu_interpreter.cpp" "$P/vu_xgkick.cpp"
done
