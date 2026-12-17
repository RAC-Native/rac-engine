# The folding step's bodies for the maths routines (docs/shared-math.md): what rac/math has once is called, not folded.
# A game lists where each is, <address in its first level> <name of BODIES>, and which VU0 programs it has (RAC3: tools/codegen/gen/math.txt):
#   programs Second
#   40bef8 vec3_dot_fpu
# fold_levels.py --math <that file> proves the level's function the same in all the levels as it does the others', and then writes
# the call in place of the body. Gone with the body are the registers it left: the EE's caller-saved ones and VU0's. Compiled callers
# read none of them; a hand-written one has to be looked at before its callee is listed.
INCLUDES = '#include <rac/math/mem.h>\n#include <rac/math/trig.h>\n'
HELPERS = '''namespace math = RAC_PS2_NS::math;
using FoldTrig = math::Trig<math::Programs::%s>;
namespace {
template <class T = math::Vec4>
[[maybe_unused]] inline T& at16(uint64_t a) { return *static_cast<T*>(ee_ram_ptr(static_cast<uint32_t>(a) & ~15u)); }
[[maybe_unused]] inline uint32_t w(uint64_t a) { return static_cast<uint32_t>(a); }
[[maybe_unused]] inline int32_t i(uint64_t a) { return static_cast<int32_t>(a); }
}  // namespace

'''
V = 'at16(%s)'
M = 'at16<math::Mat4>(%s)'
P = 'at16<math::Pose>(%s)'


def call(fn, *args):
    return '%s(%s)' % (fn, ', '.join(args))


def v(*regs):
    return [V % r for r in regs]


def m(*regs):
    return [M % r for r in regs]


f12, f13 = 'f12_in', 'f13_in'
a0, a1, a2, a3, t0, t1, t2 = ('%s_in' % r for r in ('a0', 'a1', 'a2', 'a3', 't0', 't1', 't2'))
T = 'FoldTrig::'
# name: (what comes back: '' nothing, 'f' $f0, 'i' a signed word in $v0, 'u' an unsigned word, 'd' $v0 whole; the call)
BODIES = {
    'timer_tick_i32': ('i', call('math::timer_tick', 'ee_ref<int32_t>(w(a0_in))')),
    'timer_tick_i16': ('i', call('math::timer_tick', 'ee_ref<int16_t>(w(a0_in))')),
    'timer_tick_u8': ('i', call('math::timer_tick', 'ee_ref<uint8_t>(w(a0_in))')),
    'mem_fill32': ('', 'math::mem_fill32(w(a0_in), w(a1_in), i(a2_in))'),
    'mem_clear128': ('', 'math::mem_clear128(w(a0_in), i(a1_in))'),
    'mem_zero': ('', 'math::mem_zero(w(a0_in), i(a1_in))'),
    'mem_copy': ('', 'math::mem_copy(w(a0_in), w(a1_in), i(a2_in))'),
    'mem_copy128_down': ('', 'math::mem_copy128_down(w(a0_in), w(a1_in), i(a2_in))'),
    'mem_or128': ('', 'math::mem_or128(w(a0_in), w(a1_in), w(a2_in), i(a3_in))'),
    'vec_set_ones': ('', call('math::vec_set_ones', *v(a0))),
    'vec4_abs': ('', call('math::vec4_abs', *v(a0, a1))),
    'vec4_max': ('', call('math::vec4_max', *v(a0, a1, a2))),
    'vec4_min': ('', call('math::vec4_min', *v(a0, a1, a2))),
    'vec4_scale': ('', call('math::vec4_scale', *v(a0, a1), f12)),
    'vec3_scale': ('', call('math::vec3_scale', *v(a0, a1), f12)),
    'vec3_scale_a1': ('', call('math::vec3_scale', *v(a1, a1), f12)),
    'vec3_div': ('', call('math::vec3_div', *v(a0, a1), f12)),
    'vec3_lerp': ('', call(T + 'vec3_lerp', *v(a0, a1, a2), f12)),
    'vec3_cross_ba': ('', call('math::vec3_cross_ba', *v(a0, a1, a2))),
    'vec3_dot_fpu': ('f', call('math::vec3_dot_fpu', *v(a0, a1))),
    'vec3_length': ('f', call('math::vec3_length', *v(a0))),
    'vec2_length': ('f', call('math::vec2_length', *v(a0))),
    'vec3_length2': ('f', call('math::vec3_length2', *v(a0))),
    'vec3_distance': ('f', call('math::vec3_distance', *v(a0, a1))),
    'vec2_distance': ('f', call('math::vec2_distance', *v(a0, a1))),
    'vec3_distance2': ('f', call('math::vec3_distance2', *v(a0, a1))),
    'vec2_distance2': ('f', call('math::vec2_distance2', *v(a0, a1))),
    'point_in_sphere': ('i', call('math::point_in_sphere', *v(a0, a1))),
    'spheres_overlap': ('i', call('math::spheres_overlap', *v(a0, a1))),
    'in_front_of': ('i', call('math::in_front_of', *v(a0, a1, a2))),
    'vec3_set_length': ('', call('math::vec3_set_length', *v(a0, a1), f12)),
    'vec2_set_length': ('', call('math::vec2_set_length', *v(a0, a1), f12)),
    'vec3_clamp_length': ('i', call('math::vec3_clamp_length', *v(a0, a1), f12)),
    'vec2_clamp_length': ('i', call('math::vec2_clamp_length', *v(a0, a1), f12)),
    'vec3_reflect': ('', call('math::vec3_reflect', *v(a0, a1, a2))),
    'rgba_to_vec': ('', call('math::rgba_to_vec', V % a0, 'w(a1_in)')),
    'vec_to_rgba': ('u', call('math::vec_to_rgba', *v(a0))),
    's16x4_to_vec4': ('', call('math::s16x4_to_vec4', V % a0, a1)),
    'vec4_to_s16x4': ('d', call('math::vec4_to_s16x4', V % a0, f12)),
    'rgba_lerp': ('u', 'math::rgba_lerp(w(a0_in), w(a1_in), f12_in)'),
    'rgba_mul': ('u', 'math::rgba_mul(w(a0_in), w(a1_in))'),
    'sin_vu': ('f', call(T + 'sin_vu', f12)),
    'cos_vu': ('f', call(T + 'cos_vu', f12)),
    'asin_f': ('f', call('math::asin_f', f12)),
    'atan2_f': ('f', call('math::atan2_f', f12, f13)),
    'angle_add': ('f', call('math::angle_add', f12, f13)),
    'angle_sub': ('f', call('math::angle_sub', f12, f13)),
    'angle_wrap': ('f', call('math::angle_wrap', f12)),
    'angle_dist': ('f', call('math::angle_dist', f12, f13)),
    'fmod_f': ('f', call('math::fmod_f', f12, f13)),
    'mat3_identity': ('', call('math::mat3_identity', *m(a0))),
    'mat4_identity': ('', call('math::mat4_identity', *m(a0))),
    'mat4_scaling': ('', call('math::mat4_scaling', *m(a0), f12)),
    'mat3_copy': ('', call('math::mat3_copy', *m(a0, a1))),
    'mat3_copy_affine': ('', call('math::mat3_copy_affine', *m(a0, a1))),
    'mat3_transpose': ('', call(T + 'mat3_transpose', *m(a0, a1))),
    'mat3_transpose_affine': ('', call(T + 'mat3_transpose_affine', *m(a0, a1))),
    'mat3_transform': ('', call('math::mat3_transform', *v(a0, a1), M % a2)),
    'mat4_transform': ('', call('math::mat4_transform', *v(a0, a1), M % a2)),
    'mat3_mul': ('', call('math::mat3_mul', *m(a0, a1, a2))),
    'mat4_mul': ('', call('math::mat4_mul', *m(a0, a1, a2))),
    'euler_to_mat3': ('', call(T + 'euler_to_mat3', M % a0, V % a1)),
    'euler_to_mat4': ('', call(T + 'euler_to_mat4', M % a0, V % a1)),
    'euler_to_mat4_fpu': ('', call('math::euler_to_mat4_fpu', M % a0, V % a1)),
    'quat_mul': ('', call('math::quat_mul', *v(a0, a1, a2))),
    'quat_nlerp': ('', call('math::quat_nlerp', *v(a0, a1, a2), f12)),
    'quat_from_axis_angle': ('', call(T + 'quat_from_axis_angle', V % a0, 'i(a1_in)', f12)),
    'quat_to_mat3': ('', call(T + 'quat_to_mat3', M % a1, V % a0)),
    'quat_to_mat4': ('', call(T + 'quat_to_mat4', M % a1, V % a0)),
    'quat_scale_to_mat4': ('', call('math::quat_scale_to_mat4', M % a3, *v(a0, a1, a2))),
    'quat_rotate': ('', call('math::quat_rotate', *v(a0, a1, a2))),
    'quat_rotate3': ('', call('math::quat_rotate3', *v(a0, a1, a2, a3, t0, t1, t2))),
    'rotate_about': ('', call(T + 'rotate_about', *v(a0, a1, a2), f12)),
    'pose_lerp': ('', call('math::pose_lerp', *(P % r for r in (a0, a1, a2)), f12)),
}
RETURNS = {
    '': '    %s;\n    return TrRet{g_xr[2].lo, f0_in};',
    'f': '    return TrRet{g_xr[2].lo, %s};',
    'i': '    return TrRet{static_cast<uint64_t>(static_cast<int64_t>(%s)), f0_in};',
    'u': '    return TrRet{static_cast<uint64_t>(%s), f0_in};',
    'd': '    return TrRet{%s, f0_in};',
}


def read(path):
    """(the helpers' text, {address: body})"""
    programs, at = None, {}
    for n, line in enumerate(open(path), 1):
        f = line.split('#')[0].split()
        if not f:
            continue
        assert len(f) == 2, '%s:%d' % (path, n)
        if f[0] == 'programs':
            programs = f[1]
            continue
        back, text = BODIES[f[1]]
        assert int(f[0], 16) not in at, '%s:%d: twice' % (path, n)
        at[int(f[0], 16)] = '\n' + RETURNS[back] % text + '\n}'
    assert programs in ('First', 'Second'), path
    return HELPERS % programs, at
