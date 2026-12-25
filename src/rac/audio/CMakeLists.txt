# src/rac/audio: the output limiter, rac/audio/limiter.h (stage A1, docs/DESIGN.md section 7): header-only, namespace
# rac::audio. The same code in rac1 native/1.0 c49b96ba (main 4b03be95) and rac3 508d412 apart from the namespace.
# vsync_mix.h and device_queue.h: a vsync in the output's form and the device's queue (docs/audio-output.md), header-only too.
rac_engine_add_module(audio)
