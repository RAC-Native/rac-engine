# GLM is supplied by the game, just as for its renderer.
rac_engine_add_module(motion SOURCES camera.cpp poses.cpp DEPS rac::anim glm_headers)
