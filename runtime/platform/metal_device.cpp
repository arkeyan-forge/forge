#include "platform/platform.h"
#include <Metal/Metal.hpp>

bool PlatformHasMetalDevice()
{
    auto* device = MTL::CreateSystemDefaultDevice();
    if (device == nullptr)
        return false;
    device->release();
    return true;
}
