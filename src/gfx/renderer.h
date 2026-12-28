#pragma once

#include "prismaui/core/status.h"
#include "prismaui/core/types.h"
#include "prismaui/gfx/gpu_context.h"
#include "prismaui/gfx/scene.h"

namespace prismaui {

class Renderer {
public:
    virtual ~Renderer() = default;

    virtual GpuContext& gpu() = 0;
    virtual void resize(int phys_w, int phys_h) = 0;
    virtual void render(const Scene& scene, Color clear_color, float dpi_scale) = 0;
    virtual Status present(bool vsync) = 0;
};

} // namespace prismaui
