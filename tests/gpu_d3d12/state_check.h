// tests/gpu_d3d12/state_check.h: what the debug layer says of buffers' states, without it (Wine has none, Windows' is an optional
// feature): the calls that name a buffer are watched, and each must find it in the state it asks for, by Direct3D 12's rules.
#pragma once

struct ID3D12Device;

namespace gpu_test {
struct StateCounts {
    long long checked = 0, unknown = 0;  // uses of a buffer looked at; views of one never seen made (not watched)
    int tables = 0, late = 0;            // tables of functions changed; those first met in a call
};
// From here every buffer and command list `d` makes are watched, until the program ends. False: a wrong state made on purpose was
// not seen, so state_errors() says nothing here
bool watch_states(ID3D12Device* d);
int state_errors();  // the wrong states since it was last called (each printed when it was seen)
StateCounts state_counts();
}  // namespace gpu_test
