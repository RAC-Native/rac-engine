#pragma once
#include <glm/glm.hpp>
#include <cstdint>

namespace rac::motion {
enum Result { kExtrapOk = 0, kExtrapNoHistory = 1, kExtrapGap = 2, kExtrapMove = 3, kExtrapTurn = 4 };

struct Limits {
    uint64_t gap;
    double move, degrees;
    double factor, extra_move, extra_degrees; // relative to the preceding velocity
};

// Column-major affine transforms. Keep scale and handedness, hold cur on refusal.
bool affine(const glm::dmat4& prev, const glm::dmat4& cur, double gap, double ahead,
            double max_move, double max_turn_deg, glm::dmat4& out);

class Camera {
    struct Step {
        bool ok = false;
        uint64_t frame = 0;
        glm::mat4 view{1};
    } prev2, prev, cur;
    Limits limits;
public:
    explicit Camera(Limits l) : limits(l) {}
    void note(uint64_t frame, const glm::mat4& view);
    const glm::mat4& latest() const { return cur.view; }
    // Returns a world transform. A known next record replaces velocity.
    // Passing a null record holds at a block boundary.
    Result carry(uint64_t frame, double fraction, glm::dmat4& out) const;
    Result recorded(uint64_t frame, double fraction, const glm::dmat4* next,
                    double move, double degrees, glm::dmat4& out) const;
private:
    Result ready(uint64_t frame) const;
};
} // namespace rac::motion
