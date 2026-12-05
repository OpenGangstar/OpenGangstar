#pragma once

// OG-356: RetailScriptError on its own, so the Vehicle::explode driver (retail_vehicle_explosion.h, in
// opengangstar_physics) throws the Script VM's unbound-host stop without including the Script VM.

#include <stdexcept>

class RetailScriptError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
