#pragma once
// The two native backends behind include/native_gpu.hpp. Only gpu.cpp and the
// backends themselves include this.
#include "native_gpu.hpp"

namespace kaidan::gpu {
namespace dx {
#define GPU_FN(ret, name, params, args) ret name params;
#include "gpu_api.inc"
#undef GPU_FN
ID3D11Device* Device();
ID3D11DeviceContext* Context();
unsigned TexCreateTarget(int w, int h);
ID3D11RenderTargetView* TexTarget(unsigned id);
}
namespace vk {
#define GPU_FN(ret, name, params, args) ret name params;
#include "gpu_api.inc"
#undef GPU_FN
}
}
