#pragma once
// rac/anim/pose.h: the pose of a moby's joints (docs/shared-anim.md): the keyframes blended, the blend channels and the layers over them,
// the hierarchy and the bind matrices, as the games' moby pass does before it skins the vertices. The original's bits, on a thread in
// the EE's float mode (rac/ps2/ps2_fpu.h).
#include <rac/math/vec.h>

#include <cstdint>

namespace RAC_PS2_NS::anim {

inline constexpr int32_t kMaxJoints = 112;  // (what the scratchpad held of them)

// RAC1, RAC2, RAC3: the job at the EE address `job` (0x40 bytes: JobField) to its joints' matrices, joint to world-less model space, rows
// as the skinning reads them. Returns how many (at least 1: a job with no joints gives the identity). The originals leave them at the
// start of the scratchpad, where the skinning looks for them: give that as `out` in their place.
int32_t pose_joints(uint32_t job, math::Mat4* out);

// For callers preserving the original work buffer, pass its EE address as
// it stood on entry. Keys for a longer skeleton can see links past the last
// joint. The buffer is read only, and the two-argument form needs no buffer.
int32_t pose_joints(uint32_t job, math::Mat4* out, uint32_t work);

// A validated private copy with every link rebased to an offset in bytes.
// No reads from the live job or scratchpad.
int32_t pose_snapshot(const uint8_t* bytes, uint32_t job, math::Mat4* out);

// Deadlocked, whose poses are made earlier, in the mobys' update: `count` matrices at `pose` (4 quadwords each) times the bind matrices at
// `bind` (3 quadwords each, by columns)
int32_t bind_pose(uint32_t pose, uint32_t bind, int32_t count, math::Mat4* out);

// the fields of a job
namespace job {
inline constexpr uint32_t kBlend = 0x04;     // f32: from the first keyframe (0: that one alone) to the second
inline constexpr uint32_t kChannels = 0x08;  // the blend channels' list
inline constexpr uint32_t kLayers = 0x0c;    // the layers' list
inline constexpr uint32_t kCount = 0x10;     // s16
inline constexpr uint32_t kFlags = 0x12;     // s16; 0x400: the blended rotations not brought back to length 1
inline constexpr uint32_t kRest = 0x18;      // per joint its translation at rest and its parent (0: none; the joint's place in the scratchpad)
inline constexpr uint32_t kBind = 0x1c;      // a matrix a joint
inline constexpr uint32_t kKey = 0x20;       // two keyframes, 0x10 bytes each:
inline constexpr uint32_t kKeyAt = 0, kKeyScales = 8, kKeyMoves = 12, kKeyMoveCount = 14;  // (+4: its quadwords)
}  // namespace job

}  // namespace RAC_PS2_NS::anim
