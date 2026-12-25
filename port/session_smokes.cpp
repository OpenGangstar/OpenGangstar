#include "session_smokes.h"

std::optional<size_t> cityNearestRespawnTarget(const std::vector<CityCinematicPlacement>& targets,
                                               const std::array<float, 3>& position)
{
    std::optional<size_t> nearest;
    float best = 0;
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& other = targets[i].position; // the object's vt+0x30 GetPosition
        const float dx = position[0] - other[0], dy = position[1] - other[1], dz = position[2] - other[2];
        const float xy = dx * dx + dy * dy;
        const float distance = xy + dz * dz;
        if (!nearest || distance < best) {
            nearest = i;
            best = distance;
        }
    }
    return nearest;
}
