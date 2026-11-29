#pragma once

namespace wii::portal
{
    // IOS keeps the selected backend for the whole boot, so selection precedes its first request.
    void Start();
}
